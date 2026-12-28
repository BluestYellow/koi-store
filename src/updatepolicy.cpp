#include "updatepolicy.h"

namespace Store {
ScheduledUpdates scheduleUpdates(const Catalog &catalog, bool autoInstall, bool desktopHandlesApt) {
    ScheduledUpdates result;
    for (const auto &app : catalog.pendingUpdates()) {
        if (app.lastKnownOnly || !catalog.checkedSource(app.source) || (desktopHandlesApt && app.source == Source::Apt)) continue;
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
