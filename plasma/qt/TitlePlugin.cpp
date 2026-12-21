#include "TaskSource.h"
#include <QQmlExtensionPlugin>

class TitlePlugin : public QQmlExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char *uri) override {
        registerWindowTitle(uri);
    }
};
#include "TitlePlugin.moc"
