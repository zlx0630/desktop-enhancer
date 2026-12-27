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
#include "WindowEdges.h"
#include "desktop-kwin/src/ime.rs.h"

#include <QColor>
#include <QDBusConnection>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QRegion>
#include <QScopedValueRollback>
#include <QTimer>
#include <QWindow>
#include <algorithm>
#include <array>
#include <chrono>

namespace KWin {
namespace {
const QString plasmaService = QStringLiteral("org.kde.plasmashell");
const QString palettePath = QStringLiteral("/DesktopEnhancer/Wallpaper");
const QString paletteInterface = QStringLiteral("com.zlx.Desktop.Wallpaper");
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
    const bool popup = plasma && (window->isAppletPopup() || window->isTooltip() || window->isPopupWindow());
    auto *internal = window->internalWindow();
    // Plasma 会将声明为 ToolTip 的切换器改为 SplashScreen。通过内部弹窗和圆角模糊属性识别。
    const bool tabbox = internal && window->isPopupWindow() && internal->inherits("PlasmaQuick::Dialog");
    // 全屏启动器与桌面由同一进程绘制，只处理跳过任务切换的普通全屏窗口。
    frame.launcher = name == QLatin1String("plasmashell org.kde.plasmashell") &&
        window->isFullScreen() && window->isNormalWindow() && window->isSkipSwitcher();
    if (!panel && !settings && !popup && !tabbox && !ime && !frame.launcher) return {};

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
        // 消息列表的圆角比系统弹窗更大。用遮罩首行的缩进区分二者，避免给透明圆角补色。
        const qreal inset = region.rects().front().left() - bounds.left();
        if (tabbox) radius = 30;
        else if (ime) radius = 14;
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
    Q_PROPERTY(int trayRegionCount READ trayRegionCount)
    Q_PROPERTY(qulonglong trayLinkDraws READ trayLinkDraws)
    Q_PROPERTY(QString wallpaperAccents READ wallpaperAccents)
    Q_PROPERTY(int pageCount READ pageCount)
    Q_PROPERTY(qulonglong pageDrawCount READ pageDrawCount)
    Q_PROPERTY(qulonglong pagePixels READ pagePixels)
    Q_PROPERTY(qulonglong pageFullPixels READ pageFullPixels)
    Q_PROPERTY(qulonglong popupMotionDraws READ popupMotionDraws)
    Q_PROPERTY(qulonglong popupExitDraws READ popupExitDraws)

