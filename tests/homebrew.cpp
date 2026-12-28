// Only tests/cutefish.sh runs this helper, in a fresh user and mount namespace.
#include "store.h"
#include "preview.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>

using namespace Store;

int main(int argc, char **argv) {
    QCoreApplication application(argc,argv);
    const auto brew = brewPath();
    if (argc != 2 || application.applicationFilePath() != "/koi-offline" ||
        QDir::homePath() != "/home/tester" || brew != "/home/tester/.linuxbrew/bin/brew" ||
        !QFile::exists("/brew-source/bin/brew") || !QFile::exists("/tmp/koi-check-1.0.tar.gz")) {
        qCritical() << "Run this fixture through tests/cutefish.sh";
        return 2;
    }
    const QString target = application.arguments().last();
    if (target != "1.0" && target != "2.0" && target != "remove") return 2;
    const auto action = target == "1.0" ? Action::Install : target == "2.0" ? Action::Update : Action::Remove;
    Catalog catalog;
    addBrew(catalog,true,brew);
    if (!catalog.warnings.isEmpty() || catalog.apps.size() != 1) {
        qCritical() << "Expected only the local formula" << catalog.warnings;
        return 1;
    }
    auto app = catalog.apps.first();
    if (app.source != Source::Brew || app.id != "koi-check") return 1;
    if (action == Action::Update && (app.version != "1.0" || app.next != target)) return 1;
    if (action != Action::Remove) {
        const auto details = preview(app,brew);
        if (!details.canInstall() || details.version != target) {
            qCritical() << "Could not review the local formula" << details.warning;
            return 1;
        }
        app.approvedPlan = details.plan;
    }
    const auto result = transact(app,action,brew);
    if (!result.ok) qCritical() << result.text;
    return result.ok ? 0 : 1;
}
