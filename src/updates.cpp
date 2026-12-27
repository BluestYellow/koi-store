#include "activity.h"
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

bool automaticCandidate(const App &app) {
    return app.installed && !app.next.isEmpty() && app.source == Source::Flatpak && !app.isRuntime &&
        app.scope == "user" && app.flathub && validId(app.origin) && app.ref.endsWith("/stable") &&
        !flatpakArgs(app,Action::Update).isEmpty();
}

void checkAutomaticAccess(Catalog &catalog) {
    static const QRegularExpression commit(R"(\A[0-9a-f]{64}\z)");
    for (auto &app : catalog.apps) {
        app.unchangedAccess = false;
        app.revision.clear();
        if (!automaticCandidate(app)) continue;
        const auto installed = run("flatpak",{"info","--user","--show-metadata",app.flatpakRef()},3000);
        const auto remote = run("flatpak",{"remote-info","--user","--show-commit",app.origin,app.flatpakRef()},8000);
        const auto revision = remote.text.trimmed();
        if (!installed.ok || !remote.ok || !commit.match(revision).hasMatch()) continue;
        const auto next = run("flatpak",{"remote-info","--user","--commit="+revision,"--show-metadata",
            app.origin,app.flatpakRef()},8000);
        if (!next.ok || installed.text.isEmpty() || installed.text != next.text) continue;
        app.unchangedAccess = true;
        app.revision = revision;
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