    // 标题和任务组只需横向边界，托盘内的应用和系统符号可以交错排列。
    QHash<QString, QVector4D> panelIcons;
    // 相邻的应用槽位由区域合并，空托盘不保留旧坐标。
    QHash<QString, QRegion> trayIcons;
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
    quint64 pages = 0;
    // 仅累计提交的逻辑面积与相同帧整条绘制的面积，不读取屏幕或阻塞 GPU。
    quint64 clippedPixels = 0;
    quint64 fullPixels = 0;
    // 关闭时 Wayland 表面可能已经释放，只保留已绘制的弹窗轮廓，随窗口销毁释放。
    struct PopupMask {
        Rect box;
        float radius;
    };
    QHash<EffectWindow *, PopupMask> popupMasks;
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
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("com.zlx.Desktop.Optics"),
            QStringLiteral("PanelIcons"), this, SLOT(updateIcons(QString,int,int,int,int)));
        session.connect(plasmaService,
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("com.zlx.Desktop.Optics"),
            QStringLiteral("TrayIcons"), this, SLOT(updateTrayIcons(QString,QList<int>)));
        session.connect(plasmaService,
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("com.zlx.Desktop.Optics"),
            QStringLiteral("TrayLink"), this, SLOT(updateTrayLink(QString,uint,int,int)));
        connect(effects, &EffectsHandler::screenRemoved, this, [this](LogicalOutput *output) {
            trayLinks.remove(output->name());
            panelSections.remove(output->name());
        });
        // 2. 先接收换图信号，再异步读取已有面板的颜色，兼容两种启动顺序。
        session.connect(plasmaService, palettePath, propertiesInterface, QStringLiteral("PropertiesChanged"),
                        this, SLOT(paletteChanged(QString,QVariantMap,QStringList)));
        auto *panels = new QDBusServiceWatcher(plasmaService, session, QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(panels, &QDBusServiceWatcher::serviceOwnerChanged, this,
                [this](const QString &, const QString &, const QString &owner) {
            trayIcons.clear();
            for (const auto &link : std::as_const(trayLinks)) effects->addRepaint(link.damage);
            trayLinks.clear();
            panelSections.clear();
            setPalette({});
            if (!owner.isEmpty()) readPalette();
        });
        readPalette();
        // 3. 定向接收 Fcitx 模式。流光落定后只需一次定时唤醒，启动退出动画。
        session.connect(QStringLiteral("org.fcitx.Fcitx5"), QStringLiteral("/DesktopEnhancer"),
            QStringLiteral("com.zlx.Desktop.Optics"), QStringLiteral("ModeHint"), this, SLOT(modeHint(uint)));
        sealExit.setSingleShot(true);
        sealExit.setTimerType(Qt::PreciseTimer);
        connect(&sealExit, &QTimer::timeout, this, &Optics::repaintHint);
        connect(effects, &EffectsHandler::windowDeleted, this, [this](EffectWindow *w) { popupMasks.remove(w); });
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
    QString shaderRoot() const { return QStringLiteral(ZLX_OPTICS_ROOT); }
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
    int pageCount() const { return edges.pageCount(); }
    quint64 pageDrawCount() const { return pages; }
    quint64 pagePixels() const { return clippedPixels; }
    quint64 pageFullPixels() const { return fullPixels; }
    quint64 popupMotionDraws() const { return expanding; }
    quint64 popupExitDraws() const { return collapsing; }
    quint64 trayLinkDraws() const { return linkedDraws; }
    /**
     * @return 所有屏幕合并相邻槽位后的托盘保护区域总数，用于确认重载后面板和特效已同步
     */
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
        return !failed && !effects->isScreenLocked() && !effects->activeFullScreenEffect();
    }
    void prePaintScreen(ScreenPrePaintData &data) override {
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
            if (candidateWindow && !candidateWindow->isDeleted() &&
                candidateWindow->screen() == data.screen && candidateWindow->isVisible()) {
                const Rect area = data.view->mapToDeviceCoordinatesAligned(candidateWindow->frameGeometry());
                if (data.paint.intersects(area)) data.paint += area;
            }
        }
        effects->prePaintScreen(data);
    }

    bool paintScreen(const RenderTarget &target, const RenderViewport &view, int mask,
                     const Region &region, LogicalOutput *screen) override {
        // 到合成阶段才有完整的损伤区。独立窗口截图和嵌套预览不延展边缘。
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
        QScopedValueRollback<WindowEdges::Pass> pass(edgePass,
            contourFailed ? WindowEdges::Pass() : edges.prepare(screen, view, damage));
        QScopedValueRollback<const RenderTarget *> guard(outputTarget, &target);
        return effects->paintScreen(target, view, mask, damage, screen);
    }

    bool paintWindow(const RenderTarget &target, const RenderViewport &view, EffectWindow *window,
                     int mask, const Region &damage, WindowPaintData &data) override {
        // 1. 只处理支持的合成目标，等系统模糊完成再读取底图。
        Frame frame;
        if (blur && !current && eligible(target, window, mask, data)) prepare(frame, view, window, damage, data);

        // 2. 限制采样有效期到同一次 paintWindow 调用，嵌套预览不复用主屏纹理。
        const bool decorate = !current && &target == outputTarget && window == edgePass.front
            && !edgePass.bottom.isEmpty();
        QScopedValueRollback<Frame *> guard(current, &frame);
        const bool painted = effects->paintWindow(target, view, window, mask, damage, data);
        // 3. 紧接应用绘制后补画底部页边，后续浮窗仍按原堆叠顺序遮挡。
        if (decorate && painted && eligible(target, window, mask, data)
            && window->opacity() * data.opacity() >= 0.995) paintEdges(target, view, damage);
        // 4. 只在所选托盘自己的 Wayland 表面完成绘制后取色，日历和普通菜单不会接入。
        if (painted && !trayLinks.empty() && &target == outputTarget && window->isAppletPopup()
            && !window->isDeleted() && !frame.bounds.isEmpty() && window->surface() && window->screen()
            && !contourFailed && window->windowClass().startsWith(QLatin1String("plasmashell "))) {
            const auto name = window->screen()->name();
            const auto it = trayLinks.constFind(name);
            if (it != trayLinks.cend() && it->surface == window->surface()->id()) {
                const auto now = WindowEdges::Clock::now();
                const auto band = WindowEdges::TrayLink::band(qRound(it->position(now)), frame.bounds, panelSections.value(name));
                if (!band.isEmpty() && view.renderRect().contains(band))
                    paintEdges(target, view, damage, band, data.opacity() * window->opacity());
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
        const bool sampled = paintLens(frame, target, view, window->opacity() * data.opacity());
        frame.window = nullptr;
        if (!sampled)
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
            stamp->setUniform("letters", 6);
            glActiveTexture(GL_TEXTURE6);
            letters->bind();
        } else {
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
        if (frame.radius == 24 && source.width() == 432 && window->isAppletPopup())
            preview = QRectF(25, 56, 32, source.height() - 56);
        QRectF selection;
        if (auto *dialog = window->internalWindow()) {
            selection = dialog->property("zlxSelection").toRectF().translated(offset);
            preview = dialog->property("zlxPreview").toRectF();
            preview.translate(offset);
            const auto column = dialog->property("zlxIcons").toRectF().translated(offset);
            icons = QVector4D(column.left(), column.right(), 0, 0);
        }
        ink->setUniform("icons", icons);
        ink->setUniform("preview", QVector4D(preview.x(), preview.y(), preview.width(), preview.height()));
        ink->setUniform("selection", QVector4D(selection.x(), selection.y(), selection.width(), selection.height()));
        ink->setUniform("extent", QVector2D(frame.bounds.width(), frame.bounds.height()));
        ink->setUniform("launcher", frame.launcher ? 1 : 0);
        ink->setUniform("plasmaTooltip", window->isTooltip() && !window->internalWindow()
            && window->windowClass().startsWith(QLatin1String("plasmashell ")) ? 1 : 0);
        ink->setUniform("solidSelections", frame.solidSelections ? 1 : 0);
        ink->setUniform("inputBase", frame.candidate ? 0.61f : 0.0f);
        // 2. 只让多行候选窗推进打字动效。
        QVector4D imeEars(0, 0, 0, 0);
        QVector4D imeFx(2, 1, 0, 0);
        if (frame.candidate && !accent.isNull()) {
            const auto motion = ime->frame(imeClock.elapsed(), animationTime(std::chrono::milliseconds(100)).count(),
                                           frame.bounds.width(), frame.bounds.height());
            if (motion.repaint) {
                // 猫耳在玻璃上沿之外，重绘范围需包含候选窗的阴影留白。
                effects->addRepaint(window->frameGeometry().rounded());
                imeEars = QVector4D(motion.ear_grow, motion.twitch_left, motion.twitch_right, motion.ear_glow);
                imeFx = QVector4D(motion.streak, motion.blink_scale, motion.bead_squash, motion.mini_life);
            }
        }
        ink->setUniform("imeEars", imeEars);
        ink->setUniform("imeFx", imeFx);
        ink->setUniform("sampler", 0);
    }

private Q_SLOTS:
    /**
     * @param mode Fcitx 的状态提示编号，切回普通输入或失焦时为零
     */
    void modeHint(uint mode) {
        sealExit.stop();
        sealMode = mode <= 3 ? mode : 0;
        if (!sealMode) return;
        sealClock.start();
        if (animationTime(std::chrono::milliseconds(100)).count() > 1) sealExit.start(493);
        repaintHint();
    }

    // 总线与 Wayland 表面可能先后到达，只给仍可见的输入面板补帧。
    void repaintHint() {
        if (candidateWindow && !candidateWindow->isDeleted() && candidateWindow->isVisible())
            effects->addRepaint(candidateWindow->frameGeometry().rounded());
    }

    void paletteChanged(const QString &iface, const QVariantMap &changed, const QStringList &invalid) {
        if (iface != paletteInterface) return;
        if (changed.contains("Colors")) setPalette(changed.value("Colors").toString());
        else if (invalid.contains("Colors")) readPalette();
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
        call << QStringLiteral("com.zlx.Desktop.Optics");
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
        // 旋转输出或缺少直接复制支持时，KWin 会改用共享顶点缓冲绘制。避免改写已绑定的玻璃几何。
        const auto *context = EglContext::currentContext();
        if (!context || !context->supportsBlits()) return false;
        const auto transform = target.texture() ? target.texture()->contentTransform() : OutputTransform();
        if (transform != OutputTransform::Normal && transform != OutputTransform::FlipX &&
            transform != OutputTransform::FlipY) return false;
        const auto type = target.colorDescription()->transferFunction().type;
        return type == TransferFunction::sRGB || type == TransferFunction::gamma22;
    }

    void prepare(Frame &frame, const RenderViewport &view, EffectWindow *window, const Region &damage,
                 const WindowPaintData &data);
    bool paintLens(Frame &frame, const RenderTarget &target, const RenderViewport &view, float opacity);
    void paintEdges(const RenderTarget &target, const RenderViewport &view, const Region &damage,
                    const Rect &link = {}, float opacity = 1.f);
};

/**
 * 分别绘制托盘弹窗的连接处和后台窗口的底部页边。
 * @param target 已绘制前台窗口的原始输出
 * @param view 当前屏幕视口
 * @param damage 本次窗口的有效像素区域，取色行不完整时跳过托盘接缝
 * @param link 托盘接缝区域，空值表示绘制页边
 * @param opacity 托盘弹窗的合成透明度
 */
void Optics::paintEdges(const RenderTarget &target, const RenderViewport &view, const Region &damage,
                        const Rect &link, float opacity) {
    // 1. 每次只处理一块区域，页边按损伤范围裁切，接缝按实际宽度取色。
    const bool tray = !link.isEmpty();
    const Rect part = tray ? link : edgePass.bottomClip;
    const Rect whole = tray ? link : edgePass.bottom;
    if (part.isEmpty() || !view.renderRect().contains(whole)) return;
    QVector4D sampling;
    if (tray) {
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
    }

    // 2. 独立编译边缘着色器。不可用时仅跳过这两条窄带，玻璃和自适应字色继续工作。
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
    auto vertices = vbo->map<GLVertex2D>(6);
    if (!vertices) return;
    const Rect scaled = part.scaled(view.scale()).rounded();
    // 裁切只缩短顶点区间。按完整页边的设备坐标插值，分数缩放下仍与整条绘制对齐。
    const Rect full = whole.scaled(view.scale()).rounded();
    const float ratio = float(whole.width()) / full.width();
    int index = 0;
    for (const auto &p : {QPoint(0,0), QPoint(1,0), QPoint(0,1), QPoint(0,1), QPoint(1,0), QPoint(1,1)}) {
        const int x = scaled.x() + p.x() * scaled.width();
        (*vertices)[index++] = GLVertex2D{
            QVector2D(x, scaled.y() + p.y() * scaled.height()),
            QVector2D((x - full.x()) * ratio, p.y() * part.height())};
    }
    vbo->unmap();

    // 3. 接缝沿用输出本身的色值，只有图标页边需要换算 HDR 参考白。
    ShaderBinder bind(contour.get());
    const auto &colors = target.colorDescription();
    const double white = colors->transferFunction().whiteNitsToEncoded(colors->referenceLuminance());
    contour->setUniform("projection", view.projectionMatrix());
    contour->setUniform("rim", 0);
    contour->setUniform("white", white > 0 && white < 1 ? float(white) : 1.f);
    contour->setUniform("nearPage", edgePass.pages[0]);
    contour->setUniform("farPage", edgePass.pages[1]);
    contour->setUniform("turn", edgePass.turn);
    vbo->bindArrays();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    if (tray) rim.image->bind();
    contour->setUniform("top", sampling);
    contour->setUniform("box", QVector4D(whole.x(), whole.y(), whole.width(), whole.height()));
    vbo->draw(GL_TRIANGLES, 0, 6);
    if (tray) rim.image->unbind();
    glDisable(GL_BLEND);
    vbo->unbindArrays();
    if (tray) {
        ++linkedDraws;
    } else {
        ++pages;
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
    // 候选窗紧贴文字，折射位移从最多 3.2 收到 2.6 个逻辑像素。
    const float popupWidth = frame.candidate ? 6.5f : 8.0f;
    shader->setUniform("refractionWidth", panel ? 5.0f : popupWidth);
    shader->setUniform("cornerRadius", frame.radius);
    shader->setUniform("sealRadius", frame.seal.radius);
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
