#pragma once
#include "store.h"

namespace Store {
struct BrewSetup {
    QString prefix, error;
    QList<App> missing;
    QStringList changes;
};

QString brewPrefix(const QString &home);
BrewSetup brewRequirements(const Catalog &catalog, const QString &architecture);
Result brewPrerequisites(const QList<App> &missing, QStringList &changes, bool apply);
BrewSetup prepareHomebrew(const Catalog &catalog);
Result installHomebrew(const BrewSetup &plan, const ProgressCallback &report);
bool verifiedBrewInstaller(const QByteArray &script);
inline const QUrl brewInstallerUrl(QStringLiteral("https://raw.githubusercontent.com/Homebrew/install/"
    "1df8e3f87f3a84ebc3ec2ebde1e17fcd44909b68/install.sh"));
}
