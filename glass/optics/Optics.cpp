// SPDX-License-Identifier: GPL-3.0-or-later
#include <core/rendertarget.h>
#include <core/renderviewport.h>
#include <effect/offscreeneffect.h>
#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <opengl/eglcontext.h>
#include <opengl/glframebuffer.h>
#include <opengl/glshader.h>
#include <opengl/glshadermanager.h>
#include <opengl/gltexture.h>
#include <opengl/glvertexbuffer.h>
#include <scene/scene.h>
#include <wayland/surface.h>
#include <window.h>
#include "WindowEdges.h"
#include "../TextAreas.h"
#include "desktop-kwin/src/ime.rs.h"

#include <QColor>
#include <QDBusConnection>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QRegion>
#include <QScopedValueRollback>
#include <QStandardPaths>
#include <QTimer>
#include <QWindow>
#include <algorithm>
#include <array>
#include <chrono>

namespace KWin {
namespace {
const QString plasmaService = QStringLiteral("org.kde.plasmashell");
const QString palettePath = QStringLiteral("/DesktopEnhancer/Wallpaper");
const QString paletteInterface = QStringLiteral("org.desktopenhancer.Desktop.Wallpaper");
const QString propertiesInterface = QStringLiteral("org.freedesktop.DBus.Properties");

// 只存放本帧的降采样底图，玻璃折射和托盘接缝分别持有独立的小纹理。
struct Scratch {
    std::unique_ptr<GLTexture> image;
    std::unique_ptr<GLFramebuffer> target;

    /**
     * 只扩充不足的缓冲区，避免面板动画和双屏交替绘制时反复申请纹理。
     * @param size 缩小后的纹理尺寸，单位为像素
     * @param format 同一缓冲区始终使用同一格式，还原原始底图时需要保留 HDR 精度
     * @return 资源不可用时返回 false，继续系统原有绘制
     */
    bool reserve(QSize size, GLenum format = GL_RGBA8) {
        if (image && size.expandedTo(image->size()) == image->size()) return true;
        // 1. 分别复用窄条和弹窗的显存，不为窄条分配整个屏幕。
        if (image) size = size.expandedTo(image->size());
        auto texture = GLTexture::allocate(format, size);
        if (!texture) return false;
        texture->setFilter(GL_LINEAR);
        texture->setWrapMode(GL_CLAMP_TO_EDGE);

        // 2. 确认新附件有效再释放旧的帧缓冲。
        auto framebuffer = std::make_unique<GLFramebuffer>(texture.get());
        if (!framebuffer->valid()) return false;
        target = std::move(framebuffer);
        image = std::move(texture);
        return true;
    }
};

// 只有本轮真实重绘过的区域允许取样。box 始终保留整个圆角轮廓，避免局部重绘产生假边。
struct Patch {
    Rect box;
    Rect dirty;
    Rect ambient;
};
struct Frame {
    EffectWindow *window = nullptr;
    bool candidate = false;
    /**
     * 只有本次 Fcitx 短提示可以接管单行面板。
     */
    desktop_ime::SealFrame seal{};
    /**
     * 原生长遮罩在当前输出中的设备像素范围，仅本帧有效。
     */
    Rect nativeMask;
    bool launcher = false;
    // 弹窗和设置页的实色选中块自带浅字，不跟随窗口背后的亮度反色。
    bool solidSelections = false;
    // KRunner 自带深色半透明底色且无宿主文字布局，仅保留玻璃折射与高光边，跳过前景反色。
    bool skipInk = false;
    // 启动器只判断各处明暗，文字与图标仍由 KWin 原分辨率绘制。
    int step = 2;
    Scratch *scratch = nullptr;
    Rect bounds;
    // 仅动画中的顶栏弹窗使用变换前的坐标对齐文字和图标保护区。
    Rect original;
    float radius = 12;
    QVarLengthArray<Patch, 12> patches;
    // 按横坐标排序的顶栏分段，依次记录右边界、取样左右端点和取样行。
    QVarLengthArray<std::array<GLfloat, 4>, 8> sections;
};

/**
 * 用当前桌面字形渲染一次三种状态，避免放大输入法的低分辨率位图。
 * @return 两倍分辨率的三格透明字形纹理，上传失败时保留 Fcitx 自绘
 */
std::unique_ptr<GLTexture> sealLetters() {
    QImage image(3 * 88, 88, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(2, 2);
    QFont font = QGuiApplication::font();
    font.setWeight(QFont::Medium);
    font.setStyleName(QStringLiteral("Medium"));
    const std::array labels{QStringLiteral("中"), QStringLiteral("EN"), QStringLiteral("A")};
    // 1. 按字形墨迹居中。大写状态略上提，给指示灯留出间距。
    for (int i = 0; i < 3; ++i) {
        font.setPixelSize(i == 1 ? 16 : 20);
        font.setLetterSpacing(QFont::AbsoluteSpacing, i == 1 ? -0.4 : 0.0);
        QPainterPath path;
        path.addText(QPointF(), font, labels[i]);
        path.translate(QPointF(22 + 44 * i, i == 2 ? 21.35 : 22) - path.boundingRect().center());
        painter.fillPath(path, Qt::white);
    }
    // 2. 三种模式共用纹理。字色由着色器按实时底图决定。
    painter.end();
    auto texture = GLTexture::upload(image);
    if (texture) {
        texture->setFilter(GL_LINEAR);
        texture->setWrapMode(GL_CLAMP_TO_EDGE);
    }
    return texture;
}

/**
 * 从 Plasma 已提交的模糊区域识别各个独立的玻璃轮廓。
 * @param window 当前窗口，内部窗口通过 kwin_blur 提供区域
 * @param frame 保存宿主类型和圆角，以便前景和底图使用一致的逻辑坐标
 * @return 仅返回有玻璃背景的受支持窗口轮廓
 */
QList<Rect> shapes(EffectWindow *window, Frame &frame) {
    float &radius = frame.radius;
    // 1. 限定到顶栏、小组件、任务提示、设置中心和原生窗口切换器。
    const auto name = window->windowClass();
    const bool plasma = name.startsWith(QLatin1String("plasmashell "));
    const bool panel = plasma && window->isDock() && window->height() <= 76;
    // 原生输入面板由 KWin 托管，XWayland 下只认 Fcitx 自己的组合框，不匹配宿主应用的菜单。
    const bool xCandidate = window->isX11Client() && window->isComboBox() && name == QLatin1String("fcitx fcitx");
    const bool ime = window->isInputMethod() || xCandidate;
    const bool settings = name.startsWith(QLatin1String("desktop-enhancer-settings "));
    const bool krunner = name.startsWith(QLatin1String("krunner "));
    const bool popup = plasma && (window->isAppletPopup() || window->isTooltip() || window->isPopupWindow());
    auto *internal = window->internalWindow();
    // Plasma 会将声明为 ToolTip 的切换器改为 SplashScreen。通过内部弹窗和圆角模糊属性识别。
    const bool tabbox = internal && window->isPopupWindow() && internal->inherits("PlasmaQuick::Dialog");
    // 全屏启动器与桌面由同一进程绘制，只处理跳过任务切换的普通全屏窗口。
    frame.launcher = name == QLatin1String("plasmashell org.kde.plasmashell") &&
        window->isFullScreen() && window->isNormalWindow() && window->isSkipSwitcher();
    if (!panel && !settings && !popup && !tabbox && !ime && !krunner && !frame.launcher) return {};

    // 2. 用窗口内容区裁切无限或越界遮罩，排除阴影和装饰。
    RegionF region;
    if (tabbox) {
        region = internal->property("kwin_blur").value<RegionF>();
    } else if (auto *surface = window->surface()) {
        region = surface->blurRegion();
    }
    const RectF content = window->contentsRect();
    // X11 模糊遮罩由 KWin 的 X 属性处理，Wayland 表面不一定暴露对应区域。
    if (frame.launcher) {
        frame.step = 8;
        return {window->frameGeometry().rounded()};
    }
    if (region.isEmpty() && xCandidate && content.width() > 32 && content.height() > 32) {
        region = RegionF(content.adjusted(16, 16, -16, -16));
    } else {
        region = region.translated(content.topLeft()) & content;
    }
    if (region.isEmpty() || region.rects().size() > 1024) return {};
    const RectF bounds = region.boundingRect();
    if (bounds.isEmpty()) return {};
    if (!panel) {
        frame.candidate = ime;
        frame.solidSelections = settings || window->isAppletPopup();
        frame.skipInk = krunner;
        // 消息列表的圆角比系统弹窗更大。用遮罩首行的缩进区分二者，避免给透明圆角补色。
        const qreal inset = region.rects().front().left() - bounds.left();
        if (tabbox) radius = 30;
        else if (ime) radius = 14;
        else if (krunner) radius = 16;
        else if (settings) radius = 0;
        else if (inset >= 15) radius = 24;
        else if (window->isTooltip()) radius = 14;
        return {bounds.translated(window->pos()).rounded()};
    }
    radius = 40;

    // 3. 将圆角遮罩按横向投影合并。保持段间留白，即使歌词与时间处于不同高度。
    QList<Rect> result;
    for (const auto &part : region.rects()) {
        Rect piece = part.translated(window->pos()).rounded();
        if (piece.isEmpty()) continue;
        for (auto it = result.begin(); it != result.end();) {
            if (it->left() < piece.right() && piece.left() < it->right()) {
                piece = piece.united(*it);
                it = result.erase(it);
            } else {
                ++it;
            }
        }
        result.append(piece);
        if (result.size() > 24) return {};
    }
    return result;
}
}

class Optics final : public OffscreenEffect {
    Q_OBJECT
    Q_PROPERTY(bool shaderReady READ shaderReady)
    Q_PROPERTY(QString shaderRoot READ shaderRoot CONSTANT)
    Q_PROPERTY(bool adaptiveText READ adaptiveText CONSTANT)
    Q_PROPERTY(QString imeEngine READ imeEngine CONSTANT)
    Q_PROPERTY(qulonglong sealDrawCount READ sealDrawCount)
    Q_PROPERTY(qulonglong scratchBytes READ scratchBytes)
    Q_PROPERTY(qulonglong drawCount READ drawCount)
    Q_PROPERTY(qulonglong switcherDrawCount READ switcherDrawCount)
    Q_PROPERTY(int textAreaCount READ textAreaCount)
    Q_PROPERTY(int trayRegionCount READ trayRegionCount)
    Q_PROPERTY(qulonglong trayLinkDraws READ trayLinkDraws)
    Q_PROPERTY(QString wallpaperAccents READ wallpaperAccents)
    Q_PROPERTY(qulonglong headerDrawCount READ headerDrawCount)
    Q_PROPERTY(int pageCount READ pageCount)
    Q_PROPERTY(qulonglong pageDrawCount READ pageDrawCount)
    Q_PROPERTY(qulonglong independentPageDraws READ independentPageDraws)
    Q_PROPERTY(qulonglong pagePixels READ pagePixels)
    Q_PROPERTY(qulonglong pageFullPixels READ pageFullPixels)
    Q_PROPERTY(qulonglong popupMotionDraws READ popupMotionDraws)
    Q_PROPERTY(qulonglong popupExitDraws READ popupExitDraws)
    Q_PROPERTY(qulonglong portalDrawCount READ portalDrawCount)

