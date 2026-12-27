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

#include <QColor>
#include <QDBusConnection>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QPointer>
#include <QRegion>
#include <QScopedValueRollback>
#include <QWindow>
#include <algorithm>
#include <array>
#include <cmath>

namespace KWin {
namespace {
const QString plasmaService = QStringLiteral("org.kde.plasmashell");
const QString palettePath = QStringLiteral("/DesktopEnhancer/Wallpaper");
const QString paletteInterface = QStringLiteral("com.zlx.Desktop.Wallpaper");
const QString propertiesInterface = QStringLiteral("org.freedesktop.DBus.Properties");

// 只存放本帧的降采样底图，玻璃折射和窗口上沿分别持有独立的小纹理。
struct Scratch {
    std::unique_ptr<GLTexture> image;
    std::unique_ptr<GLFramebuffer> target;

    /**
     * 只扩充不足的缓冲区，避免面板动画和双屏交替绘制时反复申请纹理。
     * @param size 缩小后的纹理尺寸，单位为像素
     * @return 资源不可用时返回 false，继续系统原有绘制
     */
    bool reserve(QSize size) {
        if (image && size.expandedTo(image->size()) == image->size()) return true;
        // 1. 分别复用窄条和弹窗的显存，不为窄条分配整个屏幕。
        if (image) size = size.expandedTo(image->size());
        auto texture = GLTexture::allocate(GL_RGBA8, size);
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
    bool launcher = false;
    // 弹窗和设置页的实色选中块自带浅字，不跟随窗口背后的亮度反色。
    bool solidSelections = false;
    // 启动器只判断各处明暗，文字与图标仍由 KWin 原分辨率绘制。
    int step = 2;
    Scratch *scratch = nullptr;
    Rect bounds;
    float radius = 12;
    QVarLengthArray<Patch, 12> patches;
    // 按横坐标排序的顶栏分段，依次记录右边界、取样左右端点和取样行。
    QVarLengthArray<std::array<GLfloat, 4>, 8> sections;
};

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
    Q_PROPERTY(qulonglong scratchBytes READ scratchBytes)
    Q_PROPERTY(qulonglong drawCount READ drawCount)
    Q_PROPERTY(qulonglong switcherDrawCount READ switcherDrawCount)
    Q_PROPERTY(int trayRegionCount READ trayRegionCount)
    Q_PROPERTY(QString wallpaperAccents READ wallpaperAccents)
    Q_PROPERTY(int pageCount READ pageCount)
    Q_PROPERTY(qulonglong headerDrawCount READ headerDrawCount)
    Q_PROPERTY(qulonglong pageDrawCount READ pageDrawCount)

