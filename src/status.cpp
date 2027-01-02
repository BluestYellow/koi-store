#include "i18n.h"
#include "window.h"
#include "controls.h"
#include "widgets.h"
#include <QApplication>
#include <QAccessible>

using namespace Widgets;
using namespace Store;

void Window::buildFooter(QVBoxLayout *main) {
    footer = new QWidget;
    main->addWidget(footer);
    auto body = new QVBoxLayout(footer);
    body->setContentsMargins(0,0,0,0);
    body->setSpacing(0);
    body->addWidget(rule());
    auto content = row(body,12);
    content->setContentsMargins(18,10,18,11);
    activityIcon = new QLabel;
    activityIcon->setFixedSize(40,40);
    content->addWidget(activityIcon);
    auto lines = new QVBoxLayout;
    lines->setSpacing(6);
    content->addLayout(lines,1);
    auto top = row(lines,10);
    status = label({},13,QFont::DemiBold);
    status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    top->addWidget(status,1);
    percent = label({},13,QFont::DemiBold);
    top->addWidget(percent);
    progress = Controls::progress();
    lines->addWidget(progress);
    auto bottom = row(lines,10);
    stage = label({},12,QFont::Normal,true);
    stage->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bottom->addWidget(stage,1);
    rate = label({},12,QFont::Normal,true);
    bottom->addWidget(rate);
    stopButton = button(Koi::tr("Cancel"),"cancel");
    connect(stopButton,&QPushButton::clicked,this,[this] {
        if (queue.current && activity.cancellable) {
            cancelJob.request_stop();
            stopButton->setEnabled(false);
        }
    });
    content->addWidget(stopButton);
    retryCatalog = button(Koi::tr("Retry"),"secondary");
    retryCatalog->hide();
    connect(retryCatalog,&QPushButton::clicked,this,[this] {
        reload(true,retryCatalog->property("updates").toBool());
    });
    content->addWidget(retryCatalog);
    showDetails = button(Koi::tr("Details"),"text");
    connect(showDetails,&QPushButton::clicked,this,[this] {
        messageDialog(this,QApplication::applicationDisplayName(),statusDetails);
    });
    content->addWidget(showDetails);
    dismiss = Controls::closeButton();
    dismiss->setAccessibleName(Koi::tr("Dismiss notification"));
    dismiss->setToolTip(Koi::tr("Dismiss"));
    connect(dismiss,&QPushButton::clicked,this,[this] { notice({}); });
    content->addWidget(dismiss);
    syncFooter();
}

void Window::syncFooter() {
    const bool changed = status->text() != statusMessage;
    status->setText(statusMessage);
    status->setAccessibleName(statusMessage);
    if (changed && isVisible() && !statusMessage.isEmpty() && QAccessible::isActive()) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        QAccessibleAnnouncementEvent announcement(this,statusMessage);
#else
        QAccessibleEvent announcement(status,QAccessible::Alert);
#endif
        QAccessible::updateAccessibility(&announcement);
    }
    status->setToolTip(statusMessage);
    showDetails->setVisible(!loading && !statusDetails.isEmpty());
    dismiss->setVisible(!loading);
    activityIcon->setVisible(activeApp.has_value());
    if (activeApp)
        Controls::setPicture(activityIcon,Design::artwork(*activeApp,40,devicePixelRatioF()));
    progress->setAccessibleName(statusMessage);
    progress->setVisible(loading);
    updateProgress(activity);
    footer->setVisible(!statusMessage.isEmpty());
}

