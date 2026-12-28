#include "discovercache.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QImageReader>
#include <QStandardPaths>

namespace Store {
namespace {
constexpr auto sections = std::array{&DiscoverPicks::local,&DiscoverPicks::top,&DiscoverPicks::creative,
                                     &DiscoverPicks::work,&DiscoverPicks::daily};
constexpr int limit = 256 * 1024;

QImage appstreamIcon(const App &app) {
    if (!validId(app.id) || !validId(app.origin) || !validId(app.arch) ||
        (app.scope != "user" && app.scope != "system")) return {};
    const auto root = app.scope == "user" ? qEnvironmentVariable("FLATPAK_USER_DIR",
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/flatpak")
        : qEnvironmentVariable("FLATPAK_SYSTEM_DIR","/var/lib/flatpak");
    const auto icons = root + "/appstream/" + app.origin + "/" + app.arch + "/active/icons/";
    for (const auto size : {"128x128","64x64"}) {
        const auto path = icons + size + "/" + app.id + ".png";
        const QFileInfo file(path);
        if (!file.isFile() || file.size() > 1024 * 1024) continue;
        QImageReader reader(path,"png");
        reader.setAutoDetectImageFormat(false);
        const auto dimensions = reader.size();
        if (dimensions.isEmpty() || dimensions.width() > 512 || dimensions.height() > 512) continue;
        if (auto image = reader.read(); !image.isNull()) return image;
    }
    return {};
}

void loadListing(DiscoverCache &cache, const App &app) {
    if (!app.flathub || app.source != Source::Flatpak || cache.listings.contains(app.id)) return;
    auto listing = loadFlathubListing(app.id,true);
    if (listing.icon.isNull()) listing.icon = appstreamIcon(app);
    cache.listings.insert(app.id,std::move(listing));
}
}

DiscoverCache DiscoverCache::capture(const Catalog &catalog, const DiscoverPicks &picks, QDate date) {
    DiscoverCache cache;
    cache.day = date;
    for (auto section : sections) {
        for (auto pick : picks.*section) {
            const auto &app = catalog.apps.at(pick.index);
            loadListing(cache,app);
            cache.keys << app.key();
            pick.index = cache.rows.size();
            cache.rows << app;
            (cache.groups.*section).append(pick);
        }
    }
    return cache;
}

std::optional<DiscoverPicks> DiscoverCache::resolve(const Catalog &catalog) const {
    if (rows.isEmpty()) return {};
    auto result = groups;
    for (auto section : sections) {
        for (auto &pick : result.*section) {
            pick.index = catalog.find(keys.at(pick.index));
            if (pick.index < 0) return {};
        }
    }
    return result;
}

bool DiscoverCache::save(const QString &path) const {
    if (rows.isEmpty()) return false;
    QJsonArray lists;
    for (auto section : sections) {
        QJsonArray entries;
        for (const auto &[index,rating] : groups.*section) {
            const auto &app = rows.at(index);
            entries.append(QJsonObject{{"key",keys.at(index)},{"id",app.id},{"name",app.name},
                {"scope",app.scope},{"origin",app.origin},{"arch",app.arch},
                {"icon",app.icon},{"summary",app.summary},{"source",int(app.source)},
                {"toolkit",int(app.toolkit)},{"installed",app.installed},{"flathub",app.flathub},
                {"average",rating.average},{"count",rating.count}});
        }
        lists.append(entries);
    }
    const auto data = QJsonDocument(QJsonObject{{"schema",1},{"day",day.toString(Qt::ISODate)},
                                                {"lists",lists}}).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    return data.size() <= limit && QDir().mkpath(QFileInfo(path).absolutePath()) &&
           file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

DiscoverCache DiscoverCache::read(const QString &path, QDate date) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto data = file.read(limit + 1);
    if (data.size() > limit) return {};
    const auto root = QJsonDocument::fromJson(data).object();
    const auto lists = root["lists"].toArray();
    if (root["schema"].toInt() != 1 || root["day"].toString() != date.toString(Qt::ISODate) ||
        lists.size() != int(sections.size())) return {};
    DiscoverCache cache;
    cache.day = date;
    int group = 0;
    for (auto section : sections) {
        const auto entries = lists.at(group++).toArray();
        if (entries.size() > DiscoverPicks::perList) return {};
        for (const auto &value : entries) {
            const auto obj = value.toObject();
            App app;
            const auto key = obj["key"].toString();
            app.id = obj["id"].toString();
            app.name = obj["name"].toString();
            app.scope = obj["scope"].toString();
            app.origin = obj["origin"].toString();
            app.arch = obj["arch"].toString();
            app.summary = obj["summary"].toString();
            app.icon = obj["icon"].toString();
            const int source = obj["source"].toInt(-1), toolkit = obj["toolkit"].toInt(-1);
            Rating rating{obj["average"].toDouble(-1),obj["count"].toInt(-1)};
            if (key.isEmpty() || app.id.isEmpty() || source < 0 || source > int(Source::Desktop) ||
                toolkit < 0 || toolkit > int(Toolkit::Other) || rating.average < 0 ||
                rating.average > 5 || rating.count < 0) return {};
            app.source = Source(source);
            app.toolkit = Toolkit(toolkit);
            app.installed = obj["installed"].toBool();
            app.flathub = obj["flathub"].toBool() && validId(app.id);
            loadListing(cache,app);
            cache.keys << key;
            (cache.groups.*section).append({int(cache.rows.size()),rating});
            cache.rows << app;
        }
    }
    return cache;
}
}
