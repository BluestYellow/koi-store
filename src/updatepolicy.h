#pragma once

#include "activity.h"

namespace Store {
struct ScheduledUpdates {
    QList<Job> automatic;
    int manual = 0;
};

ScheduledUpdates scheduleUpdates(const Catalog &catalog, bool autoInstall, bool desktopHandlesApt);
QList<App> prepareUpdates(QList<App> pending, const QString &brew);
}
