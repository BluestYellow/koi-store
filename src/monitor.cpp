#include "i18n.h"
#include "updatepolicy.h"
#include "window.h"
#include "widgets.h"
#include "controls.h"
#include <QApplication>
#include <QComboBox>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QScrollBar>
#include <QSettings>
#include <QScreen>
#include <QStandardPaths>
#include <utility>

using namespace Widgets;
using namespace Store;

void Window::discardBrowseCatalog() {
    ++searchSerial;
    searches.clear();
    dailyRotation.stop();
    listingDelay.stop();
    picks = {};
    if (resultView) static_cast<Design::Model *>(resultView->model())->reset(nullptr,{});
    Catalog retained;
    retained.monitorOnly = true;
    retained.apps = catalog.pendingUpdates();
    retained.brew = catalog.brew;
    retained.incomplete = catalog.incomplete;
    retained.confirmedUpdates = catalog.confirmedUpdates;
    // Destroy the search index and full package inventory off the UI thread.
    auto previous = std::exchange(catalog,std::move(retained));
    catalogLoaded = false;
    catalogs.start([previous=std::move(previous)]() mutable { previous = {}; });
}

void Window::activateStore(const QString &file,const QString &component) {
    showNormal();
    raise();
    activateWindow();
    if (catalog.monitorOnly && !loading) {
        checkOnEntry = !selected && section == Filter::Updates;
        reload();
    }
    if (!ratings) requestRatings(false);
    listingDelay.start();
    if (file.isEmpty() && component.isEmpty()) return;
    requests.append({file,component});
    syncRequests();
}

void Window::syncRequests() {
    if (!nextRequest) return;
    nextRequest->setText(Koi::tr("Next request (%1)").arg(requests.size()));
    const bool ready = !loading && (catalogLoaded || requests.isEmpty() || !requests.first().first.isEmpty());
    nextRequest->setEnabled(ready);
    nextRequest->setVisible(!smoke && !requests.isEmpty());
    if (requests.isEmpty()) {
        requestTimer.stop();
        holdNextRequest = false;
    } else if (!smoke && ready && !holdNextRequest && !requestTimer.isActive()) {
        requestTimer.start(0);
    }
}

void Window::openNextRequest() {
    // A button click and a queued activation can arrive in the same event loop.
    requestTimer.stop();
    if (requests.isEmpty() || smoke) return;
    if (!catalogLoaded && requests.first().first.isEmpty()) return;
    if (loading || QApplication::activeModalWidget()) {
        requestTimer.start(200);
        return;
    }
    const auto [file,component] = requests.takeFirst();
    // Leave the current review in place until the user chooses the next one.
    holdNextRequest = !requests.isEmpty();
    syncRequests();
    if (!file.isEmpty()) { installFile(file); return; }
    for (int i = 0; i < catalog.apps.size(); ++i) {
        const auto &app = catalog.apps.at(i);
        if (app.isRuntime) continue;
        if (app.id == component || app.componentId() == component) {
            showApp(catalog.apps.at(catalog.preferred(i,component)));
            return;
        }
    }
    notice(Koi::tr("This application is not available in the current catalog."));
}

void Window::configureMonitor() {
    if (smoke) return;
    QSettings settings;
    lastCheck = settings.value("updates/lastCheck").toDateTime();
    monitorCheck = settings.value("updates/monitorCheck",lastCheck).toDateTime();
    autoMode = settings.value("updates/mode",0).toInt();
    if (autoMode < 0 || autoMode > 2) autoMode = 0;
    // Migrate an existing opt-in once. Respect later desktop startup changes.
    if (autoMode && !settings.value("updates/perUserStartup",false).toBool()) {
        if (setMonitorStartup(QStandardPaths::writableLocation(QStandardPaths::ConfigLocation),true))
            settings.setValue("updates/perUserStartup",true);
        else QTimer::singleShot(0,this,[this] {
            notice(Koi::tr("Could not enable startup. Check your desktop’s startup applications."));
        });
    }
    connect(&schedule,&QTimer::timeout,this,&Window::scheduledCheck);
    schedule.start(60000);
    QTimer::singleShot(15000,this,&Window::scheduledCheck);
}

