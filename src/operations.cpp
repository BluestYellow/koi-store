#include "i18n.h"
#include <limits>
#include "window.h"
#include "controls.h"
#include "widgets.h"
#include <QApplication>
#include "removal.h"
#include <QElapsedTimer>
#include <QProcess>
#include <QFileDialog>
#include <QStandardPaths>
#include <QScrollBar>
#include <QSettings>

using namespace Widgets;
using namespace Store;

void Window::reload(bool refresh, bool updates, QString completion, bool automatic) {
    if (loading) return;
    if (updates && !automatic && !selected && section == Filter::Updates) {
        if (catalogLoaded) {
            startPageCheck(true);
            render();
        }
        return;
    }
    const bool monitorOnly = !smoke && !isVisible() && autoMode &&
                             (catalog.monitorOnly || automatic || catalogSerial != 0);
    const bool startup = catalogSerial == 0 && !monitorOnly;
    const int serial = ++catalogSerial;
    if (refresh) {
        discoverCache = {};
        cacheRequested = true;
        Design::listings().clear();
    }
    if (refresh && !selected && section == Filter::Discover && query.trimmed().isEmpty())
        requestRatings(true);
    if (!completion.isEmpty()) busy(completion + Koi::tr(" Refreshing catalog…"));
    else if (!startup) busy(updates ? Koi::tr("Checking installed software for updates…") : Koi::tr("Refreshing catalog…"));
    const QString checking = !automatic && updates && selected ? selected->key() : QString();
    const auto scope = !automatic && updates && selected ? std::optional(selected->source) : std::nullopt;
    CatalogReady progress;
    if (startup && !smoke) progress = [this,serial](Catalog partial) {
        QMetaObject::invokeMethod(this,[this,serial,partial=std::move(partial)]() mutable {
            if (serial != catalogSerial || catalogLoaded) return;
            if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
            if (resultView) static_cast<Design::Model *>(resultView->model())->reset(nullptr,{});
            catalog = std::move(partial);
            catalog.preferredChannel = QSettings().value("preferredChannel").toString();
            render();
        },Qt::QueuedConnection);
    };
    Catalog previous;
    if (!startup) previous.apps = catalog.pendingUpdates();
    const auto choices = !smoke && !automatic && updates && !scope ? chooseImageSources() : QList<Image::Request>{};
    const auto imageId = scope == Source::AppImage ? selected->id : QString();
    async([refresh,updates,scope,automatic,monitorOnly,imageId,choices,mode=autoMode,progress,previous,completed=completedUpdates] {
        QStringList errors;
        for (const auto &choice : choices) {
            const auto error = Image::apply(choice);
            if (!error.isEmpty()) errors << choice.target.current.name+" — "+error;
        }
        auto data = Store::load(refresh,updates,scope,monitorOnly,progress,imageId);
        if (!errors.isEmpty()) {
            data.incomplete.insert(Source::AppImage);
            data.warnings += errors;
        }
        if (!previous.apps.isEmpty()) data.retainUpdates(previous,updates,scope,completed);
        if (automatic && mode == 2 && data.checkedSource(Source::Flatpak)) checkAutomaticAccess(data);
        return data;
    },[this,updates,completion,checking,scope,automatic,serial,startup,refresh](Store::Catalog data) {
        if (serial != catalogSerial) return;
        if (!startup) busy({});
        if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
        if (resultView) static_cast<Design::Model *>(resultView->model())->reset(nullptr,{});
        const bool recheckBrew = catalogLoaded && section == Filter::Brew && catalog.brew.isEmpty();
        catalogLoaded = !data.monitorOnly;
        if (!startup) completedUpdates.clear();
        catalog = std::move(data);
        if (!smoke) catalog.preferredChannel = QSettings().value("preferredChannel").toString();
        checked = pageAttempted = false;
        if (updates && !scope) {
            localApt = !refresh;
            checkOnEntry = false;
            recordCheck(true);
        }
        restartNeeded |= QFileInfo::exists("/run/reboot-required");
        if (catalog.monitorOnly || (!smoke && autoMode && !isVisible())) {
            if (automatic && requests.isEmpty()) finishScheduledCheck();
            // Activation can race the scheduled check. Never use a monitor
            // snapshot as the browsing catalog or consume a pending deep link.
            if (!isVisible()) discardBrowseCatalog();
            else if (!loading) reload();
            return;
        }
        syncRequests();
        const int idx = selected ? catalog.find(selected->key()) : -1;
        // Startup only adds providers. Keep an open review and its exact transaction intact.
        if (!pendingDiscoverKey.isEmpty()) {
            const int target = catalog.find(pendingDiscoverKey);
            pendingDiscoverKey.clear();
            notice({});
            if (target >= 0) showApp(catalog.apps.at(catalog.preferred(target)));
            else {
                render();
                notice(Koi::tr("This application is not available in the current catalog."));
            }
        } else if (startup) render();
        else if (idx >= 0) showApp(catalog.apps.at(idx),{},false);
        else {
            clearSelection();
            render();
        }
        if (!loading && !catalog.warnings.isEmpty()) catalogWarning(completion,updates);
        else if (!completion.isEmpty()) notice(completion);
        else if (selected && selected->key() == checking)
            notice((selected->next.isEmpty() ? Koi::tr("No update found for %1.") : Koi::tr("An update is available for %1.")).arg(selected->name));
        else if (updates) notice(Koi::tr("Update check complete."));
        else if (recheckBrew) notice(catalog.brew.isEmpty()
            ? Koi::tr("Homebrew was not found. Choose Install Homebrew to set it up.")
            : Koi::tr("Homebrew detected."));
#ifdef STORE_UI_TESTS
        if (smoke) { QTimer::singleShot(120,this,&Window::verifyUi); return; }
#endif
        if (automatic && requests.isEmpty()) finishScheduledCheck();
    },&catalogs);
}

