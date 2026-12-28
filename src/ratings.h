#pragma once

#include <QDate>
#include <QHash>
#include <QList>
#include <QString>
#include <array>

namespace Store {
struct Catalog;
struct App;
inline constexpr auto ratingsUrl = "https://odrs.gnome.org/1.0/reviews/api/ratings";

struct Rating {
    double average = 0;
    int count = 0;
    std::array<int,5> distribution{};
};
using Ratings = QHash<QString, Rating>;

struct RatedApp {
    int index;
    Rating rating;
};

struct DiscoverPicks {
    static constexpr int perList = 4;
    static constexpr int topVotes = 100, dailyVotes = 10;
    static constexpr double minStars = 4.0;
    QList<RatedApp> top, daily, creative, work, local;
};

Rating ratingFor(const App &app, const Ratings &ratings);
enum class Order { Default, Name, Ratings, Recent };
void orderApps(QList<int> &rows, const Catalog &catalog, const Ratings &ratings, Order order);
QStringList collections();
QList<int> browse(const Catalog &catalog, const Ratings &ratings, const QString &collection, const QString &query, QDate day);
QString reviewText(const QByteArray &response,const QString &id);
QString fetchReviews(const QString &id);
Ratings parseRatings(const QByteArray &json);
Ratings loadRatings(bool refresh, bool offline);
DiscoverPicks discoverApps(const Catalog &catalog, const Ratings &ratings, QDate day);
DiscoverPicks discoverQt6(const Catalog &catalog, const Ratings &ratings, QDate day);
}
