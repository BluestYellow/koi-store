#pragma once

#include "preview.h"
#include <QList>
#include <QSet>
#include <QStringList>
#include <functional>
#include <optional>
#include <memory>
#include <stop_token>

class QTemporaryDir;

namespace Store {
namespace Image { struct Entry; }
enum class Source { Flatpak, Apt, Brew, Desktop, File, AppImage };
enum class FlatpakState { Missing, Unavailable, NoSources, Disabled, Configured };
enum class Toolkit { Qt6, Qt5, Gtk4, Gtk3, Other };
enum class Action { Install, Update, Remove };
enum class Filter { Discover, AllApps, Installed, Updates, Flatpak, Debian, Brew, System, Packages, Activity };

struct App {
    Source source = Source::Apt;
    Toolkit toolkit = Toolkit::Other;
    QString id, name, summary, icon, version, next, desktop, arch;
    QString scope, origin, ref, runtime;
    std::shared_ptr<Listing> listing;
    std::shared_ptr<const Image::Entry> image;
    bool flathub = false, isRuntime = false;
    QStringList extends;
    qint64 updateBytes = -1;
    bool lastKnownOnly = false;
    bool unchangedAccess = false, securityArchive = false, library = false;
    int updatePriority() const;
    QString updateCategory() const;
    InstallPlan approvedPlan;
    QString archiveDigest;
    bool matchesArchive() const;
    QString revision, catalogCommit;
    PermissionComparison accessChanges;
    QString reviewedCommit(bool offline = false) const;
    QString updateId() const;
    QString flatpakRef() const;
    bool installed = false, system = false, protectedPackage = false, graphical = false;
    QString key() const;
    QString componentId() const;
    QString channel() const;
    QString provider() const;
    QString technology() const;
    QString toolkitEstimate() const;
    bool managed() const { return source != Source::Desktop; }
};

struct SearchIndex;

struct Catalog {
    QList<App> apps;
    bool monitorOnly = false;
    void prepareIndex();
    QHash<QString,int> byKey;
    QHash<QString,QList<int>> components, extensions;
    QHash<Filter,QList<int>> inventories;
    qsizetype indexedSize = -1;
    QStringList warnings;
    // No warning can also mean that this snapshot only read the inventory.
    QSet<Source> incomplete, confirmedUpdates;
    bool canUpdate(const App &app) const;
    bool checkedSource(Source source) const {
        return confirmedUpdates.contains(source) && !incomplete.contains(source);
    }
    QString brew;
    FlatpakState flatpakState = FlatpakState::Unavailable;
    int flatpaks = 0;
    void retainUpdates(const Catalog &before, bool checking, std::optional<Source> only, const QSet<QString> &completed);
    int addComponent(int package, const QString &component);
    QList<App> pendingUpdates() const;
    QList<int> addons(const App &app) const;
    QString preferredChannel;
    QList<int> alternatives(const App &app) const;
    int preferred(int index, const QString &requested = {}) const;
    int rank(const App &app, const QString &requested = {}) const;
    struct Matches { QList<int> applications, tools, libraries; };
    Matches groupResults(const QList<int> &results) const;
    QList<int> search(Filter filter, QString query) const;
    int find(const QString &key) const;
private:
    std::shared_ptr<const SearchIndex> searchIndex;
    void indexSearch();
    QList<int> discoverMatches(const QString &query) const;
    QList<int> groupComponents(const QList<int> &matches, const QString &requested) const;
};

enum class Cleanup { None, Skipped, Trashed };
struct Result {
    bool ok;
    QString text;
    bool restart = false, canceled = false;
    Cleanup cleanup = Cleanup::None;
    QString observedVersion = {};
    int exitCode = -1;
    bool timedOut = false;
};

struct Folder {
    QString label, path;
    bool disposable = false;
    QByteArray fingerprint = {};
    bool directory = true;
    qint64 reclaimable = -1;
};

struct Deb {
    App app;
    std::shared_ptr<QTemporaryDir> staging;
    QString digest, error;
    Preview preview;
};

struct Progress {
    QString stage;
    int percent = -1; // Unknown, or 0–100 for the current operation.
    QString rate = {};
    bool cancellable = false;
};
using ProgressCallback = std::function<void(const Progress &)>;
using TextCallback = std::function<void(const QString &)>;
Result run(const QString &program, const QStringList &args, int timeoutMs = 30000, const TextCallback &onLine = {});
QString brewPath();
QString updateSize(const QList<App> &apps);
qint64 downloadBytes(const QString &size);
Toolkit runtimeToolkit(const QString &runtime);
Toolkit dependencyToolkit(const QString &library);
bool validId(const QString &id);
void addDebian(Catalog &catalog);
void readFlatpakMetadata(Catalog &catalog, const QString &path, const QString &scope, const QString &origin);
QSet<QString> flathubRemotes(const QString &output);
void addFlatpaks(Catalog &catalog, bool refresh, bool checkUpdates, const QStringList &scopes = {"user", "system"});
void addBrew(Catalog &catalog, bool checkUpdates, const QString &executable);
using CatalogReady = std::function<void(Catalog)>;
using Reader = std::function<void(Catalog &)>;
Catalog readSources(const Reader &flatpak, const Reader &debian, const Reader &homebrew, CatalogReady progress = {}, bool monitorOnly = false);
Catalog load(bool refresh = false, bool checkUpdates = false, std::optional<Source> only = {}, bool background = false, CatalogReady progress = {}, const QString &imageId = {});
void sortCatalog(Catalog &catalog);
Deb inspectDeb(const QString &path);
Result refreshApt();
Result changeDebian(const App &app, Action action, bool simulateOnly = false);
InstallPlan debianPlan(const App &app);
Result transact(const App &app, Action action, const QString &brew, const ProgressCallback &progress = {}, std::stop_token stop = {});
QString runtimeName(const QString &id, const QString &branch);
TextCallback flatpakProgress(const App &app, ProgressCallback report);
QStringList flatpakArgs(const App &app, Action action);
QList<Folder> folders(const App &app, const QString &brew = {});
QByteArray cacheFingerprint(const App &app, const QString &path, qint64 *bytes = nullptr);
Result clearCache(const App &app, const QList<Folder> &approved);
}
