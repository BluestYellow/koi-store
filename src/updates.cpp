#include "imageupdates.h"
#include "activity.h"
#include "i18n.h"
#include "monitorentry.h"
#include <QDir>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QRegularExpression>
#include <QLocale>
#include <limits>

namespace Store {
bool setMonitorStartup(const QString &root,bool enable) {
    if (!QDir::isAbsolutePath(root)) return false;
    const QString directory = QDir(root).filePath("autostart");
    const QString path = directory + "/org.koi.Store.Monitor.desktop";
    const QFileInfo entry(path);
    // Never overwrite or remove a desktop environment override.
    if (entry.isSymLink() || QFileInfo(directory).isSymLink()) return !enable;
    if (entry.exists()) {
        QFile existing(path);
        if (!entry.isFile() || entry.size() != sizeof(monitorEntry)-1 ||
            !existing.open(QIODevice::ReadOnly) || existing.readAll() != monitorEntry) return !enable;
        return enable || existing.remove();
    }
    if (!enable) return true;
    if (!QDir().mkpath(directory)) return false;
    QTemporaryFile file(directory + "/.koi-XXXXXX");
    if (!file.open() || file.write(monitorEntry) != sizeof(monitorEntry)-1 || !file.flush()) return false;
    file.close();
    if (!file.rename(path)) return false;
    file.setAutoRemove(false);
    return true;
}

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
    return !app.lastKnownOnly && app.installed && !app.next.isEmpty() && app.source == Source::Flatpak && !app.isRuntime &&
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
    app.accessChanges = {Koi::tr("Permission comparison unavailable.")};
    if (!validId(app.origin) || flatpakArgs(app,Action::Update).isEmpty()) return;
    const auto scope = "--" + app.scope;
    const auto installed = run("flatpak",{"info",scope,"--show-metadata",app.flatpakRef()},3000);
    const auto revision = app.reviewedCommit();
    if (revision.isEmpty()) return;
    app.revision = revision;
    const auto next = run("flatpak",{"remote-info",scope,"--commit="+revision,"--show-metadata",
        app.origin,app.flatpakRef()},8000);
    if (!installed.ok || !next.ok || installed.text.isEmpty()) return;
    const auto comparison = comparePermissions(app.id,installed.text,next.text);
    app.accessChanges = comparison;
    app.unchangedAccess = comparison.verified && installed.text == next.text;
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

bool Catalog::canUpdate(const App &app) const {
    if (app.lastKnownOnly) return false;
    if (app.source != Source::AppImage) return checkedSource(app.source);
    return app.image && app.image->checked && !app.image->offer.url.isEmpty() &&
        !app.next.isEmpty() && app.next == app.image->offer.version && app.image->checkError.isEmpty();
}

QList<App> Catalog::pendingUpdates() const {
    QList<App> result;
    for (int index : search(Filter::Updates,{})) result.append(apps.at(index));
    return result;
}

void Catalog::retainUpdates(const Catalog &before, bool checking, std::optional<Source> only,
                            const QSet<QString> &completed) {
    // Only a complete check may clear a pending revision on an unchanged installation.
    QHash<QString,App> pending;
    for (const auto &app : before.apps) {
        if (!app.installed || app.next.isEmpty() || completed.contains(app.updateId())) continue;
        const bool queried = app.source == Source::Apt || (checking && (!only || app.source == *only));
        if (app.source != Source::AppImage && queried && checkedSource(app.source)) continue;
        pending.insert(app.updateId(),app);
    }
    if (pending.isEmpty()) return;
    QSet<QString> observed;
    for (auto &app : apps) {
        if (!app.installed) continue;
        const auto key = app.updateId();
        observed.insert(key);
        if (!app.next.isEmpty()) continue;
        auto old = pending.constFind(key);
        if (old != pending.cend() && app.version == old->version) {
            if (app.source == Source::AppImage) {
                if (!app.image || !old->image || app.image->checked || app.image->source != old->image->source ||
                    app.image->current.digest != old->image->current.digest ||
                    Image::rejectedUpdate(*app.image,old->image->offer)) continue;
                auto entry = std::make_shared<Image::Entry>(*app.image);
                entry->offer = old->image->offer;
                entry->checked = old->image->checked;
                app.image = entry;
            }
            app.next = old->next;
            app.catalogCommit = old->catalogCommit;
            app.updateBytes = old->updateBytes;
            app.securityArchive = old->securityArchive;
        }
    }
    // Preserve a display-only record when a failed reader lost the entire
    // installation. A later complete inventory can retire it normally.
    const bool indexed = indexedSize == apps.size();
    for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
        if (it->source == Source::AppImage || observed.contains(it.key())) continue;
        // Homebrew is optional on first use. Its disappearance after a known
        // pending upgrade is an outage, even if there was no command to run.
        if (it->source == Source::Brew && brew.isEmpty() && !incomplete.contains(Source::Brew)) {
            incomplete.insert(Source::Brew);
            warnings << Koi::tr("Homebrew is unavailable. Check the last known updates again when it returns.");
        }
        if (!incomplete.contains(it->source)) continue;
        auto missing = it.value();
        missing.lastKnownOnly = true;
        missing.approvedPlan = {};
        missing.revision.clear();
        missing.unchangedAccess = false;
        missing.accessChanges = {};
        apps.append(std::move(missing));
    }
    if (indexed && indexedSize != apps.size()) return prepareIndex();
    inventories.remove(Filter::Updates);
    if (indexedSize == apps.size()) inventories.insert(Filter::Updates,search(Filter::Updates,{}));
}

QString updateSize(const QList<App> &apps) {
    qint64 bytes = 0;
    int unknown = 0;
    for (const auto &app : apps) {
        if (app.updateBytes < 0 || app.updateBytes > std::numeric_limits<qint64>::max() - bytes) ++unknown;
        else bytes += app.updateBytes;
    }
    if (apps.isEmpty()) return Koi::tr("Nothing selected");
    if (unknown == apps.size()) return Koi::tr("Download size unavailable");
    auto size = QLocale(QLocale::English,QLocale::UnitedStates).formattedDataSize(bytes,1,QLocale::DataSizeSIFormat);
    return unknown ? Koi::tr("%1 + %2 unknown").arg(size).arg(unknown) : Koi::tr("About %1").arg(size);
}
}
