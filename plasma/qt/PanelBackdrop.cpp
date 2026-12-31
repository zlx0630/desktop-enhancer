#include <KConfig>
#include <KConfigGroup>
#include <KWayland/Client/surface.h>
#include <kconfig_version.h>
#include <QApplicationStatic>
#include <QColor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImageReader>
#include <QJsonDocument>
#include <QMetaProperty>
#include <QMutex>
#include <QPalette>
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
const QString providerName = QStringLiteral("enhancer-panel-backdrop");
const QString properties = QStringLiteral("org.freedesktop.DBus.Properties");
const QString palettePath = QStringLiteral("/DesktopEnhancer/Wallpaper");
const QString paletteInterface = QStringLiteral("org.desktopenhancer.Desktop.Wallpaper");

struct Wallpaper {
    QString path;
    QSize screen;
    bool operator==(const Wallpaper &) const = default;
};

/**
 * 保留壁纸的色相，按视图底色调整各屏共用的实色选中块。
 * @param swatch 已选出的壁纸色，灰色壁纸保持中性
 * @param background 当前视图的实色背景
 * @return 为输入法白字和切换器浅色字保留对比度的 RGB 色值
 */
QString selectionTone(const QColor &swatch, const QColor &background) {
    // 1. 按线性亮度计算对比度。深底上为 2.5 倍区分度留出量化余量，优先保证白字至少 5 倍。
    const auto luminance = [](const QColor &color) {
        const auto linear = [](double c) {
            return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
    };
    const double target = std::min((luminance(background) + 0.05) * 2.55, 1.05 / 5.0) - 0.05;

    // 2. 固定色相和饱和度，只调 HSL 明度。比较发布后的 8 位颜色，避免蓝色截断或白字对比度越界。
    const float hue = swatch.hslHueF();
    const float saturation = hue < 0 ? 0.0f : qBound(0.42f, swatch.hslSaturationF(), 0.72f);
    float low = 0.0f, high = 1.0f;
    QColor selection(Qt::black);
    for (int i = 0; i < 10; ++i) {
        const float level = (low + high) / 2;
        const QColor candidate = QColor::fromRgb(QColor::fromHslF(hue, saturation, level).rgb());
        if (luminance(candidate) <= target) {
            selection = candidate;
            low = level;
        } else {
            high = level;
        }
    }
    return selection.name();
}

/**
 * 在后台从桌面实际显示的居中区域提取各组件共用的选中底色。
 * @param wallpaper 本地壁纸路径和所在屏幕的逻辑尺寸
 * @param background 在主线程取得的视图底色
 * @return 可搭配白字的 RGB 色值，读取失败或全透明时返回空值，由组件沿用主题色
 */
QString wallpaperAccent(const Wallpaper &wallpaper, const QColor &background) {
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

    // 4. 只调整最终胜出的颜色，保留取样和计票结果。灰色组可能带少量偏色，统一按无彩色处理。
    const auto &best = *std::ranges::max_element(tones, {}, &Swatch::score);
    if (!best.count) return {};
    const QColor swatch = &best == &tones.back() ? QColor(Qt::black)
        : QColor(best.red / best.count, best.green / best.count, best.blue / best.count);
    return selectionTone(swatch, background);
}

/**
 * 在后台把主屏的选中色同步给显式启用联动的 Layan 配色。配置写入失败时不广播切换。
 * @param accent 经过壁纸取色器亮度限制的主屏颜色
 */
void syncKdeAccent(const QColor &accent) {
    // 1. 仅接管上次由本组件写入的强调色。用户换配色、手选其他颜色或改回 KDE 取色后让出控制。
    KConfig config(QStringLiteral("kdeglobals"), KConfig::SimpleConfig);
    auto general = config.group("General");
    const QString previous = general.readEntry("DesktopEnhancerAccent", QString());
    if (previous.isEmpty() || general.readEntry("AccentColor", QString()) != previous ||
        general.readEntry("accentColorFromWallpaper", false) ||
        general.readEntry("ColorScheme", QString()) != QStringLiteral("Layan")) return;

    // 2. 线条和文字分别控制染色强度。选中行的链接和活动文字也要接近白色，避免提亮底色后看不清。
    const auto mix = [&accent](const QColor &base, double weight) {
        const auto channel = [weight](int from, int to) { return qRound(from + (to - from) * weight); };
        return QStringLiteral("%1,%2,%3").arg(channel(base.red(), accent.red()))
            .arg(channel(base.green(), accent.green())).arg(channel(base.blue(), accent.blue()));
    };
    const auto writeRoles = [&mix](KConfigGroup group, const QColor &ink, double lineTint, double textTint) {
        group.writeEntry("DecorationFocus", mix(ink, 0.60 * lineTint));
        group.writeEntry("DecorationHover", mix(ink, 0.49 * lineTint));
        group.writeEntry("ForegroundActive", mix(ink, 0.38 * textTint));
        group.writeEntry("ForegroundLink", mix(ink, 0.28 * textTint));
        group.writeEntry("ForegroundVisited", mix(ink, 0.43 * textTint));
    };

    // 3. 选中底与顶栏完全一致，普通深底使用完整层次，保留警告、错误等语义色。
    const QString selection = mix(Qt::white, 1.0);
    general.writeEntry("DesktopEnhancerAccent", selection);
    general.writeEntry("AccentColor", selection);
    auto selected = config.group("Colors:Selection");
    selected.writeEntry("BackgroundNormal", selection);
    selected.writeEntry("BackgroundAlternate", selection);
    writeRoles(selected, Qt::white, 0.40, 0.14);
    config.group("Colors:Button").writeEntry("BackgroundAlternate", selection);
    for (const char *name : {"Colors:Button", "Colors:Complementary", "Colors:Header",
                             "Colors:Tooltip", "Colors:View", "Colors:Window"}) {
        writeRoles(config.group(name), Qt::white, 1.0, 1.0);
    }

    // 4. 标题和工具栏沿用 Layan 的中性底色，活动时提亮 5 级，失焦时与 Aurorae 的四分之一叠色一致。
    const QString active = QStringLiteral("54,54,63");
    const QString inactive = QStringLiteral("50,50,59");
    auto header = config.group("Colors:Header");
    header.writeEntry("BackgroundNormal", active);
    auto muted = header.group("Inactive");
    muted.writeEntry("BackgroundNormal", inactive);
    // 与 Aurorae 的失焦标题字色一致，避免读取旧 WM 颜色的窗口使用过暗的灰字。
    const QColor inactiveText(200, 200, 200);
    const QString inactiveForeground = mix(inactiveText, 0.0);
    muted.writeEntry("ForegroundNormal", inactiveForeground);
    writeRoles(muted, inactiveText, 0.50, 0.50);
    auto wm = config.group("WM");
    wm.writeEntry("activeBackground", active);
    wm.writeEntry("activeBlend", active);
    wm.writeEntry("inactiveBackground", inactive);
    wm.writeEntry("inactiveBlend", inactive);
    wm.writeEntry("inactiveForeground", inactiveForeground);

    // 5. 所有色值一次落盘，只在实际变更后通知已运行的 KDE 应用重读调色板。
    if (!config.isDirty()) return;
#if KCONFIG_VERSION >= QT_VERSION_CHECK(6, 33, 0)
    const bool saved = config.syncNow();
#else
    const bool saved = config.sync();
#endif
    if (!saved) {
        qWarning("Desktop Enhancer: failed to sync KDE wallpaper accent");
        return;
    }
    auto change = QDBusMessage::createSignal(QStringLiteral("/KGlobalSettings"),
        QStringLiteral("org.kde.KGlobalSettings"), QStringLiteral("notifyChange"));
    change << 0 << 0; // KGlobalSettings::PaletteChanged
    QDBusConnection::sessionBus().send(change);
}

// 所有顶栏共用一个只读端点。D-Bus 只传屏幕名及颜色，不传壁纸路径或图像。
class WallpaperColors final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.desktopenhancer.Desktop.Wallpaper")
    Q_PROPERTY(QString Colors READ colors)
public:
    WallpaperColors() {
        QDBusConnection::sessionBus().registerObject(palettePath, this, QDBusConnection::ExportScriptableProperties);
        // 屏幕重排时等 Plasma 把主屏和容器对应好，合并短时间内的多次换色。
        settle.setSingleShot(true);
        settle.setInterval(300);
        connect(&settle, &QTimer::timeout, this, &WallpaperColors::syncPrimary);
        connect(&writer, &QFutureWatcher<void>::finished, this, &WallpaperColors::syncPrimary);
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
    void track(const QObject *panel, const QString &name = {}, QObject *image = nullptr,
               const Wallpaper &source = {}, bool primary = false) {
        // 1. 面板跨屏或关闭时，只释放它在原屏幕上的登记。
        for (auto it = screens.begin(); it != screens.end(); ) {
            if (it.key() != name && it->panels.remove(panel) && it->panels.isEmpty()) {
                if (primaryName == it.key()) primaryName.clear();
                publish(it.key(), {});
                it = screens.erase(it);
            } else {
                ++it;
            }
        }
        if (name.isEmpty() || !image) return;

        // 2. 主屏变更时复用该屏已有颜色，不必等到下次轮播。
        if (primary && primaryName != name) {
            primaryName = name;
            settle.start();
        } else if (!primary && primaryName == name) {
            primaryName.clear();
        }

        // 3. 布局信号不会改动图项。即使路径相同，新图项也需要重新读取。
        auto &screen = screens[name];
        screen.panels.insert(panel);
        if (screen.image == image && screen.source == source) return;
        screen.image = image;
        screen.source = source;
        screen.pending = true;
        startNext();
    }

private:
    /**
     * 只提交主屏最后一次有效取色。写配置期间出现的新颜色在工作线程结束后再处理。
     */
    void syncPrimary() {
        // 1. 等主屏解码和上一轮写入完成，忽略撤屏、解码失败及副屏变化。
        if (settle.isActive() || writer.isRunning() || primaryName.isEmpty() || primaryName == running) return;
        const auto screen = screens.constFind(primaryName);
        if (screen == screens.cend() || screen->pending || !screen->image) return;
        const QString color = values.value(primaryName).toString();
        if (color.isEmpty() || color == submitted) return;

        // 2. 将磁盘同步移出面板线程，空闲时不轮询。
        submitted = color;
        writer.setFuture(QtConcurrent::run(syncKdeAccent, QColor(color)));
    }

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
            const QColor background = QGuiApplication::palette().color(QPalette::Active, QPalette::Base);
            worker.setFuture(QtConcurrent::run(wallpaperAccent, it->source, background));
            return;
        }
    }

    void publish(const QString &name, const QString &color) {
        if (name == primaryName) settle.start();
        // 颜色不变时不唤醒其他进程。移除屏幕也发送完整映射，便于消费者清理缓存。
        if (values.value(name).toString() == color) return;
        if (color.isEmpty()) values.remove(name);
        else values.insert(name, color);
        auto change = QDBusMessage::createSignal(palettePath, properties, QStringLiteral("PropertiesChanged"));
        change << paletteInterface << QVariantMap{{QStringLiteral("Colors"), colors()}} << QStringList{};
        QDBusConnection::sessionBus().send(change);
    }

    /** Plasma 屏幕编号 0 对应的输出和最近提交给 KDE 的颜色。 */
    QString primaryName;
    QString submitted;
    QTimer settle;
    QFutureWatcher<void> writer;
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