void Window::change(App app, Action action, Store::Deb deb) {
    if (smoke || (loading && !queue.current) || queue.contains(app)) return;
    if (app.source == Source::AppImage) {
        if (action == Action::Update && catalog.canUpdate(app) && !reviewUpdates({app}).isEmpty())
            enqueue({Job{app,Action::Update}});
        return;
    }
    if (action == Action::Remove) {
        async([app] { return Store::reviewRemoval(app); },
              [this,app,serial=generation](Store::RemovalReview review) {
            if (serial != generation || !selected || queue.contains(app)) return;
            const auto choice = removalDialog(this,app,review);
            if (choice == RemovalChoice::Cancel || serial != generation) return;
            const auto cleanup = choice == RemovalChoice::RemoveAndTrash ? std::optional(review) : std::nullopt;
            enqueue({Job{app,Action::Remove,{},cleanup}});
        });
        return;
    }
    if (app.source == Source::Flatpak) {
        if (details.revision.isEmpty()) return;
        app.revision = details.revision;
    }
    if (app.source != Source::Flatpak) app.approvedPlan = details.plan;
    const QString verb = action == Action::Install ? Koi::tr("Install") : Koi::tr("Update");
    if (action == Action::Install) {
        if (!selected || selected->key() != app.key() || inspecting) return;
        if (!installDialog(this,app,details)) return;
    } else {
        QString message = description(app) + "\n" + (app.ref.isEmpty() ? app.id : app.ref);
        if (!app.version.isEmpty()) message += "  " + app.version;
        message += "  →  " + app.next + "\n" + app.updateCategory() + "  ·  " + updateSize({app}) + Koi::tr("\n\nRequired dependencies may also be installed.");
        if (!details.plan.formulaReview.isEmpty()) message += "\n" + details.plan.formulaReview;
        if (!details.plan.additional.isEmpty()) message += Koi::tr("\nAlso installs: ") + details.plan.additional.join(", ");
        if (!details.plan.upgrades.isEmpty()) message += Koi::tr("\nAlso updates: ") + details.plan.upgrades.join(", ");
        if (!details.permissionChanges.isEmpty()) message += "\n\n" + details.permissionChanges;
        if (!messageDialog(this,verb + " " + app.name + "?",message,verb)) return;
    }
    enqueue({Job{app,action,deb}});
}

