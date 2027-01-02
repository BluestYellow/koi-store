#pragma once

#include <QString>
#include <QIODevice>
#include <optional>
namespace Store {
struct App;
struct InstallPlan;
struct Catalog;
namespace Image {
struct Revision {
    QString name, version, digest;
    bool legacy = false, extract = false, withoutFuse = false;
    qint64 bytes = 0;
    QString iconDigest = {};
    bool operator==(const Revision &) const = default;
};
struct Review {
    Revision image;
    QString path, error;
    QByteArray icon = {};
    QString suggestion = {};
};
struct Host {
    bool library = false, device = false, helper = false;
};
struct Compatibility {
    bool normal = false, missingLibrary = false;
    QString warning;
};
QString copyDigest(const QString &path, QIODevice *copy = nullptr);
QString zsyncDigest(const QString &path);
QString updateHint(const QString &path);
bool validSource(const QString &source);
Review inspect(const QString &path);
Compatibility check(const Revision &image, Host host);
Host probe();

struct Update {
    QString url, version, sha256, sha1, etag;
    qint64 bytes = 0;
    bool operator==(const Update &) const = default;
};
struct Entry {
    QString id;
    Revision current, previous;
    Host host = {};
    // Null means no choice yet. An empty string explicitly disables checks.
    std::optional<QString> source = {};
    QString suggestion = {};
    Update offer = {};
    QString checkError = {};
    bool checked = false;
    bool currentMissing = false, previousMissing = false;
    QString path() const;
    QString desktop() const;
};
enum class Change { Install, Replace, Rollback, Preference, Remove, Configure, Update };
struct Request {
    Change change;
    Entry target;
    Review review = {};
    bool withoutFuse = false;
    std::optional<QString> source = {};
};
QString newId();
QString root();
Entry lookup(const QString &id);
QList<Entry> installed();
QString apply(const Request &request);

QString launch(const QString &id);
QString runOnce(const QString &file, const QString &digest, bool extract);
bool repairCandidate(const Revision &image, Host host, const App &app);
bool safeRepair(const App &app, const InstallPlan &plan);

void addInstalled(Catalog &catalog, bool includeDisabled = false);
}
}