    // 标题和任务组只需横向边界，托盘内的应用和系统符号可以交错排列。
    QHash<QString, QVector4D> panelIcons;
    // 相邻的应用槽位由区域合并，空托盘不保留旧坐标。
    QHash<QString, QRegion> trayIcons;
    // 表面编号只在各自的 Wayland 客户端内唯一。未显示、已关闭的弹窗不占用取样区。
    QHash<uint, QList<int>> plasmaText;
    QHash<uint, QList<int>> settingsText;
    // 只记录已经绘制过的窗口，将下一次局部刷新补齐到完整标签。
    QHash<EffectWindow *, QList<QRect>> textDamage;
    // 保留上次绘制的分段位置，时钟跳秒时只补齐该段的重绘范围。
    QHash<QString, QList<Rect>> panelSections;
    // 托盘换页只更新目标。静止后仅在接缝或取样行受损时重绘。
    QHash<QString, WindowEdges::TrayLink> trayLinks;
    quint64 linkedDraws = 0;
    // 同一行共用底图采样点。只在候选窗仍可见时补齐它的局部重绘，不保留窗口所有权。
    QPointer<EffectWindow> candidateWindow;
    // 只跟踪当前候选窗的内容更新，驱动猫耳、微光猫眼、顶边流光与嘿咻滚珠的弹性物理。
    QMetaObject::Connection candidateDamage;
    QElapsedTimer imeClock;
    rust::Box<desktop_ime::ImeAnimation> ime = desktop_ime::new_animation();
    /**
     * 状态由 Fcitx 明确提供，不能根据候选窗宽度猜测输入内容。
     */
    uint sealMode = 0;
    QElapsedTimer sealClock;
    QTimer sealExit;
    std::unique_ptr<GLTexture> letters;
    /**
     * 仅统计提示的渲染次数，不保存输入框、文字和切换历史。
     */
    quint64 sealDraws = 0;
    // 仅保存每个输出的主色，壁纸采样及文件访问均由 Plasma 完成。
    QHash<QString, QVector3D> accents;
    quint64 paletteGeneration = 0;
    // 双屏顶栏焦点明暗过渡：非焦点屏柔和压暗，动画结束后零重绘开销。
    struct FocusAnim {
        float from = 1.0f;
        float to = 1.0f;
        WindowEdges::Clock::time_point started{};
        float value(WindowEdges::Clock::time_point now) const {
            if (from == to) return to;
            const float elapsed = float(std::chrono::duration_cast<std::chrono::milliseconds>(now - started).count());
            const float t = std::clamp(elapsed / 180.0f, 0.0f, 1.0f);
            const float ease = t * t * (3.0f - 2.0f * t);
            return from + (to - from) * ease;
        }
        bool animating(WindowEdges::Clock::time_point now) const {
            return from != to && std::chrono::duration_cast<std::chrono::milliseconds>(now - started).count() < 180;
        }
    };
    QHash<QString, FocusAnim> panelFocus;
    Scratch strip;
    Scratch popup;
    // 临时存放系统模糊前的提示区域。只在同一帧内复制，不读回 CPU。
    Scratch unblurred;
    Scratch rim;
    WindowEdges edges;
    WindowEdges::Pass edgePass;
    const RenderTarget *outputTarget = nullptr;
    std::unique_ptr<GLShader> contour;
    bool contourFailed = false;
    quint64 headers = 0;
    quint64 pages = 0;
    quint64 withoutFront = 0;
    // 仅累计提交的逻辑面积与相同帧整条绘制的面积，不读取屏幕或阻塞 GPU。
    quint64 clippedPixels = 0;
    quint64 fullPixels = 0;
    // 关闭时 Wayland 表面可能已经释放，只保留已绘制的弹窗轮廓，随窗口销毁释放。
    struct PopupMask {
        Rect box;
        float radius;
    };
    QHash<EffectWindow *, PopupMask> popupMasks;
    struct PortalSide {
        Rect rect;
        float side = 0;
        QVector3D tint;
        WindowEdges::Clock::time_point started;
        float durationMs = 420.0f;
        float strength = 1.0f;
    };
    QHash<EffectWindow *, LogicalOutput *> windowOutputs;
    QHash<LogicalOutput *, QVector<PortalSide>> portals;
    struct ShadowState {
        QPointer<EffectWindow> window;
        std::array<Rect, 3> strips{};
    };
    QHash<LogicalOutput *, ShadowState> maxShadows;
    QString lastFocusScreenName;
    WindowEdges::Clock::time_point lastPortalAt{};
    quint64 portalDraws = 0;
    bool edgeGlowEnabled = true;
    int previewStep = 0;
    QString optionsPath;
    QFileSystemWatcher optionsWatcher;
    quint64 expanding = 0;
    quint64 collapsing = 0;
    Frame *current = nullptr;
    std::unique_ptr<GLShader> shader;
    std::unique_ptr<GLShader> ink;
    std::unique_ptr<GLShader> stamp;
    bool failed = false;
    bool blur = false;
    bool announced = false;
    quint64 draws = 0;
    quint64 switcherDraws = 0;

public:
    Optics() {
        // 1. 接收顶栏图标区域，避免自适应字色改变应用图标。
        auto session = QDBusConnection::sessionBus();
        session.connect(plasmaService,
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("org.desktopenhancer.Desktop.Optics"),
            QStringLiteral("PanelIcons"), this, SLOT(updateIcons(QString,int,int,int,int)));
        session.connect(plasmaService,
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("org.desktopenhancer.Desktop.Optics"),
            QStringLiteral("TrayIcons"), this, SLOT(updateTrayIcons(QString,QList<int>)));
        session.connect(plasmaService,
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("org.desktopenhancer.Desktop.Optics"),
            QStringLiteral("TrayLink"), this, SLOT(updateTrayLink(QString,uint,int,int)));
        session.connect(plasmaService, QStringLiteral("/DesktopEnhancer"), QStringLiteral("org.desktopenhancer.Desktop.Optics"),
                        QStringLiteral("TextAreas"), this, SLOT(plasmaLayout(uint,QList<int>)));
        session.connect(QStringLiteral("org.desktopenhancer.Desktop.Settings"), QStringLiteral("/DesktopEnhancer"),
                        QStringLiteral("org.desktopenhancer.Desktop.Optics"), QStringLiteral("TextAreas"),
                        this, SLOT(settingsLayout(uint,QList<int>)));
        session.connect(QStringLiteral("org.desktopenhancer.Desktop.Settings"), QStringLiteral("/DesktopEnhancer"),
                        QStringLiteral("org.desktopenhancer.Desktop.Optics"), QStringLiteral("PreviewEdge"),
                        this, SLOT(previewEdge()));
        session.connect(plasmaService, QStringLiteral("/DesktopEnhancer"),
                        QStringLiteral("org.desktopenhancer.Desktop.Optics"), QStringLiteral("EdgeBreath"),
                        this, SLOT(edgeBreath(float,float,float,int)));
        const auto configDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
        if (!configDir.isEmpty()) {
            optionsPath = configDir + QStringLiteral("/desktop-enhancer.json");
            connect(&optionsWatcher, &QFileSystemWatcher::fileChanged, this, &Optics::reloadEdgeOptions);
            connect(&optionsWatcher, &QFileSystemWatcher::directoryChanged, this, &Optics::reloadEdgeOptions);
            reloadEdgeOptions();
        }
        connect(effects, &EffectsHandler::screenRemoved, this, [this](LogicalOutput *output) {
            trayLinks.remove(output->name());
            panelSections.remove(output->name());
            panelFocus.remove(output->name());
            maxShadows.remove(output);
            if (lastFocusScreenName == output->name()) lastFocusScreenName.clear();
        });
        connect(effects, &EffectsHandler::windowActivated, this, [this] { syncPanelFocus(); });
        connect(effects, &EffectsHandler::desktopChanged, this,
                [this](VirtualDesktop *oldDesktop, VirtualDesktop *newDesktop, EffectWindow *, LogicalOutput *output) {
            if (!edgeGlowEnabled || !oldDesktop || !newDesktop || oldDesktop == newDesktop || effects->isScreenLocked()) return;
            const auto list = effects->desktops();
            if (list.size() < 2) return;
            const int oldIdx = list.indexOf(oldDesktop);
            const int newIdx = list.indexOf(newDesktop);
            if (oldIdx < 0 || newIdx < 0) return;
            const bool atStart = (newIdx == 0 && oldIdx > 0);
            const bool atEnd = (newIdx == list.size() - 1 && oldIdx < newIdx);
            if (!atStart && !atEnd) return;
            LogicalOutput *target = output ? output : effects->activeScreen();
            if (!target) return;
            const Rect geo = target->geometry();
            const int thick = 20;
            const int span = std::clamp(int(geo.height() * 0.52), 180, geo.height());
            const int y = geo.y() + (geo.height() - span) / 2;
            const Rect rect(atStart ? geo.left() : geo.right() - thick, y, thick, span);
            const QVector3D tint = accents.value(target->name(), QVector3D(0.49f, 0.78f, 1.0f));
            setPortal(target, {{rect, atStart ? -1.0f : 1.0f, tint, WindowEdges::Clock::now(), 320.0f, 1.0f}});
        });
        QDBusConnection::systemBus().connect(
            QStringLiteral("org.freedesktop.UPower"),
            QStringLiteral("/org/freedesktop/UPower"),
            propertiesInterface,
            QStringLiteral("PropertiesChanged"),
            this, SLOT(upowerChanged(QString,QVariantMap,QStringList)));
        // 2. 先接收换图信号，再异步读取已有面板的颜色，兼容两种启动顺序。
        session.connect(plasmaService, palettePath, propertiesInterface, QStringLiteral("PropertiesChanged"),
                        this, SLOT(paletteChanged(QString,QVariantMap,QStringList)));
        auto *panels = new QDBusServiceWatcher(plasmaService, session, QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(panels, &QDBusServiceWatcher::serviceOwnerChanged, this,
                [this](const QString &, const QString &, const QString &owner) {
            trayIcons.clear();
            plasmaText.clear();
            for (const auto &link : std::as_const(trayLinks)) effects->addRepaint(link.damage);
            trayLinks.clear();
            panelSections.clear();
            setPalette({});
            if (!owner.isEmpty()) readPalette();
        });
        auto *settings = new QDBusServiceWatcher(QStringLiteral("org.desktopenhancer.Desktop.Settings"), session,
                                                 QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(settings, &QDBusServiceWatcher::serviceOwnerChanged, this, [this] {
            settingsText.clear();
        });
        readPalette();
        // 3. 定向接收 Fcitx 模式。流光落定后只需一次定时唤醒，启动退出动画。
        session.connect(QStringLiteral("org.fcitx.Fcitx5"), QStringLiteral("/DesktopEnhancer"),
            QStringLiteral("org.desktopenhancer.Desktop.Optics"), QStringLiteral("ModeHint"), this, SLOT(modeHint(uint)));
        session.connect(QStringLiteral("org.fcitx.Fcitx5"), QStringLiteral("/DesktopEnhancer"),
            QStringLiteral("org.desktopenhancer.Desktop.Optics"), QStringLiteral("CandidateRow"), this, SLOT(candidateRow(int,int)));
        sealExit.setSingleShot(true);
        sealExit.setTimerType(Qt::PreciseTimer);
        connect(&sealExit, &QTimer::timeout, this, &Optics::repaintHint);
        connect(effects, &EffectsHandler::windowDeleted, this, [this](EffectWindow *w) {
            popupMasks.remove(w);
            textDamage.remove(w);
            windowOutputs.remove(w);
            if (w == candidateWindow) {
                candidateWindow = nullptr;
                ime->reset();
            }
        });
        connect(effects, &EffectsHandler::windowAdded, this, &Optics::observePortal);
        connect(effects, &EffectsHandler::screenRemoved, this, [this](LogicalOutput *output) {
            portals.remove(output);
            for (auto it = windowOutputs.begin(); it != windowOutputs.end();) {
                if (it.value() == output) it = windowOutputs.erase(it);
                else ++it;
            }
        });
        for (auto *w : effects->stackingOrder()) observePortal(w);
        // 4. 热加载时重绘一次，让静止的顶栏也能接入折射。
        effects->addRepaintFull();
    }
    ~Optics() override {
        announce(false);
        if (shader || ink || contour || strip.image || popup.image || rim.image) {
            effects->makeOpenGLContextCurrent();
            release();
            contour.reset();
            stamp.reset();
            ink.reset();
            shader.reset();
            effects->addRepaintFull();
        }
    }
    bool shaderReady() const { return shader && ink && stamp; }
    // 热切换后可通过 KWin 核对实际使用的着色器资源目录。
    QString shaderRoot() const { return QStringLiteral(ENHANCER_OPTICS_ROOT); }
    // 热换时辨别仍映射在当前会话中的旧版染色插件。
    bool adaptiveText() const { return true; }
    // 着色器保持不变时，仍能核对热加载后的候选窗动画实现。
    QString imeEngine() const { return QStringLiteral("rust"); }
    quint64 sealDrawCount() const { return sealDraws; }
    /**
     * @return 采样纹理的有效字节数，不含 KWin 的离屏前景、驱动对齐和缓存开销
     */
    quint64 scratchBytes() const {
        quint64 bytes = 0;
        for (const auto *texture : {strip.image.get(), popup.image.get(), rim.image.get(), letters.get()}) {
            if (texture) bytes += 4ULL * texture->size().width() * texture->size().height();
        }
        if (unblurred.image) bytes += 8ULL * unblurred.image->width() * unblurred.image->height();
        return bytes;
    }
    quint64 drawCount() const { return draws; }
    quint64 switcherDrawCount() const { return switcherDraws; }
    quint64 headerDrawCount() const { return headers; }
    int pageCount() const { return edges.pageCount(); }
    quint64 pageDrawCount() const { return pages; }
    quint64 independentPageDraws() const { return withoutFront; }
    quint64 pagePixels() const { return clippedPixels; }
    quint64 pageFullPixels() const { return fullPixels; }
    quint64 popupMotionDraws() const { return expanding; }
    quint64 popupExitDraws() const { return collapsing; }
    quint64 portalDrawCount() const { return portalDraws; }
    quint64 trayLinkDraws() const { return linkedDraws; }
    /**
     * @return 所有屏幕合并相邻槽位后的托盘保护区域总数，用于确认重载后面板和特效已同步
     */
    int textAreaCount() const {
        int count = 0;
        for (const auto &boxes : textDamage) count += boxes.size();
        return count;
    }
    int trayRegionCount() const {
        int count = 0;
        for (const auto &region : trayIcons) count += region.rectCount();
        return count;
    }
    // 只在查询特效信息时格式化各屏颜色，便于核对输入法与面板是否同步。
    QString wallpaperAccents() const {
        QStringList values;
        for (auto it = accents.cbegin(); it != accents.cend(); ++it)
            values << it.key() + '=' + QColor::fromRgbF(it->x(), it->y(), it->z()).name();
        return values.join(' ');
    }
    bool blocksDirectScanout() const override { return false; }
    int requestedEffectChainPosition() const override { return 98; }
    bool isActive() const override {
        // 仅允许桌面滑动继续画上沿。概览、锁屏等场景仍交由 KWin 独占。
        const auto *active = effects->activeFullScreenEffect();
        return !failed && !effects->isScreenLocked()
            && (!active || active == effects->findEffect(QStringLiteral("slide")));
    }
    static bool isImeWindow(const EffectWindow *window) {
        return window && !window->isDeleted() && window->isVisible()
            && (window->isInputMethod() || (window->isX11Client() && window->isComboBox()
                                            && window->windowClass() == QLatin1String("fcitx fcitx")));
    }

    void prePaintScreen(ScreenPrePaintData &data) override {
        syncPanelFocus();
        // 系统模糊停用时，不允许把清晰的背景直接透给控件。
        blur = effects->isEffectLoaded(QStringLiteral("blur"));
        if (!blur) announce(false);
        // 1. 同一段共用字色。只有这帧本就要更新其中一部分时才补齐整段，不调度下一帧。
        if (blur && data.view && data.screen && !data.paint.isEmpty() && data.paint != Region::infinite()) {
            const auto sections = panelSections.value(data.screen->name());
            for (const auto &section : sections) {
                const Rect area = data.view->mapToDeviceCoordinatesAligned(section);
                if (data.paint.intersects(area)) data.paint += area;
            }
            // 2. 文字取样可能在局部脏区之外，避免读取共用纹理中上一个弹窗的底色。
            //    状态印章期间（44×44 高于原生单行框）扩展上下留白，并扫描全部可见输入法窗口覆盖首帧。
            if (sealMode != 0) {
                for (auto *window : effects->stackingOrder()) {
                    if (!isImeWindow(window) || window->screen() != data.screen) continue;
                    const Rect area = data.view->mapToDeviceCoordinatesAligned(
                        window->frameGeometry().adjusted(0, -10, 0, 10).rounded());
                    if (data.paint.intersects(area)) data.paint += area;
                }
            } else if (candidateWindow && !candidateWindow->isDeleted() &&
                candidateWindow->screen() == data.screen && candidateWindow->isVisible()) {
                const Rect area = data.view->mapToDeviceCoordinatesAligned(candidateWindow->frameGeometry());
                if (data.paint.intersects(area)) data.paint += area;
            }
        }
        effects->prePaintScreen(data);
    }

    bool paintScreen(const RenderTarget &target, const RenderViewport &view, int mask,
                     const Region &region, LogicalOutput *screen) override {
        // 1. 在本屏合成阶段补齐托盘接缝的损伤。
        auto damage = region;
        // 接缝位于两个窗口之外。补齐已被触及的窄带及弹窗取样行，防止局部刷新擦掉连接。
        if (screen && !trayLinks.empty()) {
            const auto it = trayLinks.find(screen->name());
            if (it != trayLinks.end()) {
                const auto area = view.mapToDeviceCoordinatesAligned(it->damage);
                if (damage != Region::infinite() && damage.intersects(area)) damage += area;
                if (WindowEdges::Clock::now() < it->started + it->duration) {
                    effects->addRepaint(it->damage);
                } else if (it->damage.width() > 60) {
                    it->damage = Rect(it->to - 30, it->damage.y(), 60, it->damage.height()) & screen->geometry();
                }
            }
        }
        // 2. 文字可能跨过局部刷新边界。只补齐受影响的标签，不向下一帧请求重绘。
        if (screen && !outputTarget && damage != Region::infinite() && !(mask & PAINT_SCREEN_TRANSFORMED)) {
            for (auto it = textDamage.cbegin(); it != textDamage.cend(); ++it) {
                const auto *window = it.key();
                if (window->screen() != screen || window->isDeleted() || !window->isVisible()
                    || !damage.intersects(view.mapToDeviceCoordinatesAligned(window->frameGeometry()))) continue;
                for (const auto &box : it.value()) {
                    const auto area = view.mapToDeviceCoordinatesAligned(Rect(box).translated(window->pos().toPoint()));
                    if (damage.intersects(area)) damage += area;
                }
            }
        }
        // 3. 滑屏只接管上沿，单窗预览和嵌套绘制不借用本屏轮廓。
        const bool sliding = screen && !outputTarget && effects->activeFullScreenEffect() && !contourFailed;
        const bool normal = screen && !outputTarget && !(mask & PAINT_SCREEN_TRANSFORMED) && !contourFailed;
        QScopedValueRollback<WindowEdges::Pass> pass(edgePass,
            (normal || sliding) ? edges.prepare(screen, view, damage, sliding) : WindowEdges::Pass());
        if (screen && !outputTarget) syncMaxShadow(screen, normal ? edgePass.front.data() : nullptr);
        QScopedValueRollback<const RenderTarget *> guard(outputTarget, &target);
        if (!effects->paintScreen(target, view, mask, damage, screen)) return false;

        // 4. 没有更高层窗口时在屏幕合成末尾提交，前台窗口整帧未重绘也能显示。
        if (!sliding) flushEdges(target, view);
        if (normal && screen && !portals.isEmpty()) paintPortal(target, view, screen);
        return true;
    }

    bool paintWindow(const RenderTarget &target, const RenderViewport &view, EffectWindow *window,
                     int mask, const Region &damage, WindowPaintData &data) override {
        // 1. 顶栏下方的窗口完成合成后再取色，神灯展开和收起时同一行可同时包含新旧窗口。
        if (edgePass.sliding) {
            if (&target == outputTarget && window == edgePass.panel) flushEdges(target, view);
            const bool painted = effects->paintWindow(target, view, window, mask, damage, data);
            if (painted && &target == outputTarget && edgePass.panel && !damage.isEmpty())
                trackSlide(view, window, data, damage);
            return painted;
        }
        if (!current && &target == outputTarget && edgePass.front
            && (!edgePass.header.isEmpty() || !edgePass.bottomClip.isEmpty())) {
            if (window == edgePass.front) {
                edgePass.frontSeen = true;
            } else if (window->window() && edgePass.front->window()
                       && window->window()->stackingOrder() > edgePass.front->window()->stackingOrder()) {
                flushEdges(target, view);
            }
        }

        // 2. 最大化窗口外留白内的柔和投影，紧贴窗口之下绘制，空闲时不额外重绘。
        if (!current && &target == outputTarget && window == edgePass.front)
            paintMaxShadow(target, view, window, damage, float(window->opacity() * data.opacity()));
        // 3. 系统模糊完成后才读取玻璃底图，嵌套预览不复用主屏纹理。
        Frame frame;
        if (blur && !current && eligible(target, window, mask, data)) prepare(frame, view, window, damage, data);
        QScopedValueRollback<Frame *> guard(current, &frame);
        const bool painted = effects->paintWindow(target, view, window, mask, damage, data);
        // 3. 只在所选托盘自己的 Wayland 表面完成绘制后取色，日历和普通菜单不会接入。
        if (painted && !trayLinks.empty() && &target == outputTarget && window->isAppletPopup()
            && !window->isDeleted() && !frame.bounds.isEmpty() && window->surface() && window->screen()
            && !contourFailed && window->windowClass().startsWith(QLatin1String("plasmashell "))) {
            const auto name = window->screen()->name();
            const auto it = trayLinks.constFind(name);
            if (it != trayLinks.cend() && it->surface == window->surface()->id()) {
                const auto now = WindowEdges::Clock::now();
                const auto band = WindowEdges::TrayLink::band(qRound(it->position(now)), frame.bounds, panelSections.value(name));
                if (!band.isEmpty() && view.renderRect().contains(band))
                    paintEdges(target, view, Edge::Tray, damage, band, data.opacity() * window->opacity());
            }
        }
        return painted;
    }

    bool drawWindow(const RenderTarget &target, const RenderViewport &view, EffectWindow *window,
                    int mask, const Region &damage, WindowPaintData &data) override {
        // 1. 背景已经模糊，分开处理弧边与前景，防止字形参与折射。
        if (!current || current->window != window || !eligible(target, window, mask, data))
            return effects->drawWindow(target, view, window, mask, damage, data);
        Frame &frame = *current;
        if (frame.candidate && !frame.seal.mode && frame.bounds.height() >= 60) {
            const float speed = std::max(0.25f, float(animationTime(std::chrono::milliseconds(100)).count()) / 100.0f);
            if (animationTime(std::chrono::milliseconds(100)).count() > 1) {
                const float t = std::clamp(float(imeClock.elapsed()) / (105.0f * speed), 0.0f, 1.0f);
                data.multiplyOpacity(1.0f - std::pow(1.0f - t, 5.0f));
            }
        }
        const bool sampled = paintLens(frame, target, view, window->opacity() * data.opacity());
        const bool skipInk = frame.skipInk;
        frame.window = nullptr;
        if (!sampled || skipInk)
            return effects->drawWindow(target, view, window, mask, damage, data);

        // 2. 窗口纹理包含阴影。将其映射到玻璃局部坐标，排除切换器中的真实预览。
        redirect(window);
        const auto &seal = frame.seal;
        auto *foreground = seal.mode ? stamp.get() : ink.get();
        setShader(window, foreground);
        ShaderBinder bind(foreground);
        const bool moving = !frame.original.isEmpty();
        const auto &source = moving ? frame.original : frame.bounds;
        const auto geometry = window->expandedGeometry().translated(-source.topLeft());
        const QSize size = frame.scratch->image->size();
        // 文字沿用原纹理坐标，只有底图采样跟随缩放，避免圆角和图标保护区在过渡时错位。
        const float scale = float(moving ? data.xScale() : 1.0) / frame.step;
        foreground->setUniform("windowBox", QVector4D(geometry.x(), geometry.y(), geometry.width(), geometry.height()));
        foreground->setUniform("sampleScale", QVector2D(scale / size.width(), scale / size.height()));
        // HDR 下参考白可能远低于纹理满值。按本次绘制目标换算平方亮度，保留候选窗和启动器各自的遮光补偿。
        const auto &colors = target.colorDescription();
        const double encoded = colors->transferFunction().whiteNitsToEncoded(colors->referenceLuminance());
        const float white = encoded > 0.0 && encoded < 1.0 ? float(encoded) : 1.0f;
        const float threshold = frame.candidate ? 0.278f : (frame.launcher ? 0.35f : 0.223f);
        foreground->setUniform("referenceWhite", white);
        foreground->setUniform("lumaThreshold", threshold * white * white);
        // 只有输入法候选窗由合成器上色，切换器在 QML 里使用同一份色表。
        const auto accent = frame.candidate && window->screen()
            ? accents.value(window->screen()->name()) : QVector3D();
        foreground->setUniform("accent", accent);

        // 3. 只有状态提示使用字形图集，普通玻璃无需运行流光和灯条的着色器。
        if (seal.mode) {
            if (seal.repaint) effects->addRepaint(window->frameGeometry().rounded());
            ++sealDraws;
            stamp->setUniform("sealShape", QVector4D(seal.mode, seal.ear, seal.radius, seal.opacity));
            stamp->setUniform("sealLight", QVector2D(seal.sweep, seal.power));
            stamp->setUniform("sealScale", seal.scale);
            stamp->setUniform("letters", 6);
            glActiveTexture(GL_TEXTURE6);
            letters->bind();
        } else {
            ink->setUniform("panelFocus", currentPanelFocus(window));
            configureInk(window, frame, accent);
        }

        // 4. 单元零由 KWin 绑定前景。只在绘制这扇窗口时复用背景纹理，不读回 CPU。
        foreground->setUniform("backdrop", 5);
        glActiveTexture(GL_TEXTURE5);
        frame.scratch->image->bind();
        glActiveTexture(GL_TEXTURE0);
        const bool result = OffscreenEffect::drawWindow(target, view, window, mask, damage, data);
        if (result && moving) {
            if (window->isDeleted()) ++collapsing;
            else ++expanding;
        }
        if (seal.mode) {
            glActiveTexture(GL_TEXTURE6);
            letters->unbind();
        }
        glActiveTexture(GL_TEXTURE5);
        frame.scratch->image->unbind();
        glActiveTexture(GL_TEXTURE0);
        return result;
    }

private:
    /**
     * 将各宿主的文字范围映射到玻璃局部坐标，按上沿排序以提前结束查找。
     * @param window 当前正在绘制的窗口
     * @param source 入场动画开始前的玻璃区域
     */
    void configureText(EffectWindow *window, const Rect &source) {
        // 1. 内置切换器直接读取当前布局。外部窗口只取自己进程提交的表面。
        QList<int> layout;
        if (auto *dialog = qobject_cast<QQuickWindow *>(window->internalWindow())) {
            layout = GlassText::layout(dialog);
        } else if (auto *surface = window->surface()) {
            if (!window->isDock() && window->windowClass().startsWith(QLatin1String("plasmashell ")))
                layout = plasmaText.value(surface->id());
            else if (window->windowClass().startsWith(QLatin1String("desktop-enhancer-settings ")))
                layout = settingsText.value(surface->id());
        }
        // 2. Qt 标签以客户区为原点，扣除服务端标题栏。按窗口原点保留重绘区域，窗口移动时无需重发。
        QVarLengthArray<std::array<float, 4>, GlassText::maxAreas> labels;
        QList<QRect> boxes;
        int maxHeight = 0;
        const auto origin = window->clientGeometry().topLeft().toPoint();
        const auto offset = origin - source.topLeft();
        for (int i = 0; i < layout.size(); i += 4) {
            const QRect box = QRect(QPoint(layout[i], layout[i + 1]), QPoint(layout[i + 2] - 1, layout[i + 3] - 1))
                .translated(offset).intersected(QRect(QPoint(), source.size()));
            if (box.isEmpty()) continue;
            boxes.append(box.translated(source.topLeft() - window->pos().toPoint()));
            maxHeight = std::max(maxHeight, box.height());
            labels.append({float(box.x()), float(box.y()), float(box.x() + box.width()), float(box.y() + box.height())});
        }
        if (boxes.isEmpty() || window->isDeleted()) textDamage.remove(window);
        else textDamage.insert(window, std::move(boxes));
        ink->setUniform("labelCount", int(labels.size()));
        if (labels.empty()) return;
        ink->setUniform("maxLabelHeight", float(maxHeight));
        std::sort(labels.begin(), labels.end(), [](const auto &a, const auto &b) { return a[1] < b[1]; });
        glUniform4fv(ink->uniformLocation("labels[0]"), labels.size(), labels.front().data());
    }

    /**
     * 配置普通玻璃的图标保护区、选中条与候选窗反馈。
     * @param window 当前离屏窗口
     * @param frame 对应本帧的玻璃几何
     * @param accent 当前输出的候选条颜色，未收到壁纸颜色时为空
     */
    void configureInk(EffectWindow *window, const Frame &frame, const QVector3D &accent) {
        // 1. 排除需要保留原始颜色的图标和预览。
        QVector4D icons;
        const auto offset = window->pos() - frame.bounds.topLeft();
        int trayCount = 0;
        if (window->isDock() && window->screen()) {
            const auto screen = window->screen()->name();
            icons = panelIcons.value(screen);
            icons += QVector4D(offset.x(), offset.x(), offset.x(), offset.x());
            // 与 ink.frag 的托盘数组上限一致。通常所有应用连续排列，只需上传一个矩形。
            std::array<GLfloat, 32 * 4> boxes;
            const auto region = trayIcons.value(screen);
            for (const auto &box : region) {
                if (trayCount == int(boxes.size() / 4)) break;
                const int i = 4 * trayCount++;
                boxes[i] = box.x() + offset.x();
                boxes[i + 1] = box.y() + offset.y();
                boxes[i + 2] = boxes[i] + box.width();
                boxes[i + 3] = boxes[i + 1] + box.height();
            }
            if (trayCount) glUniform4fv(ink->uniformLocation("trayIcons[0]"), trayCount, boxes.data());
        }
        ink->setUniform("trayCount", trayCount);
        ink->setUniform("sectionCount", int(frame.sections.size()));
        if (!frame.sections.isEmpty()) {
            glUniform4fv(ink->uniformLocation("sections[0]"), frame.sections.size(), frame.sections.front().data());
        }
        // 消息列表的图标列起于卡片内边距，标题行仍需参与反色。
        QRectF preview;
        const auto &source = frame.original.isEmpty() ? frame.bounds : frame.original;
        configureText(window, source);
        if (frame.radius == 24 && source.width() == 432 && window->isAppletPopup())
            preview = QRectF(25, 56, 32, source.height() - 56);
        QRectF selection;
        if (auto *dialog = window->internalWindow()) {
            selection = dialog->property("enhancerSelection").toRectF().translated(offset);
            preview = dialog->property("enhancerPreview").toRectF();
            preview.translate(offset);
            const auto column = dialog->property("enhancerIcons").toRectF().translated(offset);
            icons = QVector4D(column.left(), column.right(), 0, 0);
        }
        ink->setUniform("icons", icons);
        ink->setUniform("preview", QVector4D(preview.x(), preview.y(), preview.width(), preview.height()));
        ink->setUniform("selection", QVector4D(selection.x(), selection.y(), selection.width(), selection.height()));
        ink->setUniform("extent", QVector2D(source.width(), source.height()));
        ink->setUniform("launcher", frame.launcher ? 1 : 0);
        ink->setUniform("plasmaTooltip", window->isTooltip() && !window->internalWindow()
            && window->windowClass().startsWith(QLatin1String("plasmashell ")) ? 1 : 0);
        ink->setUniform("solidSelections", frame.solidSelections ? 1 : 0);
        ink->setUniform("inputBase", frame.candidate ? 0.61f : 0.0f);
        // 2. 只让多行候选窗推进打字动效与入场淡入。
        QVector4D imeEars(0, 0, 0, 0);
        QVector4D imeFx(2, 1, 0, 0);
        QVector2D imeBead(-1, 0);
        if (frame.candidate && !accent.isNull()) {
            const auto motion = ime->frame(imeClock.elapsed(), animationTime(std::chrono::milliseconds(100)).count(),
                                           frame.bounds.width(), frame.bounds.height());
            imeBead = QVector2D(motion.bead_y, motion.bead_vel);
            if (motion.repaint) {
                // 猫耳在玻璃上沿之外，重绘范围需包含候选窗的阴影留白。
                effects->addRepaint(window->frameGeometry().rounded());
                imeEars = QVector4D(motion.ear_grow, motion.twitch_left, motion.twitch_right, motion.ear_glow);
                imeFx = QVector4D(motion.streak, motion.blink_scale, motion.bead_squash, motion.mini_life);
            }
        }
        ink->setUniform("imeEars", imeEars);
        ink->setUniform("imeFx", imeFx);
        ink->setUniform("imeBead", imeBead);
        ink->setUniform("sampler", 0);
    }

    void observePortal(EffectWindow *w) {
        if (!w || w->isDeleted() || !w->isNormalWindow() || w->isDock() || w->isDesktop() || w->isPopupWindow()) return;
        windowOutputs.insert(w, w->screen());
        connect(w, &EffectWindow::windowFrameGeometryChanged, this, [this, w] {
            if (w->isDeleted()) return;
            LogicalOutput *prev = windowOutputs.value(w, nullptr);
            LogicalOutput *next = w->screen();
            windowOutputs.insert(w, next);
            if (!prev || !next || prev == next) return;
            if (w != effects->activeWindow() || !w->isVisible() || w->isMinimized() || effects->isScreenLocked()) return;
            triggerPortal(prev, next, w->frameGeometry().rounded());
        });
    }

    void triggerPortal(LogicalOutput *from, LogicalOutput *to, const Rect &winGeo) {
        const auto now = WindowEdges::Clock::now();
        // 与 screenpass 保持一致的 300ms 冷却防抖，避免贴边晃动反复触发双屏光缝重绘。
        if (lastPortalAt.time_since_epoch().count() > 0
            && std::chrono::duration_cast<std::chrono::milliseconds>(now - lastPortalAt).count() < 300) {
            return;
        }
        const Rect a = from->geometry();
        const Rect b = to->geometry();
        const int thick = 28;
        const QVector3D tint = accents.value(to->name(), QVector3D(0.49f, 0.78f, 1.0f));

        const int overlapTop = std::max(a.top(), b.top());
        const int overlapBottom = std::min(a.bottom(), b.bottom());
        if (overlapBottom - overlapTop >= 80 && (std::abs(a.right() - b.left()) <= 2 || std::abs(b.right() - a.left()) <= 2)) {
            const int span = std::clamp(int(winGeo.height() * 0.92), 220, overlapBottom - overlapTop);
            const int y = std::clamp(int(winGeo.y() + winGeo.height() / 2) - span / 2, overlapTop, overlapBottom - span);
            const bool rightExit = std::abs(a.right() - b.left()) <= 2;
            const Rect fromRect(rightExit ? a.right() - thick : a.left(), y, thick, span);
            const Rect toRect(rightExit ? b.left() : b.right() - thick, y, thick, span);
            lastPortalAt = now;
            setPortal(from, {{fromRect, rightExit ? 1.0f : -1.0f, tint, now, 420.0f, 1.0f}});
            setPortal(to, {{toRect, rightExit ? -1.0f : 1.0f, tint, now, 420.0f, 1.0f}});
            return;
        }
        const int overlapLeft = std::max(a.left(), b.left());
        const int overlapRight = std::min(a.right(), b.right());
        if (overlapRight - overlapLeft >= 80 && (std::abs(a.bottom() - b.top()) <= 2 || std::abs(b.bottom() - a.top()) <= 2)) {
            const int span = std::clamp(int(winGeo.width() * 0.92), 220, overlapRight - overlapLeft);
            const int x = std::clamp(int(winGeo.x() + winGeo.width() / 2) - span / 2, overlapLeft, overlapRight - span);
            const bool bottomExit = std::abs(a.bottom() - b.top()) <= 2;
            const Rect fromRect(x, bottomExit ? a.bottom() - thick : a.top(), span, thick);
            const Rect toRect(x, bottomExit ? b.top() : b.bottom() - thick, span, thick);
            lastPortalAt = now;
            setPortal(from, {{fromRect, bottomExit ? 2.0f : -2.0f, tint, now, 420.0f, 1.0f}});
            setPortal(to, {{toRect, bottomExit ? -2.0f : 2.0f, tint, now, 420.0f, 1.0f}});
        }
    }

    LogicalOutput *activeFocusScreen() const {
        if (effects->screens().size() <= 1) return nullptr;
        if (auto *w = effects->activeWindow()) {
            if (!w->isDeleted() && !w->isDesktop() && w->screen()) return w->screen();
        }
        return effects->activeScreen();
    }

    void syncPanelFocus() {
        const auto screens = effects->screens();
        if (screens.size() <= 1) {
            if (!panelFocus.isEmpty()) {
                panelFocus.clear();
                for (auto *out : screens) repaintPanel(out->name());
            }
            return;
        }
        auto *active = activeFocusScreen();
        if (active && !lastFocusScreenName.isEmpty() && lastFocusScreenName != active->name()
            && edgeGlowEnabled && !effects->isScreenLocked()) {
            const QVector3D tint = accents.value(active->name(), QVector3D(0.49f, 0.78f, 1.0f));
            triggerPerimeterGlow(active, tint, 350.0f, 0.50f, 12);
        }
        if (active) lastFocusScreenName = active->name();
        const auto now = WindowEdges::Clock::now();
        for (auto *out : screens) {
            const QString name = out->name();
            const float target = (!active || out == active) ? 1.0f : 0.76f;
            auto it = panelFocus.find(name);
            if (it == panelFocus.end()) {
                if (target < 0.999f) {
                    panelFocus.insert(name, {1.0f, target, now});
                    repaintPanel(name);
                }
            } else if (std::abs(it->to - target) > 0.001f) {
                const float cur = it->value(now);
                *it = {cur, target, now};
                repaintPanel(name);
            }
        }
    }

    float currentPanelFocus(EffectWindow *window, bool *animating = nullptr) const {
        if (animating) *animating = false;
        if (!window || !window->isDock() || !window->screen() || effects->screens().size() <= 1)
            return 1.0f;
        const auto it = panelFocus.constFind(window->screen()->name());
        if (it == panelFocus.cend()) return 1.0f;
        const auto now = WindowEdges::Clock::now();
        if (animating) *animating = it->animating(now);
        return it->value(now);
    }

    void setPortal(LogicalOutput *screen, const QVector<PortalSide> &items) {
        if (!screen) return;
        const auto prev = portals.find(screen);
        if (prev != portals.end()) {
            for (const auto &old : std::as_const(*prev)) effects->addRepaint(old.rect);
        }
        if (items.isEmpty()) {
            portals.remove(screen);
            return;
        }
        portals.insert(screen, items);
        for (const auto &item : items) effects->addRepaint(item.rect);
    }

    void triggerPerimeterGlow(LogicalOutput *screen, const QVector3D &tint, float durationMs, float strength, int thick) {
        if (!screen) return;
        const Rect geo = screen->geometry();
        const int topInset = std::min(44, std::max(0, geo.height() / 4));
        const int sideH = std::max(0, geo.height() - topInset);
        const auto now = WindowEdges::Clock::now();
        QVector<PortalSide> strips;
        if (sideH > 0) {
            strips.push_back({Rect(geo.left(), geo.top() + topInset, thick, sideH), -1.0f, tint, now, durationMs, strength});
            strips.push_back({Rect(geo.right() - thick, geo.top() + topInset, thick, sideH), 1.0f, tint, now, durationMs, strength});
        }
        strips.push_back({Rect(geo.left(), geo.bottom() - thick, geo.width(), thick), 2.0f, tint, now, durationMs, strength});
        setPortal(screen, strips);
    }

    bool ensureContour() {
        if (contour) return true;
        if (contourFailed) return false;
        contour = ShaderManager::instance()->generateShaderFromFile(ShaderTrait::MapTexture,
            shaderRoot() + QStringLiteral("lens.vert"), shaderRoot() + QStringLiteral("edges.frag"));
        if (!contour) {
            contourFailed = true;
            return false;
        }
        return true;
    }

    void drawPortalQuad(const RenderTarget &target, const RenderViewport &view, const Rect &rect,
                        float side, float intensity, float t, const QVector3D &tint) {
        auto *vbo = GLVertexBuffer::streamingBuffer();
        vbo->reset();
        vbo->setAttribLayout(std::span(GLVertexBuffer::GLVertex2DLayout), sizeof(GLVertex2D));
        auto vertices = vbo->map<GLVertex2D>(6);
        if (!vertices) return;
        const Rect scaled = rect.scaled(view.scale()).rounded();
        int index = 0;
        for (const auto &p : {QPoint(0,0), QPoint(1,0), QPoint(0,1), QPoint(0,1), QPoint(1,0), QPoint(1,1)}) {
            (*vertices)[index++] = GLVertex2D{
                QVector2D(scaled.x() + p.x() * scaled.width(), scaled.y() + p.y() * scaled.height()),
                QVector2D(p.x() * rect.width(), p.y() * rect.height())};
        }
        vbo->unmap();

        ShaderBinder bind(contour.get());
        const auto &colors = target.colorDescription();
        const double white = colors->transferFunction().whiteNitsToEncoded(colors->referenceLuminance());
        contour->setUniform("projection", view.projectionMatrix());
        contour->setUniform("white", white > 0 && white < 1 ? float(white) : 1.f);
        contour->setUniform("nearPage", QVector4D(tint.x(), tint.y(), tint.z(), 1.0f));
        contour->setUniform("farPage", QVector4D(0, 0, 0, 0));
        contour->setUniform("top", QVector4D(0, 0, 0, 0));
        contour->setUniform("turn", 0.0f);
        contour->setUniform("portal", QVector4D(side, intensity, t, 0.0f));
        contour->setUniform("box", QVector4D(rect.x(), rect.y(), rect.width(), rect.height()));
        vbo->bindArrays();
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        vbo->draw(GL_TRIANGLES, 0, 6);
        glDisable(GL_BLEND);
        vbo->unbindArrays();
    }

    static std::array<Rect, 3> maxShadowStrips(EffectWindow *window) {
        if (!window || !window->screen() || window->isFullScreen() || window->isDeleted()) return {};
        const Rect geo = window->frameGeometry().rounded();
        const Rect sgeo = window->screen()->geometry();
        const int leftGap = std::clamp(geo.left() - sgeo.left(), 0, 8);
        const int rightGap = std::clamp(sgeo.right() - geo.right(), 0, 8);
        const int bottomGap = std::clamp(sgeo.bottom() - geo.bottom(), 0, 8);
        if (leftGap < 2 && rightGap < 2 && bottomGap < 2) return {};
        return {{
            leftGap >= 2 ? Rect(geo.left() - leftGap, geo.top(), leftGap, geo.height()) : Rect(),
            rightGap >= 2 ? Rect(geo.right(), geo.top(), rightGap, geo.height()) : Rect(),
            bottomGap >= 2 ? Rect(geo.left() - leftGap, geo.bottom(), geo.width() + leftGap + rightGap, bottomGap) : Rect(),
        }};
    }

    // 切换、关闭或还原最大化窗口时主动重绘旧/新留白阴影带，防止静止壁纸留下 6px 残影。
    void syncMaxShadow(LogicalOutput *screen, EffectWindow *front) {
        const auto next = maxShadowStrips(front);
        const bool hasNext = std::any_of(next.begin(), next.end(), [](const Rect &r) { return !r.isEmpty(); });
        auto it = maxShadows.find(screen);
        if (it == maxShadows.end()) {
            if (!hasNext) return;
            maxShadows.insert(screen, {front, next});
            for (const auto &r : next) if (!r.isEmpty()) effects->addRepaint(r);
            return;
        }
        if (it->window == front && it->strips == next) return;
        for (const auto &r : it->strips) if (!r.isEmpty()) effects->addRepaint(r);
        if (!hasNext) {
            maxShadows.erase(it);
            return;
        }
        for (const auto &r : next) if (!r.isEmpty()) effects->addRepaint(r);
        it->window = front;
        it->strips = next;
    }

    void paintMaxShadow(const RenderTarget &target, const RenderViewport &view,
                        EffectWindow *window, const Region &damage, float opacity) {
        if (opacity <= 0.05f) return;
        const auto rects = maxShadowStrips(window);
        if (rects[0].isEmpty() && rects[1].isEmpty() && rects[2].isEmpty()) return;
        if (!ensureContour()) return;

        constexpr std::array<float, 3> sides{{-3.0f, 3.0f, 4.0f}};
        const std::array<float, 3> alphas{{0.20f * opacity, 0.20f * opacity, 0.28f * opacity}};
        for (std::size_t i = 0; i < rects.size(); ++i) {
            if (rects[i].isEmpty()) continue;
            if (damage != Region::infinite() && !damage.intersects(view.mapToDeviceCoordinatesAligned(rects[i]))) continue;
            drawPortalQuad(target, view, rects[i], sides[i], alphas[i], 0.0f, QVector3D(0, 0, 0));
        }
    }

    void paintPortal(const RenderTarget &target, const RenderViewport &view, LogicalOutput *screen) {
        auto it = portals.find(screen);
        if (it == portals.end()) return;
        if (!ensureContour()) {
            portals.erase(it);
            return;
        }
        const auto now = WindowEdges::Clock::now();
        auto &list = it.value();
        for (int i = list.size() - 1; i >= 0; --i) {
            const auto &item = list[i];
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - item.started).count();
            if (elapsed >= item.durationMs) {
                effects->addRepaint(item.rect);
                list.removeAt(i);
                continue;
            }
            const float t = float(elapsed) / item.durationMs;
            const float intensity = (t < 0.22f ? (t / 0.22f) : std::pow(1.0f - (t - 0.22f) / 0.78f, 1.35f)) * item.strength;
            drawPortalQuad(target, view, item.rect, item.side, intensity, t, item.tint);
            ++portalDraws;
            effects->addRepaint(item.rect);
        }
        if (list.isEmpty()) portals.erase(it);
    }

    // 窗口可能先于首份布局出现。收到新范围后仅重绘该窗口，关闭时清掉记录。
    void updateLayout(QHash<uint, QList<int>> &cache, uint id, const QList<int> &areas, const char *prefix) {
        if (!id || areas.size() % 4 || areas.size() > GlassText::maxAreas * 4) return;
        if (std::any_of(areas.begin(), areas.end(), [](int pos) { return pos < -2 || pos > 8192; })) return;
        if (areas.isEmpty()) cache.remove(id);
        else cache.insert(id, areas);
        for (auto *window : effects->stackingOrder()) {
            if (!window->isDeleted() && window->surface() && window->surface()->id() == id
                && window->windowClass().startsWith(QLatin1String(prefix))) {
                textDamage.remove(window);
                if (!areas.isEmpty()) effects->addRepaint(window->frameGeometry().rounded());
                break;
            }
        }
    }

private Q_SLOTS:
    void plasmaLayout(uint id, const QList<int> &areas) {
        updateLayout(plasmaText, id, areas, "plasmashell ");
    }
    void settingsLayout(uint id, const QList<int> &areas) {
        updateLayout(settingsText, id, areas, "desktop-enhancer-settings ");
    }

    /**
     * @param mode Fcitx 的状态提示编号，切回普通输入或失焦时为零
     */
    void modeHint(uint mode) {
        sealExit.stop();
        if (!mode) {
            // 淡出末尾保留 Rust 尾帧，避免 D-Bus 早于 Wayland 表面隐藏时闪回原框。
            if (sealMode && sealClock.elapsed() >= 420 && sealClock.elapsed() < 900) return;
            sealMode = 0;
            repaintHint();
            return;
        }
        sealMode = mode <= 3 ? mode : 0;
        if (!sealMode) return;
        sealClock.start();
        if (animationTime(std::chrono::milliseconds(100)).count() > 1) sealExit.start(493);
        repaintHint();
    }

    /**
     * @param row Fcitx 高亮候选行索引（含顶部预编辑行偏移，无候选时为 -1）
     * @param total 候选窗总行数
     */
    void candidateRow(int row, int total) {
        ime->set_row(imeClock.elapsed(), animationTime(std::chrono::milliseconds(100)).count(), row, total);
        repaintHint();
    }

    // 总线与 Wayland 表面可能先后到达，只给仍可见的输入面板补帧。
    void repaintHint() {
        auto pad = [this](const RectF &geo) {
            return (sealMode ? geo.adjusted(0, -10, 0, 10) : geo).rounded();
        };
        if (isImeWindow(candidateWindow))
            effects->addRepaint(pad(candidateWindow->frameGeometry()));
        for (auto *window : effects->stackingOrder()) {
            if (window != candidateWindow && isImeWindow(window))
                effects->addRepaint(pad(window->frameGeometry()));
        }
    }

    void paletteChanged(const QString &iface, const QVariantMap &changed, const QStringList &invalid) {
        if (iface != paletteInterface) return;
        if (changed.contains("Colors")) setPalette(changed.value("Colors").toString());
        else if (invalid.contains("Colors")) readPalette();
    }

    void reloadEdgeOptions() {
        if (optionsPath.isEmpty()) return;
        if (!optionsWatcher.files().contains(optionsPath)) {
            const auto dir = QFileInfo(optionsPath).absolutePath();
            if (optionsWatcher.addPath(optionsPath)) {
                if (optionsWatcher.directories().contains(dir)) optionsWatcher.removePath(dir);
            } else if (!optionsWatcher.directories().contains(dir)) {
                optionsWatcher.addPath(dir);
            }
        }
        QFile file(optionsPath);
        if (!file.open(QIODevice::ReadOnly)) {
            edgeGlowEnabled = true;
            return;
        }
        const auto doc = QJsonDocument::fromJson(file.readAll());
        if (doc.isObject() && doc.object().contains(QLatin1String("edge_glow"))) {
            edgeGlowEnabled = doc.object().value(QLatin1String("edge_glow")).toBool(true);
        } else {
            edgeGlowEnabled = true;
        }
    }

    void previewEdge() {
        if (effects->isScreenLocked()) return;
        LogicalOutput *target = effects->activeScreen();
        if (!target) return;
        const Rect geo = target->geometry();
        const int mode = previewStep++ % 4;
        const auto now = WindowEdges::Clock::now();
        if (mode == 3) {
            const QVector3D tint = accents.value(target->name(), QVector3D(0.49f, 0.78f, 1.0f));
            triggerPerimeterGlow(target, tint, 480.0f, 0.58f, 14);
        } else if (mode == 2) {
            // 底部电源脉冲预览（翡翠绿）
            const int thick = 22;
            const int span = std::clamp(int(geo.width() * 0.56), 240, geo.width());
            const Rect rect(geo.x() + (geo.width() - span) / 2, geo.bottom() - thick, span, thick);
            setPortal(target, {{rect, 2.0f, QVector3D(0.42f, 0.92f, 0.70f), now, 520.0f, 1.0f}});
        } else {
            // 左右虚拟桌面边界弹性光晕预览（壁纸主色）
            const bool atStart = (mode == 0);
            const int thick = 22;
            const int span = std::clamp(int(geo.height() * 0.52), 180, geo.height());
            const int y = geo.y() + (geo.height() - span) / 2;
            const Rect rect(atStart ? geo.left() : geo.right() - thick, y, thick, span);
            const QVector3D tint = accents.value(target->name(), QVector3D(0.49f, 0.78f, 1.0f));
            setPortal(target, {{rect, atStart ? -1.0f : 1.0f, tint, now, 420.0f, 1.0f}});
        }
    }

    void edgeBreath(float r, float g, float b, int durationMs) {
        if (!edgeGlowEnabled || effects->isScreenLocked()) return;
        LogicalOutput *target = activeFocusScreen();
        if (!target) target = effects->activeScreen();
        if (!target) return;
        const QVector3D tint(std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f));
        triggerPerimeterGlow(target, tint, float(std::clamp(durationMs, 240, 1000)), 0.60f, 16);
    }

