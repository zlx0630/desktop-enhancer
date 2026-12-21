#include <KSystemClipboard>
#include <LayerShellQt/Window>
#include <QDBusInterface>
#include <QDBusReply>
#include <QGuiApplication>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QRasterWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cmath>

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
    Pin(const QImage &picture, QScreen *output) : image(picture)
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
    Layer *layer;
    QPoint position;
    QPointF grab;
    qreal zoom = 1;
    bool folded = false;
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc,argv);
    if (app.platformName() != "wayland") return 1;
    const auto image = capture();
    if (image.isNull()) return 0;
    Pin pin(image, activeOutput());
    pin.show();
    return app.exec();
}
