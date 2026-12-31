#include <KSystemClipboard>
#include <LayerShellQt/Window>
#include <QDBusInterface>
#include <QDBusReply>
#include <QEvent>
#include <QGuiApplication>
#include <QLockFile>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QRasterWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <functional>

using Layer = LayerShellQt::Window;

// 在内存盘私有目录中接收单次选区，读完立即删除，取消时不使用旧图片。
static QImage capture()
{
    // 1. 独立 Spectacle 进程只保存指定文件，不接管已有窗口。
    const auto runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty()) return {};
    QTemporaryDir dir(runtime + "/pinshot-XXXXXX");
    if (!dir.isValid()) return {};
    const auto file = dir.filePath("selection.png");
    const int status = QProcess::execute("/usr/bin/spectacle", {"-i","-b","-n","-r","-o",file});
    if (status != 0) return {};

    // 2. 原图始终留在内存中供缩放和主动复制使用。
    return QImage(file);
}

// 从系统剪贴板读取图片，兼容 imageData 与常见位图 MIME 数据。
static QImage clipboardImage()
{
    const auto *mime = KSystemClipboard::instance()->mimeData(QClipboard::Clipboard);
    if (!mime) return {};
    if (mime->hasImage()) {
        const QImage img = qvariant_cast<QImage>(mime->imageData());
        if (!img.isNull()) return img;
    }
    for (const char *format : {"image/png", "image/jpeg", "image/webp", "image/bmp"}) {
        if (mime->hasFormat(QLatin1String(format))) {
            const QByteArray bytes = mime->data(QLatin1String(format));
            QImage img;
            if (!bytes.isEmpty() && img.loadFromData(bytes)) return img;
        }
    }
    return {};
}

