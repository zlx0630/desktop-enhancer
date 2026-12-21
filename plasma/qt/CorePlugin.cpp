#include "TaskSource.h"
#include <QQmlExtensionPlugin>

class CorePlugin : public QQmlExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char *uri) override {
        registerIslandCore(uri);
    }
};
#include "CorePlugin.moc"
