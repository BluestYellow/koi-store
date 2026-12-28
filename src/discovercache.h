#pragma once
#include "ratings.h"
#include "store.h"
#include "flathub.h"

namespace Store {
struct DiscoverCache {
    QHash<QString,FlathubListing> listings;
    QList<App> rows;
    QStringList keys;
    DiscoverPicks groups;
    QDate day;
    static DiscoverCache capture(const Catalog &, const DiscoverPicks &, QDate);
    static DiscoverCache read(const QString &, QDate);
    bool save(const QString &) const;
    std::optional<DiscoverPicks> resolve(const Catalog &) const;
};
}