    void upowerChanged(const QString &iface, const QVariantMap &changed, const QStringList &) {
        if (!edgeGlowEnabled || iface != QLatin1String("org.freedesktop.UPower")
            || !changed.contains(QStringLiteral("OnBattery"))
            || effects->isScreenLocked()) return;
        const bool onBattery = changed.value(QStringLiteral("OnBattery")).toBool();
        const QVector3D tint = onBattery ? QVector3D(0.98f, 0.70f, 0.38f) : QVector3D(0.42f, 0.92f, 0.70f);
        const auto now = WindowEdges::Clock::now();
        for (auto *screen : effects->screens()) {
            const Rect geo = screen->geometry();
            const int thick = 22;
            const int span = std::clamp(int(geo.width() * 0.56), 240, geo.width());
            const Rect rect(geo.x() + (geo.width() - span) / 2, geo.bottom() - thick, span, thick);
            setPortal(screen, {{rect, 2.0f, tint, now, 520.0f, 1.0f}});
        }
    }

    // 图标列更新时只重绘所属顶栏，静态桌面不请求下一帧。
    void updateIcons(const QString &screen, int left, int right, int start, int end) {
        const QVector4D areas(left, right, start, end);
        if (panelIcons.value(screen) == areas) return;
        panelIcons.insert(screen, areas);
        repaintPanel(screen);
    }