    // 标题和任务组只需横向边界，托盘内的应用和系统符号可以交错排列。
    QHash<QString, QVector4D> panelIcons;
    // 相邻的应用槽位由区域合并，空托盘不保留旧坐标。
    QHash<QString, QRegion> trayIcons;
    // 保留上次绘制的分段位置，时钟跳秒时只补齐该段的重绘范围。
    QHash<QString, QList<Rect>> panelSections;
    // 同一行共用底图采样点。只在候选窗仍可见时补齐它的局部重绘，不保留窗口所有权。
    QPointer<EffectWindow> candidateWindow;
    // 只跟踪当前候选窗的内容更新，驱动猫耳、微光猫眼、顶边流光与嘿咻滚珠的弹性物理。
    QMetaObject::Connection candidateDamage;
    struct ImeState {
        QElapsedTimer clock;
        qint64 lastTickMs = 0;
        qint64 lastPulseMs = -10000;
        qint64 holdUntilMs = 0;
        int pulseCount = 0;
        float earGrow = 0;
        float earVel = 0;
        float twitchL = 0;
        float twitchLV = 0;
        float twitchR = 0;
        float twitchRV = 0;
        float streakProg = 2;
        float earGlow = 0;
        float blinkTimer = 0;
        float blinkProg = 0;
        float beadSquash = 0;
        float beadSquashV = 0;
        float miniLife = 0;
        bool active = false;
    } ime;
    // 仅保存每个输出的主色，壁纸采样及文件访问均由 Plasma 完成。
    QHash<QString, QVector3D> accents;
    quint64 paletteGeneration = 0;
    Scratch strip;
    Scratch popup;
    Scratch rim;
    WindowEdges edges;
    WindowEdges::Pass edgePass;
    const RenderTarget *outputTarget = nullptr;
    std::unique_ptr<GLShader> contour;
    bool contourFailed = false;
    quint64 headers = 0;
    quint64 pages = 0;
    Frame *current = nullptr;
    std::unique_ptr<GLShader> shader;
    std::unique_ptr<GLShader> ink;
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
        // 2. 先接收换图信号，再异步读取已有面板的颜色，兼容两种启动顺序。
        session.connect(plasmaService, palettePath, propertiesInterface, QStringLiteral("PropertiesChanged"),
                        this, SLOT(paletteChanged(QString,QVariantMap,QStringList)));
        auto *panels = new QDBusServiceWatcher(plasmaService, session, QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(panels, &QDBusServiceWatcher::serviceOwnerChanged, this,
                [this](const QString &, const QString &, const QString &owner) {
            trayIcons.clear();
            panelSections.clear();
            setPalette({});
            if (!owner.isEmpty()) readPalette();
        });
        readPalette();
        // 3. 热加载时重绘一次，让静止的顶栏也能接入折射。
        effects->addRepaintFull();
    }
    ~Optics() override {
        announce(false);
        if (shader || ink || contour || strip.image || popup.image || rim.image) {
            effects->makeOpenGLContextCurrent();
            release();
            contour.reset();
            ink.reset();
            shader.reset();
            effects->addRepaintFull();
        }
    }
    bool shaderReady() const { return shader && ink; }
    // 热切换后可通过 KWin 核对实际使用的着色器资源目录。
    QString shaderRoot() const { return QStringLiteral(ZLX_OPTICS_ROOT); }
    // 热换时辨别仍映射在当前会话中的旧版染色插件。
    bool adaptiveText() const { return true; }
    /**
     * @return RGBA8 采样纹理的有效字节数，不含 KWin 的离屏前景、驱动对齐和缓存开销
     */
    quint64 scratchBytes() const {
        quint64 bytes = 0;
        for (const auto *texture : {strip.image.get(), popup.image.get(), rim.image.get()}) {
            if (texture) bytes += 4ULL * texture->size().width() * texture->size().height();
        }
        return bytes;
    }
    quint64 drawCount() const { return draws; }
    quint64 switcherDrawCount() const { return switcherDraws; }
    int pageCount() const { return edges.pageCount(); }
    quint64 headerDrawCount() const { return headers; }
    quint64 pageDrawCount() const { return pages; }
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
        QScopedValueRollback<WindowEdges::Pass> pass(edgePass,
            contourFailed ? WindowEdges::Pass() : edges.prepare(screen, view, damage));
        QScopedValueRollback<const RenderTarget *> guard(outputTarget, &target);
        return effects->paintScreen(target, view, mask, damage, screen);
    }

