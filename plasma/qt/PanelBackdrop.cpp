#include <QApplicationStatic>
#include <QColor>
#include <QDBusConnection>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImageReader>
#include <QJsonDocument>
#include <QMetaProperty>
#include <QMutex>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QSet>
#include <QSinglePointEvent>
#include <QTimer>
#include <QUuid>
#include <QVector4D>
#include <QtConcurrentRun>
#include <algorithm>
#include <array>
#include <cmath>

namespace {
const QString providerName = QStringLiteral("zlx-panel-backdrop");
const QString powerService = QStringLiteral("org.freedesktop.UPower");
const QString powerPath = QStringLiteral("/org/freedesktop/UPower");
const QString properties = QStringLiteral("org.freedesktop.DBus.Properties");
const QString palettePath = QStringLiteral("/DesktopEnhancer/Wallpaper");
const QString paletteInterface = QStringLiteral("com.zlx.Desktop.Wallpaper");

struct Wallpaper {
    QString path;
    QSize screen;
    bool operator==(const Wallpaper &) const = default;
};

/**
 * 在后台从桌面实际显示的居中区域提取各组件共用的选中底色。
 * @param wallpaper 本地壁纸路径和所在屏幕的逻辑尺寸
 * @return 可搭配白字的 RGB 色值，读取失败或全透明时返回空值，由组件沿用主题色
 */
QString wallpaperAccent(const Wallpaper &wallpaper) {
    // 1. 轮播图片的后缀可能与内容不符，按文件头识别格式，只解码 JPEG 和 PNG。
    if (!QFileInfo(wallpaper.path).isFile()) return {};
    QImageReader reader(wallpaper.path);
    reader.setDecideFormatFromContent(true);
    const auto format = reader.format();
    if (format != "jpeg" && format != "png") return {};

    // 2. 解码前指定裁剪和缩放范围，旋转照片先把屏幕方向换回原图坐标。
    const QSize pixels = reader.size();
    if (pixels.isEmpty()) return {};
    QSize crop = wallpaper.screen;
    if (reader.transformation() & QImageIOHandler::TransformationRotate90) crop.transpose();
    crop.scale(pixels, Qt::KeepAspectRatio);
    if (crop.isEmpty()) return {};
    reader.setClipRect(QRect((pixels.width() - crop.width()) / 2, (pixels.height() - crop.height()) / 2,
                             crop.width(), crop.height()));
    reader.setScaledSize(crop.scaled(72, 72, Qt::KeepAspectRatio).boundedTo(crop));
    const QImage image = reader.read();
    if (image.isNull()) return {};

    // 3. 相邻的 15 度色相区间各计半票，避免同一片渐变被分割后输给灰色背景。
    // 灰色只与成片的彩色竞争。少量彩色噪点无法覆盖灰底，约 4% 的同色点缀即可胜出。
    struct Swatch {
        int score = 0, count = 0;
        int red = 0, green = 0, blue = 0;
    };
    std::array<Swatch, 25> tones{};
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const auto color = image.pixelColor(x, y);
            if (color.alpha() < 128) continue;
            const int r = color.red(), g = color.green(), b = color.blue();
            const int chroma = std::max({r, g, b}) - std::min({r, g, b});
            const int score = chroma < 18 ? 4 : 80 + std::min(chroma, 120);
            const auto vote = [&](Swatch &tone, int weight) {
                tone.score += score * weight;
                tone.count += weight;
                tone.red += r * weight;
                tone.green += g * weight;
                tone.blue += b * weight;
            };
            if (chroma < 18) {
                vote(tones.back(), 2);
                continue;
            }
            const int bin = ((color.hue() + 7) / 15) % 24;
            vote(tones[bin], 2);
            vote(tones[(bin + 23) % 24], 1);
            vote(tones[(bin + 1) % 24], 1);
        }
    }

    // 4. 在发布前统一选中底色。为输入法的亮度上限 0.295 留出 8 位舍入余量，避免它单独压暗。
    const auto &best = *std::ranges::max_element(tones, {}, &Swatch::score);
    if (!best.count) return {};
    if (&best == &tones.back()) return QStringLiteral("#4b4b4b");
    const QColor accent(best.red / best.count, best.green / best.count, best.blue / best.count);
    const QColor tone = QColor::fromHslF(accent.hslHueF(), qBound(0.42f, accent.hslSaturationF(), 0.72f), 0.56f);
    const float r = tone.redF(), g = tone.greenF(), b = tone.blueF();
    const float brightness = std::sqrt(0.2126f * r * r + 0.7152f * g * g + 0.0722f * b * b);
    const float scale = std::min(1.0f, 0.292f / brightness);
    return QColor::fromRgbF(r * scale, g * scale, b * scale).name();
}

