#pragma once

#include "activity.h"

namespace Store {
enum class AptCheck { Local, Refresh, Busy };
AptCheck aptCheck(bool force, const QString &desktopState);
bool pageCheckDue(QDateTime last, QDateTime now);
Catalog checkInstalled(Source source, AptCheck apt, const QString &brew);

void mergeUpdates(Catalog &page, Source source, const Catalog &result);

struct ScheduledUpdates {
    QList<Job> automatic;
    int manual = 0;
};

ScheduledUpdates scheduleUpdates(const Catalog &catalog, bool autoInstall, bool desktopHandlesApt);
QList<App> prepareUpdates(QList<App> pending, const QString &brew);
}