    /**
     * 合并本屏应用图标的相邻矩形，保留中间可反色的系统符号。
     * @param screen 面板所属的输出名称
     * @param boxes 面板逻辑坐标下的 x、y、宽和高，空列表表示托盘已清空
     */
    void updateTrayIcons(const QString &screen, const QList<int> &boxes) {
        if (boxes.size() % 4) return;
        QRegion region;
        for (qsizetype i = 0; i < boxes.size(); i += 4)
            region += QRect(boxes[i], boxes[i + 1], boxes[i + 2], boxes[i + 3]);
        if (trayIcons.value(screen) == region) return;
        if (region.isEmpty()) trayIcons.remove(screen);
        else trayIcons.insert(screen, region);
        repaintPanel(screen);
    }

    /**
     * @param screen 顶栏输出名
     * @param surface 托盘本次展开的表面编号，零表示清除
     * @param center 入口在面板内的横坐标，单位为逻辑像素
     * @param duration 面板本次移动时长，单位为毫秒
     */
    void updateTrayLink(const QString &screen, uint surface, int center, int duration) {
        // 1. 收起和重新打开时擦除旧入口，不把另一块屏幕上的弹窗接过来。
        const auto old = trayLinks.take(screen);
        if (old.surface) effects->addRepaint(old.damage);
        const auto *output = effects->findScreen(screen);
        if (!output || !surface || center < 0 || center >= output->geometry().width()) return;
        // 2. 仅换页需要插值。限制重绘为本次移动经过的面板下沿，最后一帧缩回入口宽度。
        const auto now = WindowEdges::Clock::now();
        const auto area = output->geometry();
        const int x = area.x() + center;
        const int ms = old.surface == surface ? std::clamp(duration, 0, 1000) : 0;
        const auto from = ms ? old.position(now) : x;
        const Rect region(std::min(x, qRound(from)) - 30, area.y(), std::abs(qRound(from) - x) + 60, 116);
        const auto dirty = region & area;
        trayLinks.insert(screen, {surface, from, x, now, std::chrono::milliseconds(ms), dirty});
        effects->addRepaint(dirty);
    }