void Window::updateOptions() {
    QDialog dialog(this);
    auto body = dialogBody(dialog,Koi::tr("Update Preferences"));
    dialog.setFixedWidth(dialogWidth(*this,480));
    body->addWidget(label(Koi::tr("Automatic updates"),13,QFont::DemiBold));
    auto options = Controls::picker();
    options->setAccessibleName(Koi::tr("Automatic updates"));
    options->addItems({Koi::tr("No background checks"),Koi::tr("Notify me about updates"),Koi::tr("Auto-update my Flatpak apps")});
    options->setCurrentIndex(autoMode);
    body->addWidget(options);
    auto scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    Controls::useScrollBar(scroll);
    auto sheet = new QWidget;
    auto notes = new QVBoxLayout(sheet);
    notes->setContentsMargins(0,0,0,0);
    notes->setSpacing(16);
    notes->addWidget(paragraph(Koi::tr("Opening Updates checks installed software. If enabled, background checks run every six hours, even when the window is closed. Cutefish handles system notifications when available."),false));
    notes->addWidget(paragraph(Koi::tr("Automatic installation applies to stable Flathub apps in your account and their dependencies. System installations, other remotes, APT, Homebrew, AppImages, and changes to the reviewed permissions require manual review."),false));
    scroll->setWidget(sheet);
    sheet->setAutoFillBackground(false);
    body->addWidget(scroll,1);
    auto buttons = row(body);
    auto cancel = button(Koi::tr("Cancel"),"cancel");
    auto save = button(Koi::tr("Save"),"action");
    buttons->addWidget(cancel,1);
    buttons->addWidget(save,1);
    cancel->setDefault(true);
    connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(save,&QPushButton::clicked,&dialog,&QDialog::accept);
    const int fixed = dialog.layout()->minimumSize().height() - scroll->minimumSizeHint().height();
    const int content = notes->heightForWidth(dialog.width()-32);
    dialog.setFixedHeight(qMin(screen()->availableGeometry().height()-48,fixed + content));
    if (dialog.exec() != QDialog::Accepted || smoke) return;
    const int requested = options->currentIndex();
    const auto root = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    const bool updated = setMonitorStartup(root,requested != 0);
    if (requested && !updated) {
        notice(Koi::tr("Could not enable startup. Check your desktop’s startup applications."));
        return;
    }
    QSettings settings;
    settings.setValue("updates/mode",requested);
    settings.setValue("updates/perUserStartup",true);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        setMonitorStartup(root,autoMode != 0);
        notice(Koi::tr("Could not save update preferences."));
        return;
    }
    autoMode = requested;
    if (!updated) notice(Koi::tr("Background checks are off. The startup entry could not be removed."));
    if (autoMode) QTimer::singleShot(1000,this,&Window::scheduledCheck);
    render();
}

static QDBusMessage desktopUpdateState() {
    // Observe the session service without triggering a second system check.
    auto request = QDBusMessage::createMethodCall("org.cutefish.Services",
        "/org/cutefish/Services/SoftwareUpdate","org.freedesktop.DBus.Properties","Get");
    request.setAutoStartService(false);
    request << QString("org.cutefish.Services.SoftwareUpdate") << QString("state");
    return request;
}

void Window::scheduledCheck() {
    if (smoke || !autoMode || loading || polling || QApplication::activeModalWidget() ||
        !checkDue(monitorCheck,QDateTime::currentDateTime()) ||
        (nextAttempt.isValid() && nextAttempt > QDateTime::currentDateTime())) return;
    polling = true;
    const auto request = desktopUpdateState();
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(request,2500),this);
    connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher] {
        QDBusPendingReply<QDBusVariant> result = *watcher;
        watcher->deleteLater();
        polling = false;
        if (loading || !autoMode || QApplication::activeModalWidget() ||
            !checkDue(monitorCheck,QDateTime::currentDateTime())) return;
        const auto state = result.isError() ? QString() : result.value().variant().toString();
        if (!canCheckAlongsideDesktop(state)) return;
        nativeUpdates = !state.isEmpty();
        nextAttempt = QDateTime::currentDateTime().addSecs(3600);
        reload(false,true,{},true);
    });
}