// 所有顶栏共用一个只读端点。D-Bus 只传屏幕名及颜色，不传壁纸路径或图像。
class WallpaperColors final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "com.zlx.Desktop.Wallpaper")
    Q_PROPERTY(QString Colors READ colors)
public:
    WallpaperColors() {
        QDBusConnection::sessionBus().registerObject(palettePath, this, QDBusConnection::ExportScriptableProperties);
        connect(&worker, &QFutureWatcher<QString>::finished, this, [this] {
            // 解码期间换图、撤屏或销毁桌面时，旧结果不再对应当前壁纸。
            const auto screen = screens.constFind(running);
            if (screen != screens.cend() && screen->image && !screen->pending) publish(running, worker.result());
            running.clear();
            startNext();
        });
    }

    // 跨进程的嵌套字典在 QML 中会变成不可读的 QDBusArgument。只在换图时传一份紧凑色表。
    QString colors() const {
        return QString::fromUtf8(QJsonDocument::fromVariant(values).toJson(QJsonDocument::Compact));
    }

    /**
     * 按屏幕合并面板对同一桌面图项的订阅，撤销最后一个订阅时同步移除旧颜色。
     */
    void track(const QObject *panel, const QString &name = {}, QObject *image = nullptr, const Wallpaper &source = {}) {
        // 1. 面板跨屏或关闭时，只释放它在原屏幕上的登记。
        for (auto it = screens.begin(); it != screens.end(); ) {
            if (it.key() != name && it->panels.remove(panel) && it->panels.isEmpty()) {
                publish(it.key(), {});
                it = screens.erase(it);
            } else {
                ++it;
            }
        }
        if (name.isEmpty() || !image) return;

        // 2. 供电和布局信号不会改动图项。即使路径相同，新图项也需要重新读取。
        auto &screen = screens[name];
        screen.panels.insert(panel);
        if (screen.image == image && screen.source == source) return;
        screen.image = image;
        screen.source = source;
        screen.pending = true;
        startNext();
    }

private:
    struct Screen {
        QSet<const QObject *> panels;
        QPointer<QObject> image;
        Wallpaper source;
        bool pending = false;
    };

    // PNG 可能需要完整解码，所有屏幕串行取色，每屏最多保留最后一次待处理请求。
    void startNext() {
        if (!running.isEmpty()) return;
        for (auto it = screens.begin(); it != screens.end(); ++it) {
            if (!it->pending || !it->image) continue;
            running = it.key();
            it->pending = false;
            worker.setFuture(QtConcurrent::run(wallpaperAccent, it->source));
            return;
        }
    }

    void publish(const QString &name, const QString &color) {
        // 颜色不变时不唤醒其他进程。移除屏幕也发送完整映射，便于消费者清理缓存。
        if (values.value(name).toString() == color) return;
        if (color.isEmpty()) values.remove(name);
        else values.insert(name, color);
        auto change = QDBusMessage::createSignal(palettePath, properties, QStringLiteral("PropertiesChanged"));
        change << paletteInterface << QVariantMap{{QStringLiteral("Colors"), colors()}} << QStringList{};
        QDBusConnection::sessionBus().send(change);
    }

    QHash<QString, Screen> screens;
    QVariantMap values;
    QString running;
    QFutureWatcher<QString> worker;
};
Q_APPLICATION_STATIC(WallpaperColors, wallpaperColors)

// 仅允许请求当前桌面登记的随机标识，图片地址不接受路径或裁剪参数。
class BackdropProvider final : public QQuickImageProvider {
    Q_OBJECT
public:
    BackdropProvider() : QQuickImageProvider(Image, ForceAsynchronousImageLoading) {}

    void replace(const QString &previous, const QString &id, const Wallpaper &wallpaper) {
        QMutexLocker lock(&mutex);
        entries.remove(previous);
        if (!id.isEmpty()) entries.insert(id, wallpaper);
    }