    /**
     * 图标位置变化时只请求对应屏幕上的面板重绘。
     * @param screen 面板所在输出的名称
     */
    void repaintPanel(const QString &screen) {
        for (auto *window : effects->stackingOrder()) {
            if (window->isDock() && window->screen() && window->screen()->name() == screen)
                effects->addRepaint(window->frameGeometry().rounded());
        }
    }

private:
    // 热加载时读取一次，避免旧请求在新壁纸生效后覆盖主色。
    void readPalette() {
        auto request = QDBusMessage::createMethodCall(plasmaService, palettePath, propertiesInterface, "Get");
        request.setAutoStartService(false);
        request << paletteInterface << QStringLiteral("Colors");
        auto *job = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(request), this);
        connect(job, &QDBusPendingCallWatcher::finished, this, [this, job, pending = ++paletteGeneration] {
            QDBusPendingReply<QDBusVariant> reply = *job;
            job->deleteLater();
            if (pending == paletteGeneration && reply.isValid())
                setPalette(reply.value().variant().toString());
        });
    }

    /**
     * 缓存各屏选中颜色。已有的输入法候选窗可在原地换色。
     * @param palette 屏幕名到 RGB 色值的 JSON 映射，无效或断开的输出使用原有主题。
     */
    void setPalette(const QString &palette) {
        // 1. 在属性更新时完成色值解析，不在逐帧合成中转换字符串。
        ++paletteGeneration;
        const auto colors = QJsonDocument::fromJson(palette.toUtf8()).toVariant().toMap();
        QHash<QString, QVector3D> next;
        for (auto it = colors.cbegin(); it != colors.cend(); ++it) {
            const QColor color = QColor::fromString(it.value().toString());
            if (color.isValid()) next.insert(it.key(), QVector3D(color.redF(), color.greenF(), color.blueF()));
        }
        if (next == accents) return;
        accents.swap(next);
        // 2. 切换器由 QML 异步刷新，仅输入法需要显式请求重绘。
        for (auto *window : effects->stackingOrder()) {
            if (window->isInputMethod() || (window->isX11Client() && window->isComboBox()
                                          && window->windowClass() == QLatin1String("fcitx fcitx")))
                effects->addRepaint(window->frameGeometry().rounded());
        }
    }

