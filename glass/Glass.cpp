#include <qqml.h>
#include <KWindowEffects>
#include <QPainterPath>
#include <QQmlExtensionPlugin>
#include <QWindow>

// 为切换器和消息列表各自的独立窗口设置圆角模糊，不影响面板和其他应用。
class IslandGlass : public QObject {
    Q_OBJECT
public:
    /**
     * 以窗口逻辑坐标裁剪圆角，避免模糊覆盖透明阴影和顶部间距。
     */
    Q_INVOKABLE bool apply(QWindow *window, const QRectF &bounds, qreal radius) {
        if (!window || !KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind))
            return false;
        if (bounds.isEmpty()) {
            KWindowEffects::enableBlurBehind(window, false);
            return false;
        }
        QPainterPath path;
        path.addRoundedRect(bounds, radius, radius);
        KWindowEffects::enableBlurBehind(window, true, QRegion(path.toFillPolygon().toPolygon()));
        return true;
    }
};

class GlassPlugin : public QQmlExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char *uri) override {
        qmlRegisterType<IslandGlass>(uri, 1, 0, "IslandGlass");
    }
};
#include "Glass.moc"
