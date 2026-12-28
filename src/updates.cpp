#include "activity.h"
#include "i18n.h"
#include <QRegularExpression>
#include <QLocale>
#include <limits>

namespace Store {
bool checkDue(QDateTime last,QDateTime now) {
    return !last.isValid() || last > now || last.addSecs(6*3600) <= now;
}

bool canCheckAlongsideDesktop(const QString &state) {
    return state.isEmpty() || state == "up-to-date" || state == "idle" || state == "available" || state == "error";
}

int App::updatePriority() const {
    if (securityArchive) return 0;
    if (protectedPackage || system) return 1;
    if (isRuntime) return 2;
    return 3;
}

QString App::updateCategory() const {
    switch (updatePriority()) {
    case 0: return Koi::tr("Debian security archive");
    case 1: return Koi::tr("System component");
    case 2: return Koi::tr("Runtime");
    default: return graphical ? Koi::tr("Application") : Koi::tr("Package");
    }
}

bool automaticCandidate(const App &app) {
    return app.installed && !app.next.isEmpty() && app.source == Source::Flatpak && !app.isRuntime &&
        app.scope == "user" && app.flathub && validId(app.origin) && app.ref.endsWith("/stable") &&
        !flatpakArgs(app,Action::Update).isEmpty();
}

QString App::reviewedCommit(bool offline) const {
    if (source != Source::Flatpak || !validId(origin) ||
        flatpakArgs(*this,installed ? Action::Update : Action::Install).isEmpty()) return {};
    QStringList args{"remote-info","--"+scope,"--show-commit",origin,flatpakRef()};
    if (offline) args.insert(2,"--cached");
    const auto remote = run("flatpak",args,8000);
    static const QRegularExpression commit(R"(\A[0-9a-f]{64}\z)");
    const auto resolved = remote.text.trimmed();
    if (!remote.ok || !commit.match(resolved).hasMatch() || !resolved.startsWith(catalogCommit)) return {};
    return resolved;
}

void reviewFlatpakAccess(App &app) {
    if (app.source != Source::Flatpak) return;
    if (app.isRuntime) {
        app.revision = app.reviewedCommit();
        return;
    }
    app.unchangedAccess = false;
    app.revision.clear();
    app.accessChanges = "Permission comparison unavailable.";
    if (!validId(app.origin) || flatpakArgs(app,Action::Update).isEmpty()) return;
    const auto scope = "--" + app.scope;
    const auto installed = run("flatpak",{"info",scope,"--show-metadata",app.flatpakRef()},3000);
    const auto revision = app.reviewedCommit();
    if (revision.isEmpty()) return;
    app.revision = revision;
    const auto next = run("flatpak",{"remote-info",scope,"--commit="+revision,"--show-metadata",
        app.origin,app.flatpakRef()},8000);
    if (!installed.ok || !next.ok || installed.text.isEmpty()) return;
    app.accessChanges = permissionDiff(app.id,installed.text,next.text);
    app.unchangedAccess = installed.text == next.text;
}

void checkAutomaticAccess(Catalog &catalog) {
    for (auto &app : catalog.apps)
        if (automaticCandidate(app)) {
            reviewFlatpakAccess(app);
            if (!app.unchangedAccess) app.revision.clear();
        }
}

QString App::flatpakRef() const {
    return (isRuntime ? "runtime/" : "app/") + ref;
}

QString App::updateId() const {
    // Several launchers can belong to a single Debian package.
    return source == Source::Apt ? "apt/" + id + "/" + arch : key();
}

QList<App> Catalog::pendingUpdates() const {
    QList<App> result;
    for (int index : search(Filter::Updates,{})) result.append(apps.at(index));
    return result;
}

void Catalog::retainUpdates(const Catalog &before, bool checking, std::optional<Source> only,
                            const QSet<QString> &completed) {
    // Preserve pending revisions only for installations that have not
    // changed and whose provider was not checked by this refresh.
    QHash<QString,App> pending;
    for (const auto &app : before.apps) {
        if (!app.installed || app.next.isEmpty() || app.source == Source::Apt ||
            (checking && (!only || app.source == *only)) || completed.contains(app.updateId())) continue;
        pending.insert(app.updateId(),app);
    }
    if (pending.isEmpty()) return;
    for (auto &app : apps) {
        if (!app.installed || app.source == Source::Apt || !app.next.isEmpty()) continue;
        auto old = pending.constFind(app.updateId());
        if (old != pending.cend() && app.version == old->version) {
            app.next = old->next;
            app.catalogCommit = old->catalogCommit;
            app.updateBytes = old->updateBytes;
        }
    }
}

QString updateSize(const QList<App> &apps) {
    qint64 bytes = 0;
    int unknown = 0;
    for (const auto &app : apps) {
        if (app.updateBytes < 0 || app.updateBytes > std::numeric_limits<qint64>::max() - bytes) ++unknown;
        else bytes += app.updateBytes;
    }
    if (apps.isEmpty()) return "Nothing selected";
    if (unknown == apps.size()) return "Download size unavailable";
    auto size = QLocale(QLocale::English,QLocale::UnitedStates).formattedDataSize(bytes,1,QLocale::DataSizeSIFormat);
    return unknown ? size + " + " + QString::number(unknown) + " unknown" : "About " + size;
}
}