void Window::updateProgress(const Store::Progress &event) {
    activity = event;
    stopButton->setVisible(queue.current && activity.cancellable);
    stopButton->setEnabled(!cancelJob.stop_requested());
    const bool known = event.percent >= 0 && event.percent <= 100;
    const auto caption = activeApp ? activeApp->provider() + "  ·  " + event.stage : event.stage;
    stage->setText(caption);
    progress->setAccessibleDescription(caption);
    stage->setToolTip(caption);
    stage->setVisible(!caption.isEmpty());
    rate->setText(event.rate);
    rate->setVisible(!event.rate.isEmpty());
    percent->setVisible(known);
    progress->setAccessibleDescription(caption);
    progress->setRange(0,known || !loading ? 100 : 0);
    if (known) {
        percent->setText(QString::number(event.percent) + "%");
        progress->setValue(event.percent);
    }
}

void Window::syncAction() {
    if (!changeButton || !selected) return;
    const bool current = activeApp && selected->key() == activeApp->key();
    if (current && queue.current && queue.current->action == Action::Remove)
        changeButton->setText(Koi::tr("Removing…"));
    else if (selected->installed)
        changeButton->setText(current && queue.current && queue.current->action == Action::Update ?
                              Koi::tr("Updating…") : Koi::tr("Update"));
    else
        changeButton->setText(current ? Koi::tr("Installing…") : Koi::tr("Install"));
    const bool scheduled = queue.contains(*selected) || completedUpdates.contains(selected->updateId());
    if (scheduled && !current) changeButton->setText(queue.contains(*selected) ? Koi::tr("Queued") : Koi::tr("Done"));
    const bool uncertain = selected->installed && !selected->next.isEmpty() && !catalog.canUpdate(*selected);
    if (uncertain && !scheduled) changeButton->setText(Koi::tr("Check source first"));
    // The embedded button's initial size hint only covers its original caption.
    changeButton->setMinimumWidth(qMax(88,changeButton->fontMetrics().horizontalAdvance(changeButton->text()) + 32));
    changeButton->setEnabled(!uncertain && (!loading || queue.current.has_value()) && !scheduled &&
                             (!inspecting && (selected->installed ? details.plan.blocked.isEmpty() : details.canInstall())));
}

void Window::notice(const QString &message, const QString &details) {
    if (loading) return;
    retryCatalog->hide();
    statusMessage = message;
    statusDetails = details;
    syncFooter();
}

void Window::catalogWarning(const QString &completion, bool updates) {
    QStringList providers;
    if (catalog.incomplete.contains(Source::Flatpak)) providers << "Flatpak";
    if (catalog.incomplete.contains(Source::Apt)) providers << "APT";
    if (catalog.incomplete.contains(Source::Brew)) providers << "Homebrew";
    if (catalog.incomplete.contains(Source::AppImage)) providers << "AppImage";
    const auto warning = Koi::tr("Incomplete results from %1. Check Software Sources or retry.").arg(providers.join(", "));
    notice(completion.isEmpty() ? warning : completion + " · " + warning,catalog.warnings.join("\n\n"));
    retryCatalog->setProperty("updates",updates);
    retryCatalog->show();
}

void Window::whenIdle(QPushButton *button, bool available) {
    button->setProperty("idleAction",available);
    button->setEnabled(available && !loading);
}

void Window::busy(QString message, bool changing, const App *app) {
    loading = !message.isEmpty();
    if (!loading && checkOnEntry) QTimer::singleShot(0,this,[this] {
        if (checkOnEntry && !loading && catalogLoaded && isVisible()) render();
    });
    if (!loading && !autoMode && !smoke && !isVisible()) {
        QTimer::singleShot(0,this,[this] {
            if (!loading && !autoMode && !isVisible() && !QApplication::activeModalWidget()) QApplication::quit();
        });
    }
    const bool updateQueue = writing || changing;
    writing = changing;
    syncRequests();
    for (auto button : centralWidget()->findChildren<QPushButton *>())
        if (button->property("idleAction").toBool()) button->setEnabled(!loading);
    retryCatalog->hide();
    statusMessage = message;
    statusDetails.clear();
    activeApp = app ? std::optional(*app) : std::nullopt;
    activity = {app ? Koi::tr("Preparing…") : ""};
    syncFooter();
    syncAction();
    if (updateQueue) refreshActivity();
}
