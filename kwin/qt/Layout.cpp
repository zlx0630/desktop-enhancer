#include <QColor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QHash>
#include <QJsonDocument>
#include <QQmlExtensionPlugin>
#include <QRectF>
#include <QVariant>
#include <QVariantMap>
#include <qqml.h>
#include <vector>
#include "desktop-kwin/src/lib.rs.h"

void registerDesktopPower(const char *uri);
namespace rules = enhancer_kwin;

// QML 持有 KWin 对象，接口仅传递值。分隔线在布局更新后缓存供鼠标命中测试。
class LayoutRules : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool tiling READ tiling CONSTANT)
    Q_PROPERTY(bool followPointer READ followPointer CONSTANT)
    Q_PROPERTY(bool raiseOnMove READ raiseOnMove CONSTANT)
    Q_PROPERTY(bool fitMargins READ fitMargins CONSTANT)
    Q_PROPERTY(bool splitPill READ splitPill CONSTANT)
    Q_PROPERTY(int paletteVersion READ paletteVersion NOTIFY paletteChanged)
public:
    LayoutRules() {
        auto session = QDBusConnection::sessionBus();
        if (!session.isConnected()) return;
        session.connect(
            QStringLiteral("org.kde.plasmashell"),
            QStringLiteral("/DesktopEnhancer/Wallpaper"),
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("PropertiesChanged"),
            this, SLOT(onWallpaperProperties(QString,QVariantMap,QStringList)));
        readPalette();
    }

    bool tiling() const { return options.tiling; }
    bool followPointer() const { return options.follow_pointer; }
    bool raiseOnMove() const { return options.raise_on_move; }
    bool fitMargins() const { return options.fit_margins; }
    bool splitPill() const { return options.split_pill; }
    int paletteVersion() const { return version; }

    Q_INVOKABLE QColor accent(const QString &screen) const {
        const auto color = accents.value(screen);
        return color.isValid() ? color : QColor(QStringLiteral("#78b4ff"));
    }

    Q_INVOKABLE double padding(double current) const {
        return rules::padding(options, current);
    }
    Q_INVOKABLE QRectF fit(QRectF frame, QRectF area, QSizeF minimum) const {
        const auto result = rules::fit(rect(frame), rect(area), minimum.width(), minimum.height());
        return {result.x, result.y, result.width, result.height};
    }
    Q_INVOKABLE bool overlaps(QRectF frame, QRectF above) const {
        return rules::overlaps(rect(frame), rect(above));
    }
    Q_INVOKABLE bool bridgeDesktops(int screens, bool maximized, int count, bool different, bool assigned) const {
        return rules::bridge_desktops(screens, maximized, count, different, assigned);
    }

    /**
     * 将已过滤的窗口按堆叠顺序交给 Rust，一次计算全部可用分隔线。
     * @param stack 当前可见窗口的外框、屏幕序号和平铺状态
     * @return 用于提示条显示的几何值
     */
    Q_INVOKABLE QVariantList refresh(const QVariantList &stack) {
        // 1. 忽略屏幕拔出时失效的坐标和输出。
        std::vector<rules::Frame> frames;
        frames.reserve(stack.size());
        for (const auto &item : stack) {
            const auto window = item.toMap();
            const auto area = window.value("area").toRectF();
            const int output = window.value("output", -1).toInt();
            if (!area.isValid() || output < 0) continue;
            frames.push_back({rect(area), output, window.value("tiled").toBool()});
        }
        // 2. 缓存与返回列表相同顺序的结果，鼠标移动只需传入坐标。
        seams = rules::lines({frames.data(), frames.size()}, options.gap);
        QVariantList lines;
        for (const auto &line : seams) {
            lines.append(QVariantMap{{"x",line.x}, {"y",line.y}, {"vertical",line.vertical},
                                     {"start",line.start}, {"end",line.end}});
        }
        return lines;
    }

    Q_INVOKABLE int hit(QPointF p) const {
        return rules::hit({seams.data(), seams.size()}, p.x(), p.y());
    }

Q_SIGNALS:
    void paletteChanged();

private Q_SLOTS:
    void onWallpaperProperties(const QString &iface, const QVariantMap &changed, const QStringList &invalid) {
        if (iface != QLatin1String("org.desktopenhancer.Desktop.Wallpaper")) return;
        if (changed.contains(QStringLiteral("Colors"))) setPalette(changed.value(QStringLiteral("Colors")).toString());
        else if (invalid.contains(QStringLiteral("Colors"))) readPalette();
    }

private:
    static rules::Rect rect(QRectF area) {
        return {area.x(), area.y(), area.width(), area.height()};
    }

    void readPalette() {
        auto session = QDBusConnection::sessionBus();
        if (!session.isConnected()) return;
        auto request = QDBusMessage::createMethodCall(
            QStringLiteral("org.kde.plasmashell"),
            QStringLiteral("/DesktopEnhancer/Wallpaper"),
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("Get"));
        request.setAutoStartService(false);
        request << QStringLiteral("org.desktopenhancer.Desktop.Wallpaper") << QStringLiteral("Colors");
        auto *job = new QDBusPendingCallWatcher(session.asyncCall(request), this);
        connect(job, &QDBusPendingCallWatcher::finished, this, [this, job] {
            QDBusPendingReply<QDBusVariant> reply = *job;
            job->deleteLater();
            if (reply.isValid()) setPalette(reply.value().variant().toString());
        });
    }

    void setPalette(const QString &json) {
        const auto map = QJsonDocument::fromJson(json.toUtf8()).toVariant().toMap();
        QHash<QString, QColor> next;
        for (auto it = map.cbegin(); it != map.cend(); ++it) {
            const QColor c = QColor::fromString(it.value().toString());
            if (c.isValid()) next.insert(it.key(), c);
        }
        if (next == accents) return;
        accents.swap(next);
        ++version;
        emit paletteChanged();
    }

    const rules::Options options = rules::options();
    rust::Vec<rules::Seam> seams;
    QHash<QString, QColor> accents;
    int version = 0;
};

class DesktopKWinPlugin : public QQmlExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char *uri) override {
        qmlRegisterType<LayoutRules>(uri, 1, 0, "LayoutRules");
        registerDesktopPower(uri);
    }
};
#include "Layout.moc"
