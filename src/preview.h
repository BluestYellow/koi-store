#pragma once

#include <QHash>
#include <QUrl>
#include <QStringList>

namespace Store {
struct App;

// Only catalog entries with additional metadata need a listing.
struct Listing {
    QString component, downloadSize, installedSize;
    QStringList categories;
    QString keywords;
    qint64 latest = 0, previous = 0;
};

struct RuntimeInfo {
    QString name, downloadSize, installedSize;
    bool installed = false;
};

struct BrewDetails {
    QString cellar, architecture, bottle, buildDependencies;
    bool disabled = false, kegOnly = false;
};

struct InstallPlan {
    QStringList additional, upgrades;
    QStringList operations = {};
    bool matches(QStringList current) const {
        current.sort();
        return checked && blocked.isEmpty() && !operations.isEmpty() && operations == current;
    }
    bool checked = false;
    QString blocked, downloadTotal, currentVersion, formulaReview;
};

struct PackageReview {
    struct Row {
        QString label, value;
        QString revealPath = {};
        bool operator==(const Row &) const = default;
    };
    using Rows = QList<Row>;
    Rows facts, technical;
    QString source, summary;
};

struct InstallImpact {
    QString scope, download, note, replacement, caution;
};

struct Preview {
    QString summary, about, developer, license, section, maintainer;
    QString version, downloadSize, installedSize, dependencies;
    QString release, date, notes, permissions, warning;
    QString revision;
    QString age, permissionChanges, effectiveAccess;
    QString accessLevel() const;
    RuntimeInfo runtime;
    BrewDetails brew;
    InstallPlan plan;
    PackageReview review(const App &app, const QString &digest = {}) const;
    InstallImpact installation(const App &app) const;
    bool canInstall() const { return !brew.disabled && plan.blocked.isEmpty(); }
    QString estimatedDownload() const;
    QStringList files, access, systemAccess;
    bool broadAccess = false;
    QStringList accessSummary() const;
    QUrl homepage;
    QList<QUrl> images;
    bool verified = false;
};

using Fields = QHash<QString, QString>;
Fields controlFields(const QString &control);
Preview debianPreview(const Fields &fields);
bool applyFlathub(Preview &p, const QString &id, const QByteArray &json);
void readPermissions(Preview &p, const QString &id, const QString &metadata);
struct PermissionComparison {
    QString text;
    bool verified = false, changed = false;
};
PermissionComparison comparePermissions(const QString &id, const QString &installed, const QString &candidate);
inline QString permissionDiff(const QString &id, const QString &installed, const QString &candidate) {
    return comparePermissions(id,installed,candidate).text;
}
Preview preview(const App &app, const QString &brew, bool offline = false);
bool onlineExtras();
void setOnlineExtras(bool enabled);
QByteArray fetchCatalogData(const QUrl &url);
}