// 对尺寸、格式与至多 64 个均匀采样像素计算快速指纹，避免重复弹出同一张图。
static quint64 imageSignature(const QImage &img)
{
    quint64 h = 1469598103934665603ULL;
    auto mix = [&h](quint64 v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(quint64(img.width()));
    mix(quint64(img.height()));
    mix(quint64(img.format()));
    const int w = img.width();
    const int ht = img.height();
    if (w > 0 && ht > 0) {
        const int cols = std::min(8, w);
        const int rows = std::min(8, ht);
        for (int r = 0; r < rows; ++r) {
            const int y = (r * (ht - 1)) / std::max(1, rows - 1);
            for (int c = 0; c < cols; ++c) {
                const int x = (c * (w - 1)) / std::max(1, cols - 1);
                mix(quint64(img.pixel(x, y)));
            }
        }
    }
    return h;
}

// 优先把贴图放在截取动作完成后的活动屏幕上。
static QScreen *activeOutput()
{
    QDBusInterface kwin("org.kde.KWin", "/KWin", "org.kde.KWin");
    const QDBusReply<QString> name = kwin.call("activeOutputName");
    for (auto *screen : QGuiApplication::screens()) {
        if (name.isValid() && name.value() == screen->name()) return screen;
    }
    return QGuiApplication::primaryScreen();
}

class Pin : public QRasterWindow {
public:
    Pin(const QImage &picture, QScreen *output, std::function<void(quint64)> copied = {})
        : image(picture), onCopied(std::move(copied))
    {
        // 1. 独立浮层不抢输入焦点，不预留工作区，也不覆盖系统锁屏。
        setFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        auto fmt = format();
        fmt.setAlphaBufferSize(8);
        setFormat(fmt);
        setScreen(output);
        layer = Layer::get(this);
        layer->setScope("on-screen-display");
        layer->setScreen(output);
        layer->setLayer(Layer::LayerTop);
        layer->setExclusiveZone(-1);
        layer->setAnchors(Layer::Anchors(Layer::AnchorLeft) | Layer::AnchorTop);
        layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        layer->setActivateOnShow(false);
        layer->setCloseOnDismissed(true);
        setCursor(Qt::OpenHandCursor);

        // 2. 初次最多占屏幕六成，避开顶栏。分辨率变化只修正本屏边界。
        zoom = std::min(1.0, maximumZoom() * 0.64);
        place(QPointF(output->size().width() - 26, 74), QPointF(1, 0));
        connect(output, &QScreen::geometryChanged, this, [this] {
            zoom = std::min(zoom, maximumZoom());
            place(position, {});
        });
    }

private:
    qreal maximumZoom() const
    {
        const auto bound = screen()->size() - QSize(24, 72);
        return std::min({4.0, qreal(bound.width()) / image.width(), qreal(bound.height()) / image.height()});
    }

    // 以指针对应的图片位置为锚点，同时限制四边留白，防止窗口移出屏幕。
    void place(QPointF anchor, QPointF ratio)
    {
        // 1. 折叠只替换显示尺寸，展开后保留之前的缩放比例。
        const QSize size = folded ? QSize(104, 38) : (image.size() * zoom).expandedTo(QSize(24,24));
        const QSize bounds = screen()->size() - size;
        position = QPoint(qBound(6, qRound(anchor.x() - ratio.x() * size.width()), qMax(6,bounds.width()-6)),
                          qBound(48, qRound(anchor.y() - ratio.y() * size.height()), qMax(48,bounds.height()-6)));

        // 2. 位置交给合成器处理。仅移动时提交一个像素的损伤，以便 Wayland 提交新的边距。
        layer->setMargins({position.x(), position.y(), 0, 0});
        update(QRect(0, 0, 1, 1));
        if (size != this->size()) {
            resize(size);
            layer->setDesiredSize(size);
            update();
        }
    }

    void paintEvent(QPaintEvent *) override
    {
        // 1. 只在尺寸或内容变化时绘制透明圆角。
        QPainter painter(this);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(QRect(QPoint(), size()), Qt::transparent);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath mask;
        const auto box = QRectF(QPointF(),size()).adjusted(.5,.5,-.5,-.5);
        const int radius = folded ? 19 : 9;
        mask.addRoundedRect(box, radius, radius);
        painter.setClipPath(mask);
        painter.fillPath(mask, QColor("#25292e"));

        // 2. 预览使用原图，折叠后保留缩略图与当前比例。
        const QSize available = folded ? QSize(31,26) : size();
        QRect dest({}, image.size().scaled(available, Qt::KeepAspectRatio));
        dest.moveCenter(folded ? QPoint(24,19) : QRect(QPoint(),size()).center());
        painter.drawImage(dest,image);
        if (folded) {
            painter.setPen(Qt::white);
            painter.drawText(QRect(42,0,58,38), Qt::AlignCenter, QString::number(qRound(zoom * 100)) + "%");
        }
        painter.setClipping(false);
        painter.setPen(QColor(255,255,255,68));
        painter.drawPath(mask);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        // 右键关闭，中键复制原图，左键拖动不碰剪贴板。
        if (event->button() == Qt::RightButton) close();
        else if (event->button() == Qt::MiddleButton) {
            if (onCopied) onCopied(imageSignature(image));
            auto *data = new QMimeData;
            data->setImageData(image);
            KSystemClipboard::instance()->setMimeData(data, QClipboard::Clipboard);
        } else if (event->button() == Qt::LeftButton) {
            grab = event->position();
            setCursor(Qt::ClosedHandCursor);
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (event->buttons() & Qt::LeftButton) place(position + event->position() - grab, {});
    }

    void mouseReleaseEvent(QMouseEvent *) override { setCursor(Qt::OpenHandCursor); }

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) return;
        const auto anchor = position + event->position();
        folded = !folded;
        place(anchor, QPointF(.5,.5));
        grab = anchor - position;
    }

    void wheelEvent(QWheelEvent *event) override
    {
        if (folded) return;
        // 缩放时保持指针指向的位置不变。
        const auto point = event->position();
        const auto limit = maximumZoom();
        const auto minZoom = std::min(limit, std::min(1.0, 60.0 / std::max(image.width(), image.height())));
        zoom = qBound(minZoom, zoom * std::pow(1.12, event->angleDelta().y()/120.0), limit);
        place(position + point, {point.x()/width(), point.y()/height()});
    }

    QImage image;
    std::function<void(quint64)> onCopied;
    Layer *layer;
    QPoint position;
    QPointF grab;
    qreal zoom = 1;
    bool folded = false;
};