    /**
     * 只在状态改变时异步发布一个会话总线名称，不传递窗口内容，不等待总线回复。
     * @param ready 原生模糊和折射都已成功绘制时为 true
     */
    void announce(bool ready) {
        if (announced == ready) return;
        announced = ready;
        const QString dbus = QStringLiteral("org.freedesktop.DBus");
        auto call = QDBusMessage::createMethodCall(dbus, "/org/freedesktop/DBus", dbus,
            ready ? QStringLiteral("RequestName") : QStringLiteral("ReleaseName"));
        call << QStringLiteral("org.desktopenhancer.Desktop.Optics");
        // 已被占用时不排队，避免特效卸载后仍持有名称。
        if (ready) call << uint(4);
        QDBusConnection::sessionBus().call(call, QDBus::NoBlock);
    }
    void release() {
        letters.reset();
        unblurred.target.reset();
        unblurred.image.reset();
        panelSections.clear();
        // 帧缓冲先于它引用的纹理析构。
        strip.target.reset();
        popup.target.reset();
        strip.image.reset();
        popup.image.reset();
        rim.target.reset();
        rim.image.reset();
    }

    bool eligible(const RenderTarget &target, EffectWindow *window, int mask, const WindowPaintData &data) const {
        if (window->isLockScreen() || !target.framebuffer() ||
            target.framebuffer() != GLFramebuffer::currentFramebuffer()) return false;
        // 只放行顶栏展开时的等比缩放。概览、滑动、扭曲和普通窗口仍由原特效绘制。
        if (window->isDeleted() || (mask & PAINT_WINDOW_TRANSFORMED) || data.xTranslation()
            || data.yTranslation() || data.xScale() != 1 || data.yScale() != 1) {
            if (!window->isAppletPopup() || !window->data(WindowForceBlurRole).toBool()
                || data.xScale() < 0.92 - 1e-5 || data.xScale() > 1 || data.xScale() != data.yScale()
                || data.rotationAngle() || (window->isDeleted() && !popupMasks.contains(window))) return false;
        }
        return supportedOutput(target);
    }