    QImage requestImage(const QString &id, QSize *size, const QSize &) override {
        // 1. 只在锁内复制当前取样信息，读取文件和解码不阻塞界面。
        QMutexLocker lock(&mutex);
        const auto wallpaper = entries.value(id);
        lock.unlock();
        if (wallpaper.path.isEmpty()) return {};

        // 2. 读取失败时通知对应面板回退，过期请求不会清掉新壁纸。
        const QImage image = readStrip(wallpaper);
        if (size) *size = image.size();
        if (image.isNull()) emit failed(id);
        return image;
    }

signals:
    void failed(const QString &id);

private:
    static QImage readStrip(const Wallpaper &wallpaper) {
        // 1. 只支持原方向的本地静态 JPEG，避免把视频、旋转照片或目录当作屏幕底图。
        if (!QFileInfo(wallpaper.path).isFile()) return {};
        QImageReader reader(wallpaper.path, "jpeg");
        reader.setAutoDetectImageFormat(false);
        const QSize pixels = reader.size();
        if (pixels.isEmpty() || reader.transformation() != QImageIOHandler::TransformationNone) return {};

        // 2. 按桌面居中裁满屏幕的比例反推源图区域，只保留顶端 48 个逻辑像素。
        const QSize screen = wallpaper.screen;
        const qreal ratio = std::min(qreal(pixels.width()) / screen.width(), qreal(pixels.height()) / screen.height());
        const int width = qMax(1, qRound(screen.width() * ratio));
        const int top = qRound((pixels.height() - screen.height() * ratio) / 2);
        reader.setClipRect(QRect((pixels.width() - width) / 2, top, width, qMax(1, qRound(48 * ratio))));
        reader.setScaledSize(QSize(screen.width(), 48));
        return reader.read();
    }

    QMutex mutex;
    QHash<QString, Wallpaper> entries;
};

// 供电未知时按电池处理。壁纸颜色只在换图或换屏时更新，实时纹理和指针仅插电时启用。
class PanelBackdrop : public QObject {
    Q_OBJECT
    Q_PROPERTY(QWindow *panel READ panel WRITE setPanel NOTIFY panelChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool onBattery READ onBattery NOTIFY onBatteryChanged)
    Q_PROPERTY(QUrl source READ source NOTIFY sourceChanged)
    Q_PROPERTY(QVariant pointerPosition READ pointerPosition NOTIFY pointerPositionChanged)
public:
    PanelBackdrop() {
        // 1. 合并同一轮换图、切屏和布局信号，静止时不唤醒。
        refresh.setSingleShot(true);
        connect(&refresh, &QTimer::timeout, this, &PanelBackdrop::sync);

        // 2. 先订阅再异步确认初始电源，服务重启时立即停用旧取样。
        auto bus = QDBusConnection::systemBus();
        if (!bus.connect(powerService, powerPath, properties, QStringLiteral("PropertiesChanged"), this,
                         SLOT(powerChanged(QString,QVariantMap,QStringList)))) return;
        auto *watch = new QDBusServiceWatcher(powerService, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(watch, &QDBusServiceWatcher::serviceOwnerChanged, this, [this] {
            setBattery(true);
            readPower();
        });
        readPower();
    }

    ~PanelBackdrop() override {
        if (palette) palette->track(this);
        if (provider) provider->replace(token, {}, {});
    }

    QWindow *panel() const { return window; }
    bool enabled() const { return active; }
    bool onBattery() const { return battery; }
    QVariant pointerPosition() const { return position; }
    QUrl source() const {
        return token.isEmpty() ? QUrl() : QUrl(QStringLiteral("image://") + providerName + '/' + token);
    }
    void setPanel(QWindow *value) {
        if (window == value) return;
        if (window) window->removeEventFilter(this);
        window = value;
        updateTracking();
        schedule();
        emit panelChanged();
    }
    void setEnabled(bool value) {
        if (active == value) return;
        active = value;
        updateTracking();
        schedule();
        emit enabledChanged();
    }

    /**
     * 面板布局完成后仅发布两个图标区的水平范围，避免合成器将图标内的白色当成文字。
     * @param areas 标题图标、任务组的左右端点，以顶栏本地逻辑像素计
     */
    Q_INVOKABLE void publishIcons(const QVector4D &areas) {
        if (!window || !window->screen()) return;
        auto message = QDBusMessage::createTargetedSignal(QStringLiteral("org.kde.KWin"),
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("com.zlx.Desktop.Optics"), QStringLiteral("PanelIcons"));
        message << window->screen()->name() << qRound(areas.x()) << qRound(areas.y())
                << qRound(areas.z()) << qRound(areas.w());
        QDBusConnection::sessionBus().send(message);
    }

    /**
     * 只向窗口管理器发送本屏可见应用图标的位置，不传应用标识和图像。
     * @param boxes 每四个整数为一个面板内的逻辑像素矩形，空列表清除旧范围
     */
    Q_INVOKABLE void publishTrayIcons(const QList<int> &boxes) {
        if (!window || !window->screen()) return;
        auto message = QDBusMessage::createTargetedSignal(QStringLiteral("org.kde.KWin"),
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("com.zlx.Desktop.Optics"), QStringLiteral("TrayIcons"));
        message << window->screen()->name() << QVariant::fromValue(boxes);
        QDBusConnection::sessionBus().send(message);
    }

signals:
    void panelChanged();
    void enabledChanged();
    void onBatteryChanged();
    void sourceChanged();
    void pointerPositionChanged();

private slots:
    void schedule() { refresh.start(0); }

    void powerChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated) {
        if (interface != powerService) return;
        if (changed.contains(QStringLiteral("OnBattery"))) {
            setBattery(changed.value(QStringLiteral("OnBattery")));
        } else if (invalidated.contains(QStringLiteral("OnBattery"))) {
            setBattery(true);
            readPower();
        }
    }

private:
    /**
     * 仅在本屏顶栏启用且插电时观察其窗口。切屏或停用时清空旧光斑。
     */
    void updateTracking() {
        if (window) {
            if (active && !battery) window->installEventFilter(this);
            else window->removeEventFilter(this);
        }
        if (position.isValid()) {
            position.clear();
            emit pointerPositionChanged();
        }
    }