// 常驻监听模式下的右下角轻浮窗，仅在有新剪贴板图片时显示，空闲时零定时器零 CPU。
class ClipboardToast : public QRasterWindow {
public:
    static constexpr int kWidth = 224;
    static constexpr int kHeight = 68;
    static constexpr int kDurationMs = 3500;
    static constexpr int kTickMs = 50;

    explicit ClipboardToast(std::function<void(const QImage &)> pinAction)
        : onPin(std::move(pinAction))
    {
        setFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        auto fmt = format();
        fmt.setAlphaBufferSize(8);
        setFormat(fmt);
        resize(kWidth, kHeight);
        layer = Layer::get(this);
        layer->setScope("on-screen-display");
        layer->setLayer(Layer::LayerTop);
        layer->setExclusiveZone(-1);
        layer->setAnchors(Layer::Anchors(Layer::AnchorRight) | Layer::AnchorBottom);
        layer->setMargins({0, 0, 20, 24});
        layer->setDesiredSize({kWidth, kHeight});
        layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        layer->setActivateOnShow(false);
        layer->setCloseOnDismissed(false);
        setCursor(Qt::PointingHandCursor);

        timer.setInterval(kTickMs);
        connect(&timer, &QTimer::timeout, this, [this] {
            if (hovered) return;
            remainingMs -= kTickMs;
            if (remainingMs <= 0) {
                dismiss();
                return;
            }
            update(QRect(0, kHeight - 5, kWidth, 5));
        });
    }