    bool supportedOutput(const RenderTarget &target) const {
        // 旋转输出或缺少直接复制支持时，KWin 会改用共享顶点缓冲绘制。避免改写已绑定的玻璃几何。
        const auto *context = EglContext::currentContext();
        if (!context || !context->supportsBlits()) return false;
        const auto transform = target.texture() ? target.texture()->contentTransform() : OutputTransform();
        if (transform != OutputTransform::Normal && transform != OutputTransform::FlipX &&
            transform != OutputTransform::FlipY) return false;
        const auto type = target.colorDescription()->transferFunction().type;
        return type == TransferFunction::sRGB || type == TransferFunction::gamma22;
    }

    /**
     * 按本次桌面平移后的实际裁切区收集上沿，避免将另一屏或空桌面带入弧线。
     * @param view 当前输出的视口
     * @param window KWin 刚绘制的窗口
     * @param data 本次合成的位移与缩放
     * @param damage 本次桌面在设备坐标下的有效裁切范围
     */
    void trackSlide(const RenderViewport &view, EffectWindow *window, const WindowPaintData &data, const Region &damage) {
        // 1. 仅横向平移时窗口仍紧贴顶栏，排除全屏、浮窗及同一窗口在其他输出上的回调。
        if (!window->isNormalWindow() || window->isDeleted() || window->isFullScreen() || window->isMinimized()
            || window->isSkipSwitcher() || !window->window() || window->window()->maximizeMode() != MaximizeFull
            || window->screen() != edgePass.panel->screen() || data.yTranslation() != 0
            || data.xScale() != 1 || data.yScale() != 1 || data.opacity() <= 0) return;
        const auto band = WindowEdges::headerBand(window->frameGeometry().rounded(), edgePass.panel->frameGeometry().rounded());
        if (band.isEmpty() || !view.renderRect().contains(band)) return;
        // 2. 合并每个桌面露出的部分。后续只在顶栏下方取一次合成色。
        edgePass.includeSlide(band, qRound(data.xTranslation()), view.mapFromDeviceCoordinatesAligned(damage));
    }

    /**
     * 每个输出只提交一次边缘，前台窗口变形或局部重绘时仍沿用本帧的合成结果。
     * @param target 本屏主合成目标，切换帧缓冲后放弃本次绘制
     * @param view 当前输出的视口
     */
    void flushEdges(const RenderTarget &target, const RenderViewport &view) {
        if (edgePass.header.isEmpty() && edgePass.bottomClip.isEmpty()) return;
        // 1. 在上层窗口覆盖取色行前一起提交上沿和页边。
        if (target.framebuffer() && target.framebuffer() == GLFramebuffer::currentFramebuffer()
            && supportedOutput(target)) {
            if (blur && !edgePass.header.isEmpty()) paintEdges(target, view, Edge::Header, {});
            if (edgePass.front && !edgePass.bottomClip.isEmpty()) paintEdges(target, view, Edge::Pages, {});
        }
        // 2. 清空本帧任务，屏幕收尾时不重复混色。
        edgePass.header = {};
        edgePass.bottomClip = {};
    }

