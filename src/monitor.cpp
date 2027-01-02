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
#include <QSettings>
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
    if (catalog.monitorOnly && !loading) reload();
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
    options->addItems({Koi::tr("Manual checks only"),Koi::tr("Notify me about available updates"),Koi::tr("Automatically update my Flatpak apps")});
    options->setCurrentIndex(autoMode);
    body->addWidget(options);
    body->addWidget(paragraph(Koi::tr("Automatic checks run every six hours from sign-in, including while the window is closed. Cutefish handles system update notifications when its update service is available."),false));
    body->addWidget(paragraph(Koi::tr("Automatic installation applies to stable Flathub apps in your account and their dependencies. System installations, other remotes, APT, Homebrew, AppImages, and changes to the reviewed permissions require manual review."),false));
    auto buttons = row(body);
    auto cancel = button(Koi::tr("Cancel"),"cancel");
    auto save = button(Koi::tr("Save"),"action");
    buttons->addWidget(cancel,1);
    buttons->addWidget(save,1);
    cancel->setDefault(true);
    connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(save,&QPushButton::clicked,&dialog,&QDialog::accept);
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
    if (!updated) notice(Koi::tr("Manual mode is active. The startup entry could not be removed."));
    if (autoMode) QTimer::singleShot(1000,this,&Window::scheduledCheck);
    render();
}

void Window::scheduledCheck() {
    if (smoke || !autoMode || loading || polling || QApplication::activeModalWidget() ||
        !checkDue(lastCheck,QDateTime::currentDateTime()) ||
        (nextAttempt.isValid() && nextAttempt > QDateTime::currentDateTime())) return;
    polling = true;
    // Observe the session service without triggering a second system check.
    auto request = QDBusMessage::createMethodCall("org.cutefish.Services",
        "/org/cutefish/Services/SoftwareUpdate","org.freedesktop.DBus.Properties","Get");
    request.setAutoStartService(false);
    request << QString("org.cutefish.Services.SoftwareUpdate") << QString("state");
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(request,2500),this);
    connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher] {
        QDBusPendingReply<QDBusVariant> result = *watcher;
        watcher->deleteLater();
        polling = false;
        if (loading || !autoMode || QApplication::activeModalWidget()) return;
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
