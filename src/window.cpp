#include "i18n.h"
#include "window.h"
#include "controls.h"
#include "widgets.h"
#include <QApplication>
#include "chrome.h"
#include <QCloseEvent>
#include <QComboBox>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QFileInfo>
#include <QStandardPaths>
#include <QPixmapCache>
#include <QShortcut>
#include <QScrollBar>
#include <QSettings>

using namespace Widgets;
using namespace Store;

Window::Window(bool test, const QString &deb, const QString &appId, bool background)
    : smoke(test), integrated(Chrome::supported(test)) {
    requestTimer.setSingleShot(true);
    connect(&requestTimer,&QTimer::timeout,this,&Window::openNextRequest);
    if (!deb.isEmpty() || !appId.isEmpty()) requests.append({deb,appId});
    if (integrated) setWindowFlag(Qt::FramelessWindowHint);
    searches.setMaxThreadCount(1);
    catalogs.setMaxThreadCount(1);
    pool.setMaxThreadCount(2);
    previews.setMaxThreadCount(2);
    listingWorkers.setMaxThreadCount(4);
    dailyRotation.setSingleShot(true);
    dailyRotation.setTimerType(Qt::PreciseTimer);
    connect(&dailyRotation,&QTimer::timeout,this,[this] {
        if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
        render();
        requestRatings(false);
    });
    listingDelay.setSingleShot(true);
    listingDelay.setInterval(100);
    connect(&listingDelay,&QTimer::timeout,this,&Window::loadVisibleListings);
    setWindowTitle(QApplication::applicationDisplayName());
    setMinimumSize(790,550);
    resize(1120,770);
    setAcceptDrops(true);
    debounce.setSingleShot(true);
    debounce.setInterval(60);
    connect(&debounce, &QTimer::timeout, this, &Window::searchAsYouType);
    new QShortcut(QKeySequence("Ctrl+J"), this, [this] { navigate(Filter::Activity); });
    new QShortcut(QKeySequence::Find, this, [this] { search->setFocus(); search->selectAll(); });
    new QShortcut(QKeySequence::Back, this, [this] { back(); });
    new QShortcut(QKeySequence::Forward, this, [this] { forward(); });
    new QShortcut(QKeySequence::Refresh, this, [this] {
        if (section != Filter::Activity || selected) reload(true,section == Filter::Updates);
    });
    new QShortcut(QKeySequence::Open, this, [this] { installFile({}); });
    new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] {
        if (selected || section == Filter::AllApps || section == Filter::Activity) back();
        else if (!query.isEmpty()) search->clear();
    });
    if (!smoke) {
        setOnlineExtras(QSettings().value("privacy/onlineExtras",true).toBool());
        suggestionsDismissed = QSettings().value("sources/dismissed",false).toBool();
        logFile = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/activity.json";
        async([path=logFile] { return ActivityLog::load(path); },[this](ActivityLog saved) {
            if (log.records.isEmpty()) {
                log = std::move(saved);
                refreshActivity();
            }
        });
        auto bus = QDBusConnection::sessionBus();
        for (const auto &signal : {"darkModeChanged","accentColorChanged","systemFontChanged","systemFontPointSizeChanged","iconThemeChanged","coloredWindowControlsChanged"})
            bus.connect("org.cutefish.Services", "/org/cutefish/Services/Appearance",
                        "org.cutefish.Services.Appearance", signal, this, SLOT(updateTheme()));
    }
    catalog.monitorOnly = background;
    configureMonitor();
    updateTheme();
    search->setFocus(Qt::OtherFocusReason);
    if (!background) reload();
#ifdef STORE_UI_TESTS
    if (smoke) {
        uiPassed &= !loading && footer->isHidden() && search->isEnabled()
            && container->findChild<QComboBox *>("categories");
    }
#endif
}

void Window::updateTheme() {
    if (!centralWidget() || smoke) applyTheme({});
    if (smoke) return;
    auto request = QDBusMessage::createMethodCall("org.cutefish.Services","/org/cutefish/Services/Appearance",
        "org.freedesktop.DBus.Properties","GetAll");
    request << QString("org.cutefish.Services.Appearance");
    auto call = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(request,1200),this);
    connect(call,&QDBusPendingCallWatcher::finished,this,[this,call,serial=++themeSerial] {
        QDBusPendingReply<QVariantMap> reply = *call;
        call->deleteLater();
        if (serial == themeSerial && !reply.isError()) applyTheme(reply.value());
    });
}

void Window::applyTheme(const QVariantMap &properties) {
    const bool searching = search && focusWidget() == search;
    if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
    theme = Design::appearance(darkPreview,smoke,properties);
    QPixmapCache::clear();
    build();
    render();
    if (searching) search->setFocus();
    else container->setFocus();
}

void Window::closeEvent(QCloseEvent *event) {
    if (writing) {
        event->ignore();
        hide();
        if (!smoke) notifyDesktop(Koi::tr("Work continues in the background"),
                                 Koi::tr("Reopen Koi Store to follow progress."));
    } else if (autoMode && !smoke) {
        event->ignore();
        hide();
        if (!loading) discardBrowseCatalog();
    } else QMainWindow::closeEvent(event);
}

void Window::dragEnterEvent(QDragEnterEvent *event) {
    auto urls = event->mimeData()->urls();
    if (!loading && urls.size() == 1 && urls.first().isLocalFile() &&
        QStringList{"appimage","deb","flatpak","flatpakref","flatpakrepo"}.contains(QFileInfo(urls.first().toLocalFile()).suffix().toLower())) event->acceptProposedAction();
}

void Window::dropEvent(QDropEvent *event) {
    event->acceptProposedAction();
    installFile(event->mimeData()->urls().value(0).toLocalFile());
}
