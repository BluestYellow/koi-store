#pragma once

#include <QString>

namespace Store::Policy {
// These hints only affect what can be displayed. Never use them to authorize cleanup.
struct StorageHint {
    QString profile;
    QString legacyHome;
};
StorageHint storage(const QString &package);
bool protectRemoval(const QString &package, bool essential, bool important);
bool desktopPackage(const QString &package);
}
