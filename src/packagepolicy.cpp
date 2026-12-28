#include "packagepolicy.h"
#include <QHash>
#include <QSet>

namespace Store::Policy {
StorageHint storage(const QString &package) {
    // Only aliases that differ from the ordinary XDG package directory.
    static const QHash<QString, StorageHint> hints{
        {"google-chrome-stable",{"google-chrome",{}}},
        {"bitwarden",{"Bitwarden",{}}},
        {"firefox",{"firefox",".mozilla/firefox"}},
        {"firefox-esr",{"mozilla/firefox",".mozilla/firefox"}}
    };
    return hints.value(package,{package,{}});
}

bool protectRemoval(const QString &package, bool essential, bool important) {
    // Preserve the package management stack and the active desktop even
    // when a distribution assigns a lower package priority.
    static const QSet<QString> management{"apt","dpkg","packagekit","koi-store"};
    static const QSet<QString> desktop{
        "cutefish-desktop","cutefish-compositor","cutefish-core","cutefish-dm",
        "cutefish-framework","cutefish-toolkit","cutefish-filemanager","cutefish-settings"
    };
    return essential || important || management.contains(package) || desktop.contains(package);
}

bool desktopPackage(const QString &package) {
    return package.startsWith("cutefish-") && package.size() > 9;
}
}