    void prepare(Frame &frame, const RenderViewport &view, EffectWindow *window, const Region &damage,
                 const WindowPaintData &data);
    bool paintLens(Frame &frame, const RenderTarget &target, const RenderViewport &view, float opacity);
    enum class Edge { Header, Tray, Pages };
    void paintEdges(const RenderTarget &target, const RenderViewport &view, Edge edge, const Region &damage,
                    const Rect &link = {}, float opacity = 1.f);
};

/**
 * 绘制窗口上沿、托盘接缝或独立页边，每次仅处理同一类轮廓。
 * @param target 当前屏幕的合成目标
 * @param view 当前屏幕视口
 * @param edge 当前绘制的轮廓类型
 * @param damage 仅托盘接缝依赖弹窗的取色行，上沿使用已补齐的屏幕损伤区
 * @param link 仅托盘接缝需要的区域
 * @param opacity 托盘弹窗的合成透明度
 */
void Optics::paintEdges(const RenderTarget &target, const RenderViewport &view, Edge edge, const Region &damage,
                        const Rect &link, float opacity) {
    // 1. 顶栏按当前遮罩分段，所有弧线共用一次取色。页边不依赖窗口纹理。
    QVarLengthArray<Rect, 4> parts;
    QVector4D sampling;
    if (edge == Edge::Header) {
        const auto &top = edgePass.header;
        if (!edgePass.panel || edgePass.panel->isDeleted() || !view.renderRect().contains(top)) return;
        Frame panel;
        for (const auto &box : WindowEdges::shoulders(top, shapes(edgePass.panel, panel))) {
            if (!edgePass.sliding) {
                parts.append(box);
                continue;
            }
            for (const auto &clip : edgePass.slideClip.rects()) {
                const Rect slice = box & clip;
                if (!slice.isEmpty()) parts.append(slice);
            }
        }
        const Rect source(top.x() + 16, top.bottom() + 1, top.width() - 32, 2);
        const int width = source.width() / 6;
        if (parts.empty() || width <= 0 || width > 1280
            || !rim.reserve(QSize(width, 1))
            || !rim.target->blitFromRenderTarget(target, view, source, Rect(0, 0, width, 1))) return;
        sampling = QVector4D(source.x(), 0, float(width) / (source.width() * rim.image->size().width()), 0);
    } else if (edge == Edge::Tray) {
        if (link.isEmpty() || !view.renderRect().contains(link)) return;
        parts.append(link);
        // 同一行纹理左右存放弹窗和面板的底色。避开图标、文字以及面板上的活动短线。
        const Rect source(link.x(), link.bottom() + 2, link.width(), 2);
        const Rect upper(link.x(), link.top() - 2, link.width(), 2);
        const int width = link.width() / 4;
        if (!damage.contains(view.mapToDeviceCoordinatesAligned(source))
            || !rim.reserve(QSize(2 * width, 1))
            || !rim.target->blitFromRenderTarget(target, view, source, Rect(0, 0, width, 1))
            || !rim.target->blitFromRenderTarget(target, view, upper, Rect(width, 0, width, 1))) return;
        const float span = float(width) / rim.image->size().width();
        sampling = QVector4D(span, opacity, -span / source.width(), 0.5f / rim.image->size().width());
    } else {
        if (edgePass.bottomClip.isEmpty() || !view.renderRect().contains(edgePass.bottom)) return;
        parts.append(edgePass.bottomClip);
    }

    // 2. 独立编译边缘着色器。不可用时仅跳过轮廓，玻璃和自适应字色继续工作。
    if (!contour) {
        contour = ShaderManager::instance()->generateShaderFromFile(ShaderTrait::MapTexture,
            shaderRoot() + QStringLiteral("lens.vert"), shaderRoot() + QStringLiteral("edges.frag"));
        if (!contour) {
            contourFailed = true;
            return;
        }
    }
    auto *vbo = GLVertexBuffer::streamingBuffer();
    vbo->reset();
    vbo->setAttribLayout(std::span(GLVertexBuffer::GLVertex2DLayout), sizeof(GLVertex2D));
    auto vertices = vbo->map<GLVertex2D>(6 * parts.size());
    if (!vertices) return;
    int index = 0;
    for (const auto &part : std::as_const(parts)) {
        const Rect &whole = edge == Edge::Pages ? edgePass.bottom : part;
        const Rect scaled = part.scaled(view.scale()).rounded();
        // 裁切只缩短顶点区间。按完整页边的设备坐标插值，分数缩放下仍与整条绘制对齐。
        const Rect full = whole.scaled(view.scale()).rounded();
        const float ratio = float(whole.width()) / full.width();
        for (const auto &p : {QPoint(0,0), QPoint(1,0), QPoint(0,1), QPoint(0,1), QPoint(1,0), QPoint(1,1)}) {
            const int x = scaled.x() + p.x() * scaled.width();
            (*vertices)[index++] = GLVertex2D{
                QVector2D(x, scaled.y() + p.y() * scaled.height()),
                QVector2D((x - full.x()) * ratio, p.y() * part.height())};
        }
    }
    vbo->unmap();

    // 3. 上沿和接缝沿用输出本身的色值，只有图标页边需要换算 HDR 参考白。
    ShaderBinder bind(contour.get());
    const auto &colors = target.colorDescription();
    const double white = colors->transferFunction().whiteNitsToEncoded(colors->referenceLuminance());
    contour->setUniform("projection", view.projectionMatrix());
    contour->setUniform("rim", 0);
    contour->setUniform("white", white > 0 && white < 1 ? float(white) : 1.f);
    contour->setUniform("nearPage", edgePass.pages[0]);
    contour->setUniform("farPage", edgePass.pages[1]);
    contour->setUniform("turn", edgePass.turn);
    contour->setUniform("portal", QVector4D(0, 0, 0, 0));
    vbo->bindArrays();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    if (edge != Edge::Pages) rim.image->bind();
    contour->setUniform("top", sampling);
    for (qsizetype i = 0; i < parts.size(); ++i) {
        const Rect &box = edge == Edge::Pages ? edgePass.bottom : parts[i];
        contour->setUniform("box", QVector4D(box.x(), box.y(), box.width(), box.height()));
        vbo->draw(GL_TRIANGLES, 6 * i, 6);
    }
    if (edge != Edge::Pages) rim.image->unbind();
    glDisable(GL_BLEND);
    vbo->unbindArrays();
    if (edge == Edge::Header) {
        ++headers;
    } else if (edge == Edge::Tray) {
        ++linkedDraws;
    } else {
        const Rect &part = edgePass.bottomClip;
        const Rect &whole = edgePass.bottom;
        ++pages;
        if (!edgePass.frontSeen) ++withoutFront;
        clippedPixels += part.width() * whole.height();
        fullPixels += whole.width() * whole.height();
    }
}

/**
 * 为本轮实际重绘的玻璃区域准备采样范围和缓冲区。
 * @param frame 本次合成的局部状态，失败时保持未绑定
 * @param view 当前显示器的视口和缩放
 * @param window 即将绘制的玻璃窗口
 * @param damage 本轮有效的设备像素区域
 * @param data 顶栏弹窗当前帧相对原始窗口的缩放与位移
 */
void Optics::prepare(Frame &frame, const RenderViewport &view, EffectWindow *window, const Region &damage,
                     const WindowPaintData &data) {
    // 1. 只处理单屏已知的玻璃外形，启动器按较低分辨率采样，限制总显存。
    QList<Rect> boxes;
    if (window->isDeleted()) {
        const auto cached = popupMasks.value(window);
        boxes.append(cached.box);
        frame.radius = cached.radius;
        frame.solidSelections = true;
    } else {
        boxes = shapes(window, frame);
    }
    if (boxes.isEmpty()) return;
    if (window->isAppletPopup() && boxes.size() == 1) {
        // 只记录已知弹窗的几何，收起时不访问可能已销毁的 surface。
        const auto box = boxes.front();
        if (!window->isDeleted()) popupMasks.insert(window, {box, frame.radius});
        if (window->data(WindowForceBlurRole).toBool()) {
            const auto origin = window->pos();
            const QPointF offset(data.xTranslation(), data.yTranslation());
            frame.original = box;
            boxes.front() = RectF(box).translated(-origin).scaled(data.xScale()).translated(origin + offset).rounded();
        }
    }
    // 首个窗口就是提示时也要在计算几何前准备好专用着色器。
    if (!shader) {
        const auto root = shaderRoot();
        shader = ShaderManager::instance()->generateShaderFromFile(ShaderTrait::MapTexture,
            root + QStringLiteral("lens.vert"), root + QStringLiteral("lens.frag"));
        ink = ShaderManager::instance()->generateShaderFromFile(ShaderTrait::MapTexture,
            QString(), root + QStringLiteral("ink.frag"));
        stamp = ShaderManager::instance()->generateShaderFromFile(ShaderTrait::MapTexture,
            QString(), root + QStringLiteral("seal.frag"));
        if (!shader || !ink) {
            failed = true;
            return;
        }
    }
    // 2. 保留系统模糊前的小块原图。三种标签宽度不同，固定光标侧锚点并消除外侧模糊。
    if (frame.candidate && stamp && sealMode) {
        const auto box = boxes.front();
        if (box.width() >= 44 && box.width() <= 68 && box.height() >= 36 && box.height() <= 49) {
            const auto seal = desktop_ime::seal_frame(sealMode, sealClock.elapsed(),
                animationTime(std::chrono::milliseconds(100)).count());
            if (seal.mode && !letters) letters = sealLetters();
            const Rect square(box.x() + 4, box.y() + (box.height() - 44) / 2, 44, 44);
            const Rect area = box.united(square);
            const Rect device = view.mapToRenderTarget(area);
            if (seal.mode && letters && view.renderRect().contains(area)
                && (damage == Region::infinite() || damage.contains(view.mapToDeviceCoordinatesAligned(area)))
                && unblurred.reserve(device.size(), GL_RGBA16F)) {
                unblurred.target->blitFromFramebuffer(device, Rect(QPoint(), device.size()), GL_NEAREST);
                frame.nativeMask = device;
                frame.seal = seal;
                frame.radius = 12;
                boxes.front() = square;
            } else if (seal.mode && letters && view.renderRect().contains(area)) {
                effects->addRepaint(area);
            }
        }
    }
    for (const auto &box : boxes) frame.bounds = frame.bounds.united(box);
    const auto &bounds = frame.bounds;
    if (bounds.isEmpty() || !view.renderRect().contains(bounds)) return;
    const bool panel = window->isDock();
    if (frame.launcher) {
        if (bounds.width() > 5760 || bounds.height() > 3240) return;
    } else if (panel ? (bounds.width() > 5760 || bounds.height() > 80)
                     : (bounds.width() > 1920 || bounds.height() > 1200)) return;
    const auto repaint = damage == Region::infinite() ? Region(bounds) : view.mapFromDeviceCoordinatesContained(damage) & bounds;
    if (repaint.isEmpty() || repaint.rects().size() > 24) return;
    if (frame.candidate && candidateWindow != window) {
        // 只响应输入法交付的新画面，切换候选窗时重置物理状态，避免跨窗串味。
        disconnect(candidateDamage);
        candidateWindow = window;
        ime->reset();
        imeClock.start();
        candidateDamage = connect(window, &EffectWindow::windowDamaged, this, [this] {
            ime->pulse(imeClock.elapsed(), animationTime(std::chrono::milliseconds(200)).count());
        });
    }
    if (panel && window->screen()) {
        // 遮罩最多有 24 段。首次布局或只重绘局部时，选每段本帧最大的一块有效底图，避免读到另一屏的旧纹理。
        std::sort(boxes.begin(), boxes.end(), [](const Rect &a, const Rect &b) { return a.left() < b.left(); });
        panelSections.insert(window->screen()->name(), boxes);
        for (const auto &box : std::as_const(boxes)) {
            Rect sample;
            for (const auto &dirty : repaint.rects()) {
                const Rect part = box & dirty;
                if (!part.isEmpty() && part.width() * part.height() > sample.width() * sample.height()) sample = part;
            }
            if (sample.isEmpty()) continue;
            sample.translate(-bounds.topLeft());
            frame.sections.append({float(box.right() - bounds.x()), float(sample.left()), float(sample.right()),
                                   sample.y() + 0.5f * sample.height()});
        }
    }

    // 3. 同帧多块脏区按各自的位置存放，避免后一块覆盖前一区域的文字取样。
    const auto reduced = [&](const Rect &area) {
        const int x = area.x() - bounds.x();
        const int y = area.y() - bounds.y();
        const int step = frame.step;
        return Rect(x / step, y / step, (area.width() + x % step + step - 1) / step,
                    (area.height() + y % step + step - 1) / step);
    };
    Scratch &scratch = panel ? strip : popup;
    // 首帧一次性预留展开后的尺寸，避免每次放大都重建纹理。
    const auto fullSize = frame.original.isEmpty() ? bounds.size() : frame.original.size().expandedTo(bounds.size());
    if (!scratch.reserve(reduced(Rect(bounds.topLeft(), fullSize)).size())) {
        failed = true;
        announce(false);
        release();
        return;
    }
    for (const auto &dirty : repaint.rects()) {
        const Rect ambient = reduced(dirty);
        for (const auto &box : std::as_const(boxes)) {
            if (dirty.intersects(box)) frame.patches.append({box, dirty, ambient});
        }
    }
    frame.window = window;
    frame.scratch = &scratch;
}

/**
 * 在系统已模糊的表面叠加亮度补偿与边缘折射，保留原生裁切和控件的绘制顺序。
 * @param frame 当前窗口的有效采样，离开 paintWindow 后不再使用
 * @param target 当前的合成目标
 * @param view 当前输出的坐标变换
 * @param opacity 窗口与动效合成后的不透明度
 * @return 有可供前景复用的底图时为 true
 */
bool Optics::paintLens(Frame &frame, const RenderTarget &target, const RenderViewport &view, float opacity) {
    if (frame.patches.empty() || opacity <= 0) return false;
    // 全屏启动器已有原生模糊边缘，无需绘制覆盖整个屏幕的折射层。
    if (frame.launcher) {
        for (const auto &part : frame.patches) {
            if (!frame.scratch->target->blitFromRenderTarget(target, view, part.dirty, part.ambient)) return false;
        }
        ++draws;
        return true;
    }
    // 1. 一次提交所有分段的几何。只绘制与本帧有效底图相交的部分。
    auto *vbo = GLVertexBuffer::streamingBuffer();
    vbo->reset();
    vbo->setAttribLayout(std::span(GLVertexBuffer::GLVertex2DLayout), sizeof(GLVertex2D));
    auto vertices = vbo->map<GLVertex2D>(frame.patches.size() * 6);
    if (!vertices) return false;
    int index = 0;
    for (const auto &patch : frame.patches) {
        const Rect part = patch.box & patch.dirty;
        const Rect scaled = part.scaled(view.scale()).rounded();
        const Rect local = part.translated(-frame.bounds.topLeft());
        const auto corner = [&](int x, int y) {
            return GLVertex2D{QVector2D(scaled.x() + x * scaled.width(), scaled.y() + y * scaled.height()),
                              QVector2D(local.x() + x * local.width(), local.y() + y * local.height())};
        };
        for (const auto &point : {corner(0,0), corner(1,0), corner(0,1), corner(0,1), corner(1,0), corner(1,1)})
            (*vertices)[index++] = point;
    }
    vbo->unmap();

    // 2. 复用缩小的原生模糊结果调节透色。局部纹理始终与正在写入的输出目标分离。
    auto &scratch = *frame.scratch;
    const auto size = scratch.image->size();
    const bool panel = frame.window->isDock();
    ShaderBinder bind(shader.get());
    shader->setUniform("projection", view.projectionMatrix());
    shader->setUniform("backdrop", 0);
    shader->setUniform("texel", QVector2D(1.0f / size.width(), 1.0f / size.height()));
    shader->setUniform("opacity", opacity * (frame.seal.mode ? frame.seal.opacity : 1.0f));
    const auto &colors = target.colorDescription();
    const double white = colors->transferFunction().whiteNitsToEncoded(colors->referenceLuminance());
    shader->setUniform("white", white > 0 && white < 1 ? float(white) : 1.f);
    // 候选窗紧贴文字，折射位移从最多 3.2 收到 2.6 个逻辑像素。
    const float popupWidth = frame.candidate ? 6.5f : 8.0f;
    shader->setUniform("refractionWidth", panel ? 5.0f : popupWidth);
    // 顶栏弧线的过渡宽度按输出缩放换算，最多覆盖一个逻辑像素。
    shader->setUniform("capHalfPixel", panel ? 0.5f / std::max(1.0f, float(view.scale())) : 0.0f);
    shader->setUniform("cornerRadius", frame.radius);
    shader->setUniform("sealRadius", frame.seal.radius);
    shader->setUniform("sealScale", frame.seal.mode ? frame.seal.scale : 1.0f);
    bool focusAnim = false;
    shader->setUniform("panelFocus", currentPanelFocus(frame.window, &focusAnim));
    if (focusAnim) effects->addRepaint(frame.window->frameGeometry().rounded());
    const auto uniform = [](const Rect &r) { return QVector4D(r.x(), r.y(), r.width(), r.height()); };
    Rect lastDirty;
    vbo->bindArrays();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    for (qsizetype i = 0; i < frame.patches.size(); ++i) {
        const auto &patch = frame.patches[i];
        if (patch.dirty != lastDirty) {
            if (!scratch.target->blitFromRenderTarget(target, view, patch.dirty, patch.ambient)) break;
            if (frame.seal.mode) {
                // 已取到模糊底图。先原样还原原生矩形，再让折射着色器只在 44 像素轮廓内铺回玻璃。
                GLFramebuffer::pushFramebuffer(unblurred.target.get());
                target.framebuffer()->blitFromFramebuffer(Rect(QPoint(), frame.nativeMask.size()),
                    frame.nativeMask, GL_NEAREST);
                GLFramebuffer::popFramebuffer();
            }
            lastDirty = patch.dirty;
            shader->setUniform("valid", uniform(lastDirty.translated(-frame.bounds.topLeft())));
            shader->setUniform("ambient", uniform(patch.ambient));
            scratch.image->bind();
        }
        shader->setUniform("box", uniform(patch.box.translated(-frame.bounds.topLeft())));
        vbo->draw(GL_TRIANGLES, int(i * 6), 6);
    }
    // 3. 还原 KWin 窗口绘制所需状态，不请求下一帧。
    scratch.image->unbind();
    glDisable(GL_BLEND);
    vbo->unbindArrays();
    if (!lastDirty.isEmpty()) {
        ++draws;
        if (frame.window->internalWindow()) ++switcherDraws;
        announce(true);
    }
    return !lastDirty.isEmpty();
}

KWIN_EFFECT_FACTORY_SUPPORTED_ENABLED(Optics, "metadata.json", return effects->isOpenGLCompositing();, return false;)
}
#include "Optics.moc"
