#pragma once
#include "design.h"
#include "appimage.h"
#include "activity.h"
#include "sources.h"
#include "discovercache.h"
#include <QLineEdit>
#include <QLabel>
#include <QDateTime>
#include <QProgressBar>
#include <QListView>
#include <QMainWindow>
#include <QAbstractScrollArea>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>
#include <optional>

class QComboBox;
namespace Widgets { enum class RemovalChoice; }

class Window final : public QMainWindow {
    Q_OBJECT
public:
    Window(bool smoke, const QString &localDeb, const QString &appId, bool background);
    ~Window() override { Design::listings().iconWorkers.waitForDone(); searches.clear(); searches.waitForDone(); catalogs.waitForDone(); listingWorkers.waitForDone(); previews.clear(); previews.waitForDone(); pool.waitForDone(); }
    void activateStore(const QString &file,const QString &component);
protected:
    void keyPressEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
private Q_SLOTS:
    void updateTheme();
private:
    using App = Store::App;
    using Filter = Store::Filter;
    using Action = Store::Action;
    using Folder = Store::Folder;
    template<class Work, class Finish>
    void async(Work work, Finish finish, QThreadPool *workers = nullptr) {
        (workers ? workers : &pool)->start([this, work, finish] {
            auto value = work();
            QMetaObject::invokeMethod(this, [finish, value = std::move(value)]() mutable {
                finish(std::move(value));
            });
        });
    }
    void build();
    static QString titleFor(Filter section);
    static bool installedSection(Filter section);
    static QString description(const App &app);
    void navigate(Filter next, const QString &topic = {});
    struct Page {
        Filter section;
        QString query, key, collection;
        int scroll;
        Store::Deb local;
        Store::Order order;
        int searchGroup;
        QString resultKey;
    };
    Page currentPage() const;
    void rememberPage();
    void travel(QList<Page> &from, QList<Page> &to);
    void back();
    void forward();
    void restoreScroll(QAbstractScrollArea *area);
    QList<Page> past, future;
    QString query, collection;
    Store::Order order = Store::Order::Default;
    int searchGroup = -1;
    QPointer<QAbstractScrollArea> scrollArea;
    void render(std::optional<QList<int>> matches = {});
    void searchAsYouType();
    void showResults(QList<int> indices);
    int searchSerial = 0, themeSerial = 0;
    bool focusResults = false;
    QThreadPool searches, catalogs;
    int catalogSerial = 0;
    void applyTheme(const QVariantMap &properties);
    void discover(QVBoxLayout *body);
    void requestRatings(bool refresh);
    void loadVisibleListings();
    void detail(QVBoxLayout *body, const App &app);
    void inspectFolders(const App &app);
    void showApp(App app, Store::Deb local = {}, bool remember = true);
    void previewContent(QVBoxLayout *body, const App &app, const Store::PackageReview &review);
    void loadImage();
    void clearSelection();
    void reload(bool refresh = false, bool updates = false, QString completion = {}, bool automatic = false);
    void updateSidebarCount();
    void updateSummary();
    void startPageCheck(bool force);
    void receivePageCheck(Store::Source source, const Store::Catalog &result);
    void recordCheck(bool countForMonitor);
    bool checkOnEntry = false, pageAttempted = false, localApt = false;
    QList<Store::Source> checkingSources;
    int sourceCount = 0;
    void configureMonitor();
    void discardBrowseCatalog();
    void scheduledCheck();
    void finishScheduledCheck();
    void updateOptions();
    int autoMode = 0;
    bool polling = false, nativeUpdates = false;
    QTimer schedule;
    QDateTime nextAttempt, monitorCheck;
    void buildFooter(QVBoxLayout *main);
    void syncFooter();
    void updateProgress(const Store::Progress &event);
    void syncAction();
    void whenIdle(QPushButton *button, bool available = true);
    void busy(QString message, bool changing = false, const App *app = nullptr);
    void notice(const QString &message, const QString &details = {});
    void catalogWarning(const QString &completion, bool updates);
    void installFile(const QString &path);
    void openImage(const QString &file, std::shared_ptr<const Store::Image::Entry> target = {});
    void reviewImage(const Store::Image::Review &review, Store::Image::Host host,
                     std::shared_ptr<const Store::Image::Entry> target = {});
    QList<Store::Image::Request> chooseImageSources();
    void editImageSource(const Store::Image::Entry &entry);
    void imageDetail(QVBoxLayout *body, QHBoxLayout *actions, const App &app, const Store::PackageReview &review);
    void saveImage(const Store::Image::Request &request);
    void repairImage(const Store::Image::Revision &image, App candidate);
    void launch(const App &app);
    void watchLaunch(const QString &program, const QStringList &args, const QString &name);
    void change(App app, Action action, Store::Deb deb = {});
    void cleanup(const App &app);
    QList<App> reviewUpdates(const QList<App> &updates);
    void enqueue(const QList<Store::Job> &jobs);
    void runNext();
    using Work = std::function<Store::Result()>;
    void perform(App app, const QString &operation, const QString &message, Work work,
                 std::function<void(Store::Result)> finish);
    void aboutDialog();
    void activityPage();
    void refreshActivity();
    int activityFilter = 0;
    void manageSources();
    void reviewSource(Store::Remote remote, Store::RemoteAction action, const QString &verb, QDialog *dialog = nullptr);
    void sourceSuggestions(QVBoxLayout *body);
    void sourceSetup(QVBoxLayout *body);
    void setupHomebrew();
    bool suggestionsDismissed = false, catalogLoaded = false;
    void reviewFlatpakFile(Store::FlatpakFile file);
    void sourcesDialog(const Store::Sources &available);
    void notifyDesktop(const QString &summary, const QString &message);
    Store::JobQueue queue;
    std::stop_source cancelJob;
    Store::ActivityLog log;
    QList<QPair<Store::Job,QString>> failures;
    QString logFile;
    int skippedCleanups = 0, successes = 0, errors = 0, cancellations = 0;
#ifdef STORE_UI_TESTS
    std::function<Store::Result(const Store::Job &)> simulateJob;
    std::function<Store::Catalog(Store::Source,bool)> simulateCheck;
    void verifyPageChecks();
#endif
    bool historySaved = true;
    QStringList outcomes;
#ifdef STORE_UI_TESTS
    bool uiPassed = true;
    QString saveDir;
    bool capture(const QString &name);
    void verifyAbout(const QString &name);
    void verifySidebar();
    void verifyDialog(const QString &name);
    void verifyInstall(const QString &name, bool local = false);
    void verifyRemoval(const QString &name, bool available, Widgets::RemovalChoice expected, Store::Source provider = Store::Source::Flatpak);
    void verifySetup(const QString &suffix);
    void verifyBatch(const QString &name);
    void verifyContrast();
    void historyButton(const QString &id, bool enabled, bool click = false);
    void checkPicker(QComboBox *box,const QString &name,bool select);
    void verifyListReturn(const QString &name);
    void verifySources(const QString &name);
    void verifyUpdates(int searchTop);
    void previewCapture(const QString &name);
    void verifyActions(const QString &name);
    void verifyDebian(const QString &name, Store::Deb deb);
    void verifyBrew(const QString &name);
    bool verifyStartup();
    bool verifyBrowsing();
    void verifyInstalledNavigation();
    void verifySearchFlow();
    void verifyUpdatePreferences(int searchTop);
    void verifyVariants();
    void verifyDarkTheme(Store::Deb apt, int searchTop);
    void verifyActivityQueue();
    Store::Deb debianFixture();
    void verifyPreviewFlow();
    void verifyUi();
    void verifyAppImage(const QString &suffix);
#endif
    Design::Theme theme;
    QThreadPool pool, previews, listingWorkers;
    QTimer listingDelay, dailyRotation;
    QSet<QString> fetching;
    Store::Preview details;
    Store::Deb reviewed;
    QPixmap screenshot;
    QPointer<QPushButton> imageButton;
    int imageIndex = 0;
    Store::Catalog catalog;
    QSet<QString> completedUpdates;
    QDateTime lastCheck;
    bool restartNeeded = false;
    std::optional<Store::Ratings> ratings;
    Store::DiscoverPicks picks;
    Store::DiscoverCache discoverCache;
    QString pendingDiscoverKey;
    bool cacheRequested = false;
    int savedCatalog = -1;
    bool loadingRatings = false;
    Filter section = Filter::Discover;
    std::optional<App> selected;
    QList<Folder> paths;
    bool inspecting = false, loading = false, writing = false, checked = false;
    bool smoke, darkPreview = false;
    const bool integrated;
    int generation = 0, scrollPosition = 0, sidebarWidth = 188;
    QList<QPair<QString,QString>> requests;
    QPushButton *nextRequest = nullptr;
    QTimer requestTimer;
    bool holdNextRequest = false;
    void openNextRequest();
    void syncRequests();
    QTimer debounce;
    QLineEdit *search = nullptr;
    QWidget *container = nullptr;
    QWidget *installedTabs = nullptr;
    QVBoxLayout *layout = nullptr;
    QString statusMessage, statusDetails;
    std::optional<App> activeApp;
    Store::Progress activity;
    QPointer<QPushButton> changeButton;
    QWidget *footer = nullptr;
    QLabel *status = nullptr, *activityIcon = nullptr, *stage = nullptr, *percent = nullptr, *rate = nullptr;
    QProgressBar *progress = nullptr;
    QPushButton *retryCatalog = nullptr, *showDetails = nullptr, *dismiss = nullptr, *stopButton = nullptr;
    QListView *list = nullptr, *resultView = nullptr;
    QString resultKey;
    bool restoreListFocus = false;
    Design::Model *model = nullptr;
    QList<QPair<Filter,QPushButton *>> navigation;
};