    bool paintWindow(const RenderTarget &target, const RenderViewport &view, EffectWindow *window,
                     int mask, const Region &damage, WindowPaintData &data) override {
        // 1. 只处理支持的合成目标，等系统模糊完成再读取底图。
        Frame frame;
        if (blur && !current && eligible(target, window, mask, data)) prepare(frame, view, window, damage);

        // 2. 限制采样有效期到同一次 paintWindow 调用，嵌套预览不复用主屏纹理。
        const bool decorate = !current && &target == outputTarget && window == edgePass.front
            && (!edgePass.header.isEmpty() || !edgePass.bottom.isEmpty());
        QScopedValueRollback<Frame *> guard(current, &frame);
        const bool painted = effects->paintWindow(target, view, window, mask, damage, data);
        // 3. 紧接应用绘制后取色，后续浮窗和菜单仍按原堆叠顺序遮挡这两条边。
        if (decorate && painted && eligible(target, window, mask, data)
            && window->opacity() * data.opacity() >= 0.995) paintEdges(target, view, damage);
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
        setShader(window, ink.get());
        ShaderBinder bind(ink.get());
        const auto geometry = window->expandedGeometry().translated(-frame.bounds.topLeft());
        const QSize size = frame.scratch->image->size();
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
        if (frame.radius == 24 && frame.bounds.width() == 432 && window->isAppletPopup())
            preview = QRectF(25, 56, 32, frame.bounds.height() - 56);
        QRectF selection;
        if (auto *dialog = window->internalWindow()) {
            selection = dialog->property("zlxSelection").toRectF().translated(offset);
            preview = dialog->property("zlxPreview").toRectF();
            preview.translate(offset);
            const auto column = dialog->property("zlxIcons").toRectF().translated(offset);
            icons = QVector4D(column.left(), column.right(), 0, 0);
        }
        ink->setUniform("windowBox", QVector4D(geometry.x(), geometry.y(), geometry.width(), geometry.height()));
        ink->setUniform("icons", icons);
        ink->setUniform("preview", QVector4D(preview.x(), preview.y(), preview.width(), preview.height()));
        ink->setUniform("selection", QVector4D(selection.x(), selection.y(), selection.width(), selection.height()));
        ink->setUniform("extent", QVector2D(frame.bounds.width(), frame.bounds.height()));
        const float scale = 1.0f / frame.step;
        ink->setUniform("sampleScale", QVector2D(scale / size.width(), scale / size.height()));
        ink->setUniform("launcher", frame.launcher ? 1 : 0);
        ink->setUniform("solidSelections", frame.solidSelections ? 1 : 0);
        ink->setUniform("inputBase", frame.candidate ? 0.61f : 0.0f);
        // HDR 下参考白可能远低于纹理满值。按本次绘制目标换算平方亮度，保留候选窗和启动器各自的遮光补偿。
        const auto &colors = target.colorDescription();
        const double encoded = colors->transferFunction().whiteNitsToEncoded(colors->referenceLuminance());
        const float white = encoded > 0.0 && encoded < 1.0 ? float(encoded) : 1.0f;
        const float threshold = frame.candidate ? 0.278f : (frame.launcher ? 0.35f : 0.223f);
        ink->setUniform("referenceWhite", white);
        ink->setUniform("lumaThreshold", threshold * white * white);
        // 只有输入法候选窗由合成器上色，切换器在 QML 里使用同一份色表。
        const auto accent = frame.candidate && window->screen()
            ? accents.value(window->screen()->name()) : QVector3D();
        ink->setUniform("accent", accent);
        QVector4D imeEars(0, 0, 0, 0);
        QVector4D imeFx(2, 1, 0, 0);
        if (frame.candidate && !accent.isNull())
            stepIme(frame.bounds, window->frameGeometry().rounded(), imeEars, imeFx);
        ink->setUniform("imeEars", imeEars);
        ink->setUniform("imeFx", imeFx);

        // 3. 单元零由 KWin 绑定前景。只在绘制这扇窗口时复用背景纹理，不读回 CPU。
        ink->setUniform("sampler", 0);
        ink->setUniform("backdrop", 5);
        glActiveTexture(GL_TEXTURE5);
        frame.scratch->image->bind();
        glActiveTexture(GL_TEXTURE0);
        const bool result = OffscreenEffect::drawWindow(target, view, window, mask, damage, data);
        glActiveTexture(GL_TEXTURE5);
        frame.scratch->image->unbind();
        glActiveTexture(GL_TEXTURE0);
        return result;
    }

private Q_SLOTS:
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
        if (window->isDeleted() || window->isLockScreen() || !target.framebuffer() ||
            target.framebuffer() != GLFramebuffer::currentFramebuffer() || (mask & PAINT_WINDOW_TRANSFORMED) ||
            data.xTranslation() || data.yTranslation() || data.xScale() != 1 || data.yScale() != 1) return false;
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
     * 只在候选窗实际绘制时推进猫耳、流光、眨眼和嘿咻滚珠的弹性状态，收敛后停止请求重绘。
     * @param bounds 本次候选窗的玻璃范围，单位为逻辑像素
     * @param frameGeom 含四周阴影留白的完整候选窗范围，用于同步重绘顶边猫耳
     * @param earsOut 输出 (earGrow, twitchL, twitchR, earGlow)
     * @param fxOut 输出 (streakProg, blinkScale, beadSquash, miniLife)
     */
    void stepIme(const Rect &bounds, const Rect &frameGeom, QVector4D &earsOut, QVector4D &fxOut) {
        earsOut = QVector4D(0, 0, 0, 0);
        fxOut = QVector4D(2, 1, 0, 0);
        // 1. 排除中英文单行提示与窄窗；系统关闭动画时不追加重绘。
        const int scaleMs = animationTime(std::chrono::milliseconds(100)).count();
        if (!ime.active || bounds.height() < 60 || bounds.width() < 110 || scaleMs <= 1) return;

        // 2. 按真实帧间隔和系统动画倍率推进弹簧，避免跨帧抖动。
        const float speed = std::max(0.25f, scaleMs / 100.0f);
        const qint64 now = ime.clock.elapsed();
        const float dt = std::clamp((now - ime.lastTickMs) / 1000.0f, 0.001f, 0.05f) / speed;
        ime.lastTickMs = now;

        const float targetGrow = (now < ime.holdUntilMs) ? 1.0f : 0.0f;
        const float kGrow = targetGrow > ime.earGrow ? 320.0f : 120.0f;
        const float dGrow = targetGrow > ime.earGrow ? 20.0f : 17.0f;
        ime.earVel += ((targetGrow - ime.earGrow) * kGrow - ime.earVel * dGrow) * dt;
        ime.earGrow = std::clamp(ime.earGrow + ime.earVel * dt, 0.0f, 1.15f);

        ime.twitchLV += (-ime.twitchL * 360.0f - ime.twitchLV * 16.0f) * dt;
        ime.twitchL = std::clamp(ime.twitchL + ime.twitchLV * dt, -0.35f, 0.35f);
        ime.twitchRV += (-ime.twitchR * 360.0f - ime.twitchRV * 16.0f) * dt;
        ime.twitchR = std::clamp(ime.twitchR + ime.twitchRV * dt, -0.35f, 0.35f);

        if (ime.streakProg < 1.0f) {
            const float prev = ime.streakProg;
            ime.streakProg += dt / 0.21f;
            if (prev < 0.82f && ime.streakProg >= 0.82f) ime.earGlow = 1.0f;
        }
        ime.earGlow *= std::exp(-dt / 0.22f);

        if (ime.earGrow > 0.35f) {
            ime.blinkTimer += dt;
            if (ime.blinkTimer > 2.6f) {
                ime.blinkTimer = 0.0f;
                ime.blinkProg = 1.0f;
            }
        }
        if (ime.blinkProg > 0.0f) ime.blinkProg = std::max(0.0f, ime.blinkProg - dt / 0.16f);
        const float blinkScale = ime.blinkProg > 0.0f
            ? std::abs(std::cos(3.14159265f * ime.blinkProg)) : 1.0f;

        ime.beadSquashV += (-ime.beadSquash * 420.0f - ime.beadSquashV * 16.0f) * dt;
        ime.beadSquash = std::clamp(ime.beadSquash + ime.beadSquashV * dt, -1.5f, 1.5f);
        ime.miniLife = std::max(0.0f, ime.miniLife - dt / 0.34f);

        // 3. 全部弹性收敛后清零并休眠，静止候选窗不产生额外重绘。
        const bool settled = now >= ime.holdUntilMs
            && ime.earGrow < 0.004f && std::abs(ime.earVel) < 0.02f
            && std::abs(ime.twitchL) < 0.004f && std::abs(ime.twitchR) < 0.004f
            && ime.streakProg >= 1.0f && ime.earGlow < 0.01f
            && std::abs(ime.beadSquash) < 0.01f && std::abs(ime.beadSquashV) < 0.05f
            && ime.miniLife <= 0.0f;
        if (settled) {
            ime.earGrow = ime.earVel = 0;
            ime.twitchL = ime.twitchLV = ime.twitchR = ime.twitchRV = 0;
            ime.streakProg = 2.0f;
            ime.earGlow = 0;
            ime.blinkTimer = ime.blinkProg = 0;
            ime.beadSquash = ime.beadSquashV = ime.miniLife = 0;
            ime.active = false;
            return;
        }

        effects->addRepaint(frameGeom);
        earsOut = QVector4D(ime.earGrow, ime.twitchL, ime.twitchR, ime.earGlow);
        fxOut = QVector4D(ime.streakProg, blinkScale, ime.beadSquash, ime.miniLife);
    }