void Window::finishScheduledCheck() {
    if (!autoMode || smoke) return;
    const auto [jobs,manual] = scheduleUpdates(catalog,autoMode == 2,nativeUpdates);
    if (manual) notifyDesktop(Koi::tr("Updates available"),Koi::tr("%1 updates are ready to review in Koi Store.").arg(manual));
    if (!jobs.isEmpty()) {
        if (!QApplication::activeModalWidget()) enqueue(jobs);
        else notifyDesktop(Koi::tr("Updates available"),Koi::tr("Review pending Flatpak updates in Koi Store."));
    }
}

void Window::recordCheck(bool countForMonitor) {
    pageAttempted = true;
    checked = catalog.warnings.isEmpty() && catalog.incomplete.isEmpty();
    if (!checked) return;
    lastCheck = QDateTime::currentDateTime();
    // Frequent page visits must not postpone an opted-in background job.
    if (countForMonitor) monitorCheck = lastCheck;
    if (!smoke) {
        QSettings settings;
        settings.setValue("updates/lastCheck",lastCheck);
        settings.setValue("updates/monitorCheck",monitorCheck);
    }
}

void Window::startPageCheck(bool force) {
    checkOnEntry = false;
#ifdef STORE_UI_TESTS
    if (smoke && !simulateCheck) return;
#endif
    if (loading || !catalogLoaded || (!force && checked &&
        !pageCheckDue(lastCheck,QDateTime::currentDateTime()))) return;

    busy(Koi::tr("Checking installed software for updates…"));
    const auto choices = force && !smoke ? chooseImageSources() : QList<Image::Request>{};
    checked = false;
    localApt = !force;
    catalog.warnings.clear();
    checkingSources = {Source::Apt, Source::Flatpak};
    if (!catalog.brew.isEmpty()) checkingSources << Source::Brew;
    for (int i : catalog.search(Filter::Packages,{})) {
        const auto &app = catalog.apps.at(i);
        if (app.source == Source::AppImage && app.image &&
            (!choices.isEmpty() || (app.image->source && !app.image->source->isEmpty()))) {
            checkingSources << Source::AppImage;
            break;
        }
    }
    sourceCount = checkingSources.size();
    for (auto source : std::as_const(checkingSources)) {
        // Serialize APT with catalog reads. The other providers share the bounded worker pool.
        async([this,source,force,choices,brew=catalog.brew] {
#ifdef STORE_UI_TESTS
            if (smoke) return simulateCheck(source,force);
#endif
            QString state;
            if (source == Source::Apt) {
                const QDBusReply<QDBusVariant> reply = QDBusConnection::sessionBus().call(
                    desktopUpdateState(),QDBus::Block,1200);
                if (reply.isValid()) state = reply.value().variant().toString();
            }
            QStringList errors;
            if (source == Source::AppImage) {
                for (const auto &choice : choices) {
                    const auto error = Image::apply(choice);
                    if (!error.isEmpty()) errors << choice.target.current.name+" — "+error;
                }
            }
            auto result = checkInstalled(source,aptCheck(force,state),brew);
            result.warnings += errors;
            return result;
        },[this,source](Catalog result) {
            receivePageCheck(source,result);
        },source == Source::Apt ? &catalogs : &pool);
    }
}

void Window::receivePageCheck(Source source, const Catalog &result) {
    if (!checkingSources.removeOne(source)) return;
    mergeUpdates(catalog,source,result);
    const bool finished = checkingSources.isEmpty();
    if (finished) {
        recordCheck(!localApt);
        busy({});
        if (!smoke && autoMode && !isVisible()) return discardBrowseCatalog();
    }
    if (!selected && section == Filter::Updates) {
        if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
        render();
        if (finished && !checked) catalogWarning({},true);
        return;
    }
    // Preserve the page, scroll position and focus if the user navigated away.
    updateSidebarCount();
    if (list) list->viewport()->update();
    if (!finished || !selected || !selected->installed) return;
    const int i = catalog.find(selected->key());
    if (i < 0) return;
    const auto &current = catalog.apps.at(i);
    if (current.next == selected->next && current.catalogCommit == selected->catalogCommit &&
        current.image == selected->image && current.updateBytes == selected->updateBytes) return;
    if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
    showApp(current,{},false);
}