void Window::installFile(const QString &path) {
    if (loading || smoke) return;
    const auto file = path.isEmpty() ? QFileDialog::getOpenFileName(this,Koi::tr("Open Package"),
        QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),Koi::tr("Software") + " (*.AppImage *.appimage *.deb *.flatpak *.flatpakref *.flatpakrepo)") : path;
    if (file.isEmpty()) return;
    if (file.endsWith(".appimage",Qt::CaseInsensitive)) {
        openImage(file);
        return;
    }
    busy(Koi::tr("Reading package metadata…"));
    if (!file.endsWith(".deb",Qt::CaseInsensitive)) {
        async([file] { return inspectFlatpak(file); },[this](FlatpakFile data) {
            busy({});
            reviewFlatpakFile(std::move(data));
        });
        return;
    }
    async([file] {
        auto deb = Store::inspectDeb(file);
        if (deb.error.isEmpty()) deb.preview.plan = Store::debianPlan(deb.app);
        return deb;
    },[this](Store::Deb deb) {
        busy({});
        if (!deb.error.isEmpty()) notice(Koi::tr("Could not open this package."),deb.error);
        else showApp(deb.app,deb);
    });
}

void Window::launch(const App &app) {
    if (smoke) return;
    if (app.source == Source::AppImage) {
        if (!QProcess::startDetached(QCoreApplication::applicationFilePath(),{"--launch-appimage",app.id}))
            notice(Koi::tr("Could not start the AppImage launcher."));
    } else if (app.source == Source::Flatpak)
        watchLaunch("flatpak",{"run","--"+app.scope,app.ref},app.name);
    else watchLaunch("gio",{"launch",app.desktop},app.name);
}

void Window::watchLaunch(const QString &program, const QStringList &args, const QString &name) {
    // The launched app must outlive this window. Do not retain its output pipes.
    auto process = new QProcess;
    process->setStandardInputFile(QProcess::nullDevice());
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    process->setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
    auto report = [this,name] {
        const auto message = Koi::tr("Could not start %1. Check that it is still installed.").arg(name);
        if (loading || !isVisible()) notifyDesktop(Koi::tr("Launch failed"),message);
        else notice(message);
    };
    connect(process,&QProcess::errorOccurred,this,[report](auto error) {
        if (error == QProcess::FailedToStart) report();
    });
    connect(process,&QProcess::errorOccurred,process,[process](auto error) {
        if (error == QProcess::FailedToStart) process->deleteLater();
    });
    QElapsedTimer elapsed;
    elapsed.start();
    connect(process,&QProcess::finished,this,[report,elapsed](int code,auto status) {
        if (elapsed.elapsed() < 15000 && (code || status != QProcess::NormalExit)) report();
    });
    connect(process,&QProcess::finished,process,&QObject::deleteLater);
    process->start(program,args);
}

void Window::cleanup(const App &app) {
    if (loading || smoke || inspecting || !selected || selected->key() != app.key()) return;
    QStringList dirs;
    qint64 bytes = 0;
    for (const auto &path : std::as_const(paths)) if (path.disposable) {
        dirs << path.path;
        if (path.reclaimable < 0 || bytes < 0 || path.reclaimable > std::numeric_limits<qint64>::max()-bytes)
            bytes = -1;
        else bytes += path.reclaimable;
    }
    const auto serial = generation;
    if (!cacheDialog(this,app,dirs,bytes) || serial != generation || loading) return;
    perform(app,QT_TRANSLATE_NOOP("Koi","Clear Cache"),Koi::tr("Clearing cache…"),
            [app,approved=paths] { return Store::clearCache(app,approved); },[this](Store::Result result) {
        notice(result.ok ? result.text : Koi::tr("Cleanup incomplete."),result.ok ? QString() : result.text);
    });
}