    void present(const QImage &img, QScreen *output)
    {
        if (!output) return;
        pending = img;
        // 预先生成 48x48 居中裁剪缩略图，绘制阶段零缩放开销。
        const int side = std::min(img.width(), img.height());
        const QRect crop((img.width() - side) / 2, (img.height() - side) / 2, side, side);
        thumbnail = img.copy(crop).scaled(48, 48, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        remainingMs = kDurationMs;
        hovered = false;
        setScreen(output);
        layer->setScreen(output);
        layer->setDesiredSize({kWidth, kHeight});
        show();
        update();
        timer.start();
    }

    void dismiss()
    {
        timer.stop();
        hide();
        pending = {};
        thumbnail = {};
        hovered = false;
    }

protected:
    bool event(QEvent *ev) override
    {
        if (ev->type() == QEvent::Enter) {
            hovered = true;
            update();
        } else if (ev->type() == QEvent::Leave) {
            hovered = false;
            update();
        }
        return QRasterWindow::event(ev);
    }

    void mousePressEvent(QMouseEvent *ev) override
    {
        if (ev->button() == Qt::RightButton) {
            dismiss();
        } else if (ev->button() == Qt::LeftButton && !pending.isNull()) {
            const QImage img = pending;
            dismiss();
            if (onPin) onPin(img);
        }
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(QRect(QPoint(), size()), Qt::transparent);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);

        const QRectF card = QRectF(QPointF(), size()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath clip;
        clip.addRoundedRect(card, 14, 14);
        painter.save();
        painter.setClipPath(clip);

        // 1. 深色液态玻璃底与顶部柔和反光。
        painter.fillRect(card, hovered ? QColor("#f21c242e") : QColor("#e8161c24"));
        QLinearGradient sheen(0, 0, 0, 26);
        sheen.setColorAt(0, QColor(255, 255, 255, 28));
        sheen.setColorAt(1, QColor(255, 255, 255, 0));
        painter.fillRect(QRectF(0, 0, kWidth, 26), sheen);

        // 2. 左侧 48x48 圆角缩略图。
        const QRectF thumbRect(10, 10, 48, 48);
        QPainterPath thumbClip;
        thumbClip.addRoundedRect(thumbRect, 9, 9);
        painter.save();
        painter.setClipPath(thumbClip);
        if (!thumbnail.isNull()) painter.drawImage(thumbRect, thumbnail);
        painter.restore();
        painter.setPen(QColor(255, 255, 255, 42));
        painter.drawPath(thumbClip);

        // 3. 右侧文案与尺寸提示。
        QFont titleFont = QGuiApplication::font();
        titleFont.setPixelSize(13);
        titleFont.setWeight(QFont::DemiBold);
        painter.setFont(titleFont);
        painter.setPen(QColor("#f5f8ff"));
        painter.drawText(QRectF(68, 15, kWidth - 78, 19), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("已复制图片"));

        QFont subFont = QGuiApplication::font();
        subFont.setPixelSize(11);
        painter.setFont(subFont);
        painter.setPen(QColor("#b8c6d8"));
        const QString subtitle = QStringLiteral("左键贴图 · %1×%2").arg(pending.width()).arg(pending.height());
        painter.drawText(QRectF(68, 36, kWidth - 78, 16), Qt::AlignLeft | Qt::AlignVCenter, subtitle);

        // 4. 底部 2px 自动消失进度条（悬停时暂停）。
        const qreal ratio = qBound(0.0, qreal(remainingMs) / kDurationMs, 1.0);
        painter.fillRect(QRectF(14, kHeight - 3.5, (kWidth - 28) * ratio, 2),
                         hovered ? QColor("#9cebcf") : QColor("#6de3bc"));

        painter.restore();

        // 5. 外框 1px 玻璃描边。
        painter.setPen(hovered ? QColor(255, 255, 255, 88) : QColor(255, 255, 255, 60));
        painter.drawPath(clip);
    }

private:
    std::function<void(const QImage &)> onPin;
    Layer *layer = nullptr;
    QImage pending;
    QImage thumbnail;
    QTimer timer;
    int remainingMs = 0;
    bool hovered = false;
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    if (app.platformName() != "wayland") return 1;
    const QStringList args = app.arguments();
    const bool fromClipboard = args.contains(QStringLiteral("--clipboard"));
    const bool watchMode = args.contains(QStringLiteral("--watch"));

    if (watchMode) {
        const auto runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        if (runtime.isEmpty()) return 1;
        QLockFile lock(runtime + QStringLiteral("/pinshot-watch.lock"));
        lock.setStaleLockTime(0);
        if (!lock.tryLock()) return 0;

        QGuiApplication::setQuitOnLastWindowClosed(false);
        quint64 lastSig = 0;
        const QImage initial = clipboardImage();
        if (!initial.isNull()) lastSig = imageSignature(initial);

        auto onCopied = [&lastSig](quint64 sig) { lastSig = sig; };
        ClipboardToast toast([&onCopied](const QImage &img) {
            auto *pin = new Pin(img, activeOutput(), onCopied);
            QObject::connect(pin, &QWindow::visibleChanged, pin, [pin](bool vis) {
                if (!vis) pin->deleteLater();
            });
            pin->show();
        });

        QObject::connect(KSystemClipboard::instance(), &KSystemClipboard::changed, &app,
                         [&lastSig, &toast](QClipboard::Mode mode) {
            if (mode != QClipboard::Clipboard) return;
            const QImage img = clipboardImage();
            if (img.isNull() || img.width() < 48 || img.height() < 48) return;
            const quint64 sig = imageSignature(img);
            if (sig == lastSig) return;
            lastSig = sig;
            toast.present(img, activeOutput());
        });

        return app.exec();
    }

    const auto image = fromClipboard ? clipboardImage() : capture();
    if (image.isNull()) return 0;
    Pin pin(image, activeOutput());
    pin.show();
    return app.exec();
}