    /**
     * 在托盘子项处理悬停前更新柔光，不接管点击、拖拽或滚轮。
     * @param watched 当前顶栏窗口
     * @param event Qt 派发给窗口的事件
     * @return 始终返回 false，保留原生事件投递
     */
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched != window) return false;
        QVariant next;
        switch (event->type()) {
        case QEvent::Enter:
        case QEvent::MouseMove:
            next = static_cast<QSinglePointEvent *>(event)->position();
            break;
        case QEvent::Leave:
        case QEvent::Hide:
            break;
        default:
            return false;
        }
        if (position != next) {
            position = next;
            emit pointerPositionChanged();
        }
        return false;
    }

    void readPower() {
        auto query = QDBusMessage::createMethodCall(powerService, powerPath, properties, QStringLiteral("Get"));
        query << powerService << QStringLiteral("OnBattery");
        auto *reply = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(query), this);
        connect(reply, &QDBusPendingCallWatcher::finished, this, [this, reply, pending = generation] {
            // 查询途中发生供电切换时，以较新的信号为准。
            QDBusPendingReply<QDBusVariant> result = *reply;
            reply->deleteLater();
            if (pending == generation && result.isValid()) setBattery(result.value().variant());
        });
    }
    void setBattery(const QVariant &value) {
        ++generation;
        const bool next = value.typeId() != QMetaType::Bool || value.toBool();
        if (battery == next) return;
        battery = next;
        updateTracking();
        schedule();
        emit onBatteryChanged();
    }

    // 直接订阅宿主已导出的 QML 属性。版本不匹配或尚未就绪时返回空值。
    QVariant observe(QObject *item, const char *name) {
        if (!item) return {};
        const auto *meta = item->metaObject();
        const auto property = meta->property(meta->indexOfProperty(name));
        if (property.hasNotifySignal()) {
            const auto slot = metaObject()->method(metaObject()->indexOfSlot("schedule()"));
            subscriptions << connect(item, property.notifySignal(), this, slot);
        }
        return property.read(item);
    }

    QObject *currentImage(QScreen *screen) {
        // 1. 只跟随面板同屏的 Desktop.qml，活动变化时重新绑定桌面容器。
        for (auto *view : QGuiApplication::allWindows()) {
            if (view->screen() != screen || !view->inherits("DesktopView")) continue;
            auto *desktop = qobject_cast<QQuickWindow *>(view);
            if (!desktop) continue;
            subscriptions << connect(view, &QObject::destroyed, this, &PanelBackdrop::schedule);
            subscriptions << connect(view, &QWindow::screenChanged, this, &PanelBackdrop::schedule);
            for (auto *root : desktop->contentItem()->childItems()) {
                auto *container = observe(root, "containment").value<QObject *>();
                auto *wallpaper = observe(container, "wallpaper").value<QQuickItem *>();
                if (!wallpaper) continue;
                const auto plugin = observe(wallpaper, "pluginName").toString();
                if (plugin != QStringLiteral("org.kde.image") && plugin != QStringLiteral("org.kde.slideshow")) continue;

                // 2. 等 ImageStackView 正式切换到新图，避免重复解码正在加载的下一张。
                for (auto *item : wallpaper->childItems()) {
                    if (item->metaObject()->indexOfProperty("modelImage") < 0) continue;
                    if (observe(item, "fillMode").toInt() != 2) return nullptr; // Image.PreserveAspectCrop
                    return observe(item, "currentItem").value<QObject *>();
                }
            }
        }
        return nullptr;
    }

    void sync() {
        // 1. 重新绑定面板所在屏幕。屏幕暂时不可用时保留切屏通知，断开旧屏幕的颜色。
        for (const auto &connection : std::as_const(subscriptions)) disconnect(connection);
        subscriptions.clear();
        if (window) {
            subscriptions << connect(window, &QWindow::screenChanged, this, &PanelBackdrop::schedule);
            subscriptions << connect(window, &QObject::destroyed, this, &PanelBackdrop::schedule);
        }
        if (!window || !window->screen()) {
            palette->track(this);
            return publish({}, nullptr);
        }
        auto *screen = window->screen();
        subscriptions << connect(screen, &QScreen::geometryChanged, this, &PanelBackdrop::schedule);
        subscriptions << connect(screen, &QObject::destroyed, this, &PanelBackdrop::schedule);

        // 2. 只允许桌面已经选定的本地 JPEG 和 PNG，页面切换时清理失效的图项。
        auto *image = currentImage(screen);
        if (image) subscriptions << connect(image, &QObject::destroyed, this, &PanelBackdrop::schedule);
        const QUrl url = observe(image, "source").toUrl();
        const auto path = url.toLocalFile();
        const QSize size = screen->geometry().size();
        const bool jpeg = path.endsWith(".jpg", Qt::CaseInsensitive) || path.endsWith(".jpeg", Qt::CaseInsensitive);
        if (!url.isLocalFile() || !url.host().isEmpty() || !path.startsWith('/') || path.startsWith("//") ||
            size.width() <= 0 || size.height() < 48 || (!jpeg && !path.endsWith(".png", Qt::CaseInsensitive))) {
            palette->track(this);
            return publish({}, nullptr);
        }

        // 3. 低频取色不依赖供电状态。电池和软件渲染下不申请实时纹理。
        palette->track(this, screen->name(), image, {path, size});
        if (!active || battery || !jpeg) return publish({}, nullptr);
        publish({path, size}, image);
    }

    void publish(const Wallpaper &next, QObject *image) {
        if (displayed == image && sample == next) return;
        if (!provider) {
            auto *engine = qmlEngine(this);
            if (!engine) return;
            provider = qobject_cast<BackdropProvider *>(engine->imageProvider(providerName));
            if (!provider) return;
            connect(provider, &BackdropProvider::failed, this, [this](const QString &id) {
                if (id == token) publish({}, nullptr);
            }, Qt::QueuedConnection);
        }
        // 同一文件重新加载后会生成新的桌面图项，替换令牌可使旧图立即失效。
        displayed = image;
        sample = next;
        const auto previous = token;
        token = image ? QUuid::createUuid().toString(QUuid::WithoutBraces) : QString();
        provider->replace(previous, token, sample);
        emit sourceChanged();
    }

    QPointer<WallpaperColors> palette = wallpaperColors();
    QPointer<QWindow> window;
    // 当前光心在顶栏窗口内的逻辑坐标，指针离开或暂停跟踪时为空
    QVariant position;
    QPointer<QObject> displayed;
    QPointer<BackdropProvider> provider;
    QList<QMetaObject::Connection> subscriptions;
    QTimer refresh;
    Wallpaper sample;
    QString token;
    unsigned generation = 0;
    bool active = false;
    bool battery = true;
};
}

void registerPanelBackdrop(const char *uri) {
    qmlRegisterType<PanelBackdrop>(uri, 1, 0, "PanelBackdrop");
}
void initializePanelBackdrop(QQmlEngine *engine) {
    // 共享玻璃会早于第一块面板实例读取色表，先在引擎初始化阶段注册空表。
    wallpaperColors();
    if (!engine->imageProvider(providerName)) engine->addImageProvider(providerName, new BackdropProvider);
}
#include "PanelBackdrop.moc"