    void prepare(Frame &frame, const RenderViewport &view, EffectWindow *window, const Region &damage);
    bool paintLens(Frame &frame, const RenderTarget &target, const RenderViewport &view, float opacity);
    void paintEdges(const RenderTarget &target, const RenderViewport &view, const Region &damage);
};

/**
 * 只向窗口以外的预留区域延展。顶部纹理最多一行，后台应用只提供两种颜色。
 * @param target 已绘制前台窗口的原始输出
 * @param view 当前屏幕视口
 * @param damage 本次窗口的有效像素区域，取色行不完整时跳过顶部
 */
void Optics::paintEdges(const RenderTarget &target, const RenderViewport &view, const Region &damage) {
    // 1. 与玻璃共用同一帧的 Plasma 遮罩，消息展开或收起时两侧弧线同步跟随。
    const auto &top = edgePass.header;
    const auto &bottom = edgePass.bottom;
    QList<Rect> boxes;
    QVector4D sampling;
    if (blur && edgePass.panel && !edgePass.panel->isDeleted() && view.renderRect().contains(top)) {
        Frame panel;
        boxes = WindowEdges::shoulders(top, shapes(edgePass.panel, panel));
        const Rect source(top.x() + 16, top.bottom() + 1, top.width() - 32, 2);
        const int width = source.width() / 6;
        if (!boxes.empty() && width > 0 && width <= 1280 && damage.contains(view.mapToDeviceCoordinatesAligned(source))
            && rim.reserve(QSize(width, 1)) && rim.target->blitFromRenderTarget(target, view, source, Rect(0, 0, width, 1))) {
            sampling = QVector4D(source.x(), 0, float(width) / (source.width() * rim.image->size().width()), 0);
        } else {
            boxes.clear();
        }
    }
    const auto count = boxes.size();
    if (!bottom.isEmpty() && view.renderRect().contains(bottom)) boxes.append(bottom);
    if (boxes.empty()) return;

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
    auto vertices = vbo->map<GLVertex2D>(boxes.size() * 6);
    if (!vertices) return;
    int index = 0;
    for (const auto &part : std::as_const(boxes)) {
        const Rect scaled = part.scaled(view.scale()).rounded();
        for (const auto &p : {QPoint(0,0), QPoint(1,0), QPoint(0,1), QPoint(0,1), QPoint(1,0), QPoint(1,1)}) {
            (*vertices)[index++] = GLVertex2D{
                QVector2D(scaled.x() + p.x() * scaled.width(), scaled.y() + p.y() * scaled.height()),
                QVector2D(p.x() * part.width(), p.y() * part.height())};
        }
    }
    vbo->unmap();

    // 3. 顶部沿用输出本身的色值，只有图标页边需要换算 HDR 参考白。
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
    if (count) rim.image->bind();
    for (qsizetype i = 0; i < boxes.size(); ++i) {
        const auto &part = boxes[i];
        contour->setUniform("top", i < count ? sampling : QVector4D());
        contour->setUniform("box", QVector4D(part.x(), part.y(), part.width(), part.height()));
        vbo->draw(GL_TRIANGLES, int(i * 6), 6);
    }
    if (count) rim.image->unbind();
    glDisable(GL_BLEND);
    vbo->unbindArrays();
    if (count) ++headers;
    if (boxes.size() > count) ++pages;
}

/**
 * 为本轮实际重绘的玻璃区域准备采样范围和缓冲区。
 * @param frame 本次合成的局部状态，失败时保持未绑定
 * @param view 当前显示器的视口和缩放
 * @param window 即将绘制的玻璃窗口
 * @param damage 本轮有效的设备像素区域
 */
void Optics::prepare(Frame &frame, const RenderViewport &view, EffectWindow *window, const Region &damage) {
    // 1. 只处理单屏已知的玻璃外形，启动器按较低分辨率采样，限制总显存。
    auto boxes = shapes(window, frame);
    if (boxes.isEmpty()) return;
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
        ime = ImeState{};
        candidateDamage = connect(window, &EffectWindow::windowDamaged, this, [this] {
            const int scaleMs = animationTime(std::chrono::milliseconds(200)).count();
            if (scaleMs <= 1) return;
            if (!ime.clock.isValid()) ime.clock.start();
            const float speed = std::max(0.25f, scaleMs / 200.0f);
            const qint64 now = ime.clock.elapsed();
            const bool rapid = (now - ime.lastPulseMs) < qint64(280.0f * speed);
            ime.lastPulseMs = now;
            ++ime.pulseCount;
            ime.holdUntilMs = now + qint64(680.0f * speed);
            if (ime.pulseCount & 1) ime.twitchLV = std::clamp(ime.twitchLV + 0.24f, -0.55f, 0.55f);
            else ime.twitchRV = std::clamp(ime.twitchRV + 0.24f, -0.55f, 0.55f);
            ime.streakProg = 0.0f;
            ime.beadSquashV = std::clamp(ime.beadSquashV - 14.0f, -24.0f, 24.0f);
            if (rapid && ime.miniLife <= 0.15f) ime.miniLife = 1.0f;
            if (!ime.active) {
                ime.active = true;
                ime.lastTickMs = now;
            }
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

    // 2. 着色器首次遇到目标窗口才编译。失败后不再逐帧重试。
    if (!shader) {
        const auto root = shaderRoot();
        shader = ShaderManager::instance()->generateShaderFromFile(ShaderTrait::MapTexture,
            root + QStringLiteral("lens.vert"), root + QStringLiteral("lens.frag"));
        ink = ShaderManager::instance()->generateShaderFromFile(ShaderTrait::MapTexture,
            QString(), root + QStringLiteral("ink.frag"));
        if (!shader || !ink) {
            failed = true;
            return;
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
    if (!scratch.reserve(reduced(bounds).size())) {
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
    shader->setUniform("opacity", opacity);
    // 候选窗紧贴文字，折射位移从最多 3.2 收到 2.6 个逻辑像素。
    const float popupWidth = frame.candidate ? 6.5f : 8.0f;
    shader->setUniform("refractionWidth", panel ? 5.0f : popupWidth);
    shader->setUniform("cornerRadius", frame.radius);
    const auto uniform = [](const Rect &r) { return QVector4D(r.x(), r.y(), r.width(), r.height()); };
    Rect lastDirty;
    vbo->bindArrays();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    for (qsizetype i = 0; i < frame.patches.size(); ++i) {
        const auto &patch = frame.patches[i];
        if (patch.dirty != lastDirty) {
            if (!scratch.target->blitFromRenderTarget(target, view, patch.dirty, patch.ambient)) break;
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
