#include "ratings.h"
#include "store.h"
#include <QDateTime>
#include <QTimeZone>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <random>

namespace Store {
Rating ratingFor(const App &app, const Ratings &ratings) {
    const auto id = app.componentId();
    if (id.isEmpty()) return {};
    auto it = ratings.constFind(id);
    return it == ratings.end() ? ratings.value(id + ".desktop") : *it;
}

namespace {
const QList<QPair<QString,QStringList>> topics{
    {QT_TRANSLATE_NOOP("Koi","Graphics & Photography"),{"Graphics","Photography"}},
    {QT_TRANSLATE_NOOP("Koi","Music & Audio"),{"Audio","Music","AudioVideoEditing"}},
    {QT_TRANSLATE_NOOP("Koi","Video"),{"Video","AudioVideo"}},
    {QT_TRANSLATE_NOOP("Koi","Productivity"),{"Office","Productivity"}},
    {QT_TRANSLATE_NOOP("Koi","Development"),{"Development"}},
    {QT_TRANSLATE_NOOP("Koi","Games"),{"Game"}},
    {QT_TRANSLATE_NOOP("Koi","Internet"),{"Network","WebBrowser","Email"}},
    {QT_TRANSLATE_NOOP("Koi","Education"),{"Education","Science"}},
    {QT_TRANSLATE_NOOP("Koi","Utilities"),{"Utility","Accessories"}},
    {QT_TRANSLATE_NOOP("Koi","System"),{"System","Settings"}}
};
}

QStringList collections() {
    QStringList titles{QT_TRANSLATE_NOOP("Koi","Made for Cutefish"),QT_TRANSLATE_NOOP("Koi","Popular Apps"),QT_TRANSLATE_NOOP("Koi","Recently Updated"),QT_TRANSLATE_NOOP("Koi","New Releases")};
    for (const auto &topic : topics) titles << topic.first;
    return titles;
}

QList<int> browse(const Catalog &catalog, const Ratings &ratings, const QString &collection, const QString &query, QDate day) {
    auto indices = catalog.search(Filter::AllApps,query);
    if (collection.isEmpty()) return indices;
    const auto topic = collections().indexOf(collection);
    QHash<int,qint64> score;
    const auto cutoff = day.addDays(-90).startOfDay(QTimeZone::utc()).toSecsSinceEpoch();
    const auto tomorrow = day.addDays(1).startOfDay(QTimeZone::utc()).toSecsSinceEpoch();
    indices.removeIf([&](int i) {
        const auto &app = catalog.apps.at(i);
        auto info = app.listing;
        switch (topic) {
        case 0: return !app.id.startsWith("cutefish-") && !app.componentId().startsWith("org.cutefish.");
        case 1: score[i] = ratingFor(app,ratings).count; return score[i] <= 0;
        case 2: case 3:
            if (!info || info->latest <= 0 || info->latest >= tomorrow) return true;
            score[i] = info->latest;
            return topic == 2 ? info->previous <= 0 : info->latest < cutoff;
        default:
            if (!info || topic < 4) return true;
            for (const auto &tag : topics.at(topic-4).second)
                if (info->categories.contains(tag)) return false;
            return true;
        }
    });
    if (!score.isEmpty()) std::stable_sort(indices.begin(),indices.end(),[&](int a,int b) {
        return score.value(a) > score.value(b);
    });
    return indices;
}

Ratings parseRatings(const QByteArray &json) {
    Ratings result;
    const auto entries = QJsonDocument::fromJson(json).object();
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        const auto votes = it.value().toObject();
        const int total = votes.value("total").toInt();
        if (total <= 0) continue;
        qint64 sum = 0, count = 0;
        std::array<int,5> histogram{};
        for (int stars = 1; stars <= 5; ++stars) {
            const int n = votes.value("star" + QString::number(stars)).toInt(-1);
            if (n < 0) { count = -1; break; }
            histogram[stars-1] = n;
            count += n;
            sum += qint64(stars) * n;
        }
        if (count == total) result.insert(it.key(),{double(sum) / total,total,histogram});
    }
    return result;
}

Ratings loadRatings(bool refresh, bool offline) {
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
    QFile file(dir.filePath("ratings.json"));
    Ratings cached;
    if (file.open(QIODevice::ReadOnly)) {
        constexpr int limit = 4 * 1024 * 1024;
        const auto bytes = file.read(limit + 1);
        if (bytes.size() <= limit) cached = parseRatings(bytes);
        const auto modified = file.fileTime(QFile::FileModificationTime);
        if (!refresh && !cached.isEmpty() && modified.addDays(1) > QDateTime::currentDateTimeUtc())
            return cached;
    }
    if (offline) return cached;

    const auto bytes = fetchCatalogData(QUrl(ratingsUrl));
    auto ratings = parseRatings(bytes);
    if (ratings.isEmpty()) return cached;
    QSaveFile output(file.fileName());
    if (dir.mkpath(".") && output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size())
        output.commit();
    return ratings;
}

DiscoverPicks discoverQt6(const Catalog &catalog, const Ratings &ratings, QDate day) {
    QList<RatedApp> ranked;
    QSet<QString> seen;
    // The catalog puts graphical Qt 6 apps first, with Flatpak before APT.
    for (int i = 0; i < catalog.apps.size(); ++i) {
        const auto &app = catalog.apps.at(i);
        if (!app.graphical || app.toolkit != Toolkit::Qt6) break;
        QString id;
        if (app.source == Source::Flatpak && app.ref.endsWith("/stable")) id = app.id;
        else if (app.source == Source::Apt) {
            // An installed package can provide several distinct launchers.
            if (!app.desktop.isEmpty()) id = app.desktop.section('/',-1);
            else if (app.listing) id = app.listing->component;
        }
        if (id.endsWith(".desktop")) id.chop(8);
        if (id.isEmpty() || seen.contains(id)) continue;
        seen.insert(id);
        // The legacy .desktop entry may overlap with the current votes.
        auto rating = ratings.constFind(id);
        if (rating == ratings.cend()) rating = ratings.constFind(id + ".desktop");
        if (rating != ratings.cend() && rating->count >= DiscoverPicks::dailyVotes &&
            rating->average >= DiscoverPicks::minStars) ranked.append({i,*rating});
    }
    const auto better = [](const RatedApp &a, const RatedApp &b) {
        if (a.rating.average != b.rating.average) return a.rating.average > b.rating.average;
        if (a.rating.count != b.rating.count) return a.rating.count > b.rating.count;
        return a.index < b.index;
    };
    std::sort(ranked.begin(),ranked.end(),better);
    DiscoverPicks picks;
    for (const auto &app : ranked) {
        if (app.rating.count >= DiscoverPicks::topVotes && picks.top.size() < DiscoverPicks::perList)
            picks.top.append(app);
        else picks.daily.append(app);
    }
    // Walk a repeatable shuffle four positions per day. With an unchanged pool
    // every app gets a turn before any repeats, even across a year boundary.
    auto &daily = picks.daily;
    if (daily.size() > DiscoverPicks::perList) {
        std::shuffle(daily.begin(),daily.end(),std::mt19937{});
        const auto start = day.toJulianDay() * DiscoverPicks::perList % daily.size();
        std::rotate(daily.begin(),daily.begin() + start,daily.end());
        daily.resize(DiscoverPicks::perList);
        std::sort(daily.begin(),daily.end(),better);
    }
    return picks;
}
}
