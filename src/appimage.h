#pragma once

#include <QString>
#include <QIODevice>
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
};
struct Host {
    bool library = false, device = false, helper = false;
};
struct Compatibility {
    bool normal = false, missingLibrary = false;
    QString warning;
};
QString copyDigest(const QString &path, QIODevice *copy = nullptr);
Review inspect(const QString &path);
Compatibility check(const Revision &image, Host host);
Host probe();

struct Entry {
    QString id;
    Revision current, previous;
    Host host = {};
    QString path() const;
    QString desktop() const;
};
enum class Change { Install, Replace, Rollback, Preference, Remove };
struct Request {
    Change change;
    Entry target;
    Review review = {};
    bool withoutFuse = false;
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

void addInstalled(Catalog &catalog);
}
}