// 壁纸颜色只在换图或换屏时更新，顶栏启用期间按事件跟踪指针。
class PanelBackdrop : public QObject {
    Q_OBJECT
    Q_PROPERTY(QWindow *panel READ panel WRITE setPanel NOTIFY panelChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(QUrl source READ source NOTIFY sourceChanged)
    Q_PROPERTY(QVariant pointerPosition READ pointerPosition NOTIFY pointerPositionChanged)
public:
    PanelBackdrop() {
        // 合并同一轮换图、切屏和布局信号，静止时不唤醒。
        refresh.setSingleShot(true);
        connect(&refresh, &QTimer::timeout, this, &PanelBackdrop::sync);
    }

    ~PanelBackdrop() override {
        if (palette) palette->track(this);
        if (provider) provider->replace(token, {}, {});
    }

    QWindow *panel() const { return window; }
    bool enabled() const { return active; }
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
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("org.desktopenhancer.Desktop.Optics"), QStringLiteral("PanelIcons"));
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
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("org.desktopenhancer.Desktop.Optics"), QStringLiteral("TrayIcons"));
        message << window->screen()->name() << QVariant::fromValue(boxes);
        QDBusConnection::sessionBus().send(message);
    }

    /**
     * 只在入口切换时把面板内的目标位置交给合成器，弹窗关闭时清除连接。
     * @param popup 当前系统托盘弹窗，空指针表示收回
     * @param center 所选图标中心相对面板左侧的逻辑像素
     * @param duration 本次水平过渡的毫秒数，零表示立即到位
     */
    Q_INVOKABLE void publishTrayLink(QWindow *popup, int center, int duration) {
        if (!window || !window->screen()) return;
        // 1. 弹窗每次出现都可能重新创建 Wayland 表面，不能复用上一轮的编号。
        auto *surface = popup && popup->isVisible() ? KWayland::Client::Surface::fromWindow(popup) : nullptr;
        // 2. 与应用图标保护区一样仅发给本次会话的 KWin，不广播窗口内容。
        auto message = QDBusMessage::createTargetedSignal(QStringLiteral("org.kde.KWin"),
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("org.desktopenhancer.Desktop.Optics"), QStringLiteral("TrayLink"));
        message << window->screen()->name() << (surface ? surface->id() : 0u) << center << duration;
        QDBusConnection::sessionBus().send(message);
    }

    /**
     * 重要聊天未读消息到达时，通知合成器在当前活动屏四周留白轻呼吸一次。
     * @param color 与消息岛一致的未读提示色
     * @param durationMs 单次呼吸持续时间（毫秒）
     */
    Q_INVOKABLE void publishEdgeBreath(const QColor &color, int durationMs) {
        if (!color.isValid()) return;
        auto message = QDBusMessage::createTargetedSignal(QStringLiteral("org.kde.KWin"),
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("org.desktopenhancer.Desktop.Optics"), QStringLiteral("EdgeBreath"));
        message << float(color.redF()) << float(color.greenF()) << float(color.blueF()) << durationMs;
        QDBusConnection::sessionBus().send(message);
    }

signals:
    void panelChanged();
    void enabledChanged();
    void sourceChanged();
    void pointerPositionChanged();

private slots:
    void schedule() { refresh.start(0); }

private:
    /**
     * 仅在本屏顶栏启用时观察其窗口。切屏或停用时清空旧光斑。
     */
    void updateTracking() {
        if (window) {
            if (active) window->installEventFilter(this);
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

    /**
     * 找到本屏实际显示的壁纸和 Plasma 的屏幕顺序。
     * @param screen 面板所在的输出
     * @param primary 仅在桌面容器明确声明屏幕编号为 0 时标记主屏
     * @return 当前壁纸图项，未就绪或来源不支持时返回空指针
     */
    QObject *currentImage(QScreen *screen, bool &primary) {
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
                const auto index = observe(container, "screen");
                primary = index.isValid() && index.toInt() == 0;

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
        bool primary = false;
        auto *image = currentImage(screen, primary);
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

        // 3. 先更新本屏主色，只有启用实时纹理且壁纸为 JPEG 时才发布取样。
        palette->track(this, screen->name(), image, {path, size}, primary);
        if (!active || !jpeg) return publish({}, nullptr);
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
    bool active = false;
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
