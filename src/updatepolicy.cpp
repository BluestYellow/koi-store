#include "updatepolicy.h"
#include "i18n.h"
#include "imageupdates.h"

namespace Store {
AptCheck aptCheck(bool force, const QString &desktopState) {
    if (!canCheckAlongsideDesktop(desktopState)) return AptCheck::Busy;
    return force ? AptCheck::Refresh : AptCheck::Local;
}

bool pageCheckDue(QDateTime last, QDateTime now) {
    return !last.isValid() || last > now || last.addSecs(15 * 60) <= now;
}

Catalog checkInstalled(Source source, AptCheck apt, const QString &brew) {
    Catalog data;
    data.monitorOnly = true;
    switch (source) {
    case Source::Apt:
        if (apt == AptCheck::Busy) {
            data.warnings << Koi::tr("Cutefish is updating system software. Check again when it finishes.");
            break;
        }
        if (apt == AptCheck::Refresh) {
            const auto result = refreshApt();
            if (!result.ok) data.warnings << "APT refresh — " + result.text;
        }
        addDebian(data);
        break;
    case Source::Flatpak:
        addFlatpaks(data,false,true);
        break;
    case Source::Brew:
        addBrew(data,true,brew);
        break;
    case Source::AppImage:
        Image::addInstalled(data,true);
        Image::checkUpdates(data);
        break;
    default:
        break;
    }
    if (!data.warnings.isEmpty()) data.incomplete.insert(source);
    return data;
}

// Keep the browsing index, launchers, artwork and removal protection intact.
// A monitor snapshot is authoritative only for the same installed revisions.
void mergeUpdates(Catalog &page, Source source, const Catalog &result) {
    QHash<QString,const App *> byId;
    for (const auto &app : result.apps) byId.insert(app.updateId(),&app);
    const auto installed = page.search(Filter::Packages,{});
    QSet<QString> matched;
    bool changed = false;
    for (int i : installed) {
        const auto &app = page.apps.at(i);
        if (app.source != source) continue;
        const auto key = app.updateId();
        const auto fresh = byId.value(key);
        if (!fresh || app.version != fresh->version || (source == Source::AppImage &&
            (!app.image || !fresh->image || app.image->current != fresh->image->current ||
             (app.image->source && app.image->source != fresh->image->source)))) {
            // AppImage eligibility is per installation, even during a partial check.
            if (source == Source::AppImage && app.image) {
                auto entry = std::make_shared<Image::Entry>(*app.image);
                entry->checked = false;
                entry->offer = {};
                page.apps[i].image = entry;
                page.apps[i].next.clear();
                page.apps[i].updateBytes = -1;
            }
            changed = true;
            continue;
        }
        matched.insert(key);
        if (source != Source::AppImage) {
            if (!result.checkedSource(source) || !result.warnings.isEmpty()) continue;
            if (app.next == fresh->next && app.updateBytes == fresh->updateBytes &&
                app.catalogCommit == fresh->catalogCommit && app.securityArchive == fresh->securityArchive) continue;
        } else {
            auto entry = std::make_shared<Image::Entry>(*fresh->image);
            entry->host = app.image->host;
            entry->suggestion = app.image->suggestion;
            page.apps[i].image = entry;
        }
        auto &target = page.apps[i];
        target.next = fresh->next;
        target.updateBytes = fresh->updateBytes;
        target.catalogCommit = fresh->catalogCommit;
        target.securityArchive = fresh->securityArchive;
    }
    changed |= matched.size() != byId.size();
    page.warnings += result.warnings;
    if (changed && result.warnings.isEmpty())
        page.warnings << Koi::tr("Installed software changed. Refresh Discover and check again.");
    if (changed || !result.checkedSource(source) || !result.warnings.isEmpty()) {
        page.incomplete.insert(source);
        page.confirmedUpdates.remove(source);
    } else {
        page.incomplete.remove(source);
        page.confirmedUpdates.insert(source);
    }
    page.inventories.remove(Filter::Updates);
    if (page.indexedSize == page.apps.size())
        page.inventories.insert(Filter::Updates,page.search(Filter::Updates,{}));
}

ScheduledUpdates scheduleUpdates(const Catalog &catalog, bool autoInstall, bool desktopHandlesApt) {
    ScheduledUpdates result;
    for (const auto &app : catalog.pendingUpdates()) {
        if (!catalog.canUpdate(app) || (desktopHandlesApt && app.source == Source::Apt)) continue;
        if (autoInstall && automaticCandidate(app) && app.unchangedAccess && app.accessChanges.verified &&
            !app.accessChanges.changed && app.revision.size() == 64)
            result.automatic.emplaceBack(app,Action::Update);
        else ++result.manual;
    }
    return result;
}

QList<App> prepareUpdates(QList<App> pending, const QString &brew) {
    for (auto &app : pending) {
        if (app.lastKnownOnly) continue;
        if (app.source == Source::Apt) app.approvedPlan = debianPlan(app);
        else if (app.source == Source::Brew) app.approvedPlan = preview(app,brew).plan;
        else reviewFlatpakAccess(app);
    }
    return pending;
}
}
