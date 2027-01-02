#include "i18n.h"
#include "window.h"
#include "controls.h"
#include "widgets.h"
#include <QDialog>
#include <QComboBox>
#include <QScrollArea>
#include <QSignalBlocker>

using namespace Widgets;

QList<Store::App> Window::reviewUpdates(const QList<App> &updates) {
    if (updates.isEmpty()) return {};
    QDialog dialog(this);
    auto body = dialogBody(dialog,Koi::tr("Review Updates"));
    const int reviewWidth = qMin(dialogWidth(*this,780),width()-32);
    auto heading = row(body);
    auto summary = label({},14,QFont::DemiBold);
    heading->addWidget(summary,1);
    auto toggle = button(Koi::tr("Deselect All"),"text");
    toggle->setObjectName("toggleSelection");
    for (const auto &title : {Koi::tr("Deselect All"),Koi::tr("Select Eligible"),Koi::tr("Select All")})
        toggle->setMinimumWidth(qMax(toggle->minimumWidth(),toggle->fontMetrics().horizontalAdvance(title) + 32));
    heading->addWidget(toggle);
    auto area = new QScrollArea;
    area->setAccessibleName(Koi::tr("Updates to apply"));
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    Controls::useScrollBar(area);
    auto sheet = new QWidget;
    sheet->setObjectName("sheet");
    auto stack = new QVBoxLayout(sheet);
    stack->setContentsMargins(4,4,8,4);
    auto rows = panel(stack);
    rows->setSpacing(5);
    QList<QCheckBox *> choices, bulk;
    for (const auto &app : updates) {
        const auto size = app.updateBytes < 0 ? Koi::tr("Size unknown") :
            QLocale().formattedDataSize(app.updateBytes,1,QLocale::DataSizeSIFormat);
        const auto identity = app.updateCategory() + "  ·  " + app.provider() + "  ·  " + (app.source == Store::Source::AppImage && app.image ?
            QUrl(app.image->offer.url).host() : app.source == Store::Source::Flatpak ?
            app.origin + "  ·  " + app.scope + "  ·  " + app.ref.section('/',2) : app.id) + "  " + app.arch;
        const auto installed = app.version.isEmpty() ? Koi::tr("Unknown") : app.version;
        if (!choices.isEmpty()) rows->addWidget(rule());
        auto line = row(rows);
        auto choice = Controls::checkBox(app.name);
        choice->setObjectName("updateChoice");
        choice->setAccessibleName(app.name);
        choice->setAccessibleDescription(Koi::tr("%1. Installed %2. Available %3. Download %4.")
                                         .arg(identity,installed,app.next,size));
        if (!app.accessChanges.text.isEmpty()) {
            choice->setAccessibleDescription(choice->accessibleDescription() + " " + app.accessChanges.text);
            auto changes = paragraph(app.accessChanges.text,false);
            changes->setObjectName("accessChanges");
            rows->addWidget(changes);
        }
        choice->setToolTip(app.name);
        choice->setMinimumWidth(0);
        choice->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        if (app.source == Store::Source::Apt || app.source == Store::Source::Brew) {
            const auto &plan = app.approvedPlan;
            if (!plan.checked || !plan.blocked.isEmpty()) {
                choice->setEnabled(false);
                rows->addWidget(paragraph(Koi::tr("Could not confirm %1 changes. Refresh and try again.").arg(app.provider())));
            }
            if (!plan.formulaReview.isEmpty()) rows->addWidget(paragraph(plan.formulaReview));
            if (!plan.additional.isEmpty()) rows->addWidget(paragraph(Koi::tr("Also installs %1").arg(plan.additional.join(", "))));
            if (!plan.upgrades.isEmpty()) rows->addWidget(paragraph(Koi::tr("Also updates %1").arg(plan.upgrades.join(", "))));
        }
        if (app.source == Store::Source::Flatpak && app.revision.isEmpty()) {
            choice->setEnabled(false);
            rows->addWidget(paragraph(Koi::tr("Revision unavailable. Refresh this source.")));
        }
        if (app.source == Store::Source::Flatpak && !app.isRuntime && !app.accessChanges.verified) {
            choice->setEnabled(false);
            if (app.accessChanges.text.isEmpty())
                rows->addWidget(paragraph(Koi::tr("Could not verify permissions. Refresh this source.")));
        }
        if (!catalog.canUpdate(app)) {
            choice->setEnabled(false);
            rows->addWidget(paragraph(Koi::tr("Last known update. Check this source again before installing.")));
        }
        if (choice->isEnabled() && app.source == Store::Source::AppImage) {
            const auto &offer = app.image->offer;
            rows->addWidget(Controls::detailValue(offer.url));
            if (!offer.sha256.isEmpty()) rows->addWidget(Controls::detailValue("SHA-256  "+offer.sha256));
            else if (!offer.sha1.isEmpty()) rows->addWidget(Controls::detailValue("SHA-1  "+offer.sha1));
            auto hint = Koi::tr("Select this AppImage to replace your managed copy. Only update from a source you trust.");
            if (offer.sha256.isEmpty() && offer.sha1.isEmpty())
                hint += " "+Koi::tr("This source provides no checksum. Verify the download address.");
            rows->addWidget(paragraph(hint));
            choice->setAccessibleDescription(choice->accessibleDescription()+" "+hint);
        } else if (choice->isEnabled() && app.accessChanges.changed) {
            auto hint = Koi::tr("Review these changes and select this app individually.");
            rows->addWidget(paragraph(hint));
            choice->setAccessibleDescription(choice->accessibleDescription() + " " + hint);
        } else if (choice->isEnabled()) {
            bulk.append(choice);
            choice->setChecked(true);
        }
        choices.append(choice);
        line->addWidget(choice,1);
        line->addWidget(label(size,12,QFont::Medium));
        auto detail = row(rows,0);
        detail->addSpacing(33);
        detail->addWidget(paragraph(identity + "  ·  " + installed + "  →  " + app.next),1);
    }
    stack->addStretch();
    area->setWidget(sheet);
    body->addWidget(area,1);
    body->addWidget(paragraph(Koi::tr("Estimates cover selected packages. Dependencies and cached files can change the download. Updates run in order. A failed update does not undo completed changes.")));
    auto actions = row(body);
    actions->addStretch();
    auto cancel = button(Koi::tr("Cancel"),"cancel");
    auto apply = button(Koi::tr("Update Selected"),"action");
    actions->addWidget(cancel);
    actions->addWidget(apply);
    cancel->setDefault(true);
    cancel->setFocus();
    apply->setAutoDefault(false);
    connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(apply,&QPushButton::clicked,&dialog,&QDialog::accept);
    if (bulk.isEmpty()) toggle->hide();
    auto allChecked = [&] {
        return std::all_of(bulk.begin(),bulk.end(),[](auto b) { return b->isChecked(); });
    };
    QList<App> selection;
    auto recalculate = [&] {
        selection.clear();
        for (int i = 0; i < updates.size(); ++i)
            if (choices.at(i)->isEnabled() && choices.at(i)->isChecked()) selection.append(updates.at(i));
        summary->setText(Koi::tr("%1 selected  ·  %2").arg(selection.size()).arg(Store::updateSize(selection)));
        toggle->setEnabled(!bulk.isEmpty() || !selection.isEmpty());
        toggle->setText(allChecked() ? Koi::tr("Deselect All") :
                        (bulk.size() == choices.size() ? Koi::tr("Select All") : Koi::tr("Select Eligible")));
        if (updates.size() == 1 && updates.first().source == Store::Source::AppImage)
            apply->setText(Koi::tr("Update"));
        else
            apply->setText(selection.size() == updates.size() ? Koi::tr("Update All") : Koi::tr("Update Selected"));
        apply->setEnabled(!selection.isEmpty());
    };
    for (auto choice : choices)
        connect(choice,&QCheckBox::toggled,&dialog,recalculate);
    connect(toggle,&QPushButton::clicked,&dialog,[&] {
        const bool all = !allChecked();
        for (auto choice : choices) {
            QSignalBlocker block(choice);
            if (!all || bulk.contains(choice)) choice->setChecked(all);
        }
        recalculate();
    });
    recalculate();
    const int content = sheet->layout()->totalHeightForWidth(reviewWidth-64);
    const int chrome = dialog.layout()->totalHeightForWidth(reviewWidth) - area->sizeHint().height();
    dialog.resize(reviewWidth,qMin(height()-40,chrome + content + 16));
    return dialog.exec() == QDialog::Accepted ? selection : QList<App>{};
}

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QJsonObject>

void Window::notifyDesktop(const QString &summary, const QString &message) {
    if (smoke) return;
    auto call = QDBusMessage::createMethodCall("org.freedesktop.Notifications","/org/freedesktop/Notifications",
                                               "org.freedesktop.Notifications","Notify");
    call << QString("Koi Store") << uint(0) << QString("org.koi.Store") << summary
         << message.toHtmlEscaped() << QStringList{} << QVariantMap{} << int(-1);
    QDBusConnection::sessionBus().asyncCall(call);
}

void Window::enqueue(const QList<Store::Job> &jobs) {
#ifdef STORE_UI_TESTS
    if (smoke && !simulateJob) return;
#endif
    if ((loading && !queue.current) || jobs.isEmpty()) return;
    for (const auto &job : jobs) {
        if (completedUpdates.contains(job.app.updateId()) || !queue.enqueue(job)) continue;
        failures.removeIf([&](const auto &failure) { return failure.first.app.updateId() == job.app.updateId(); });
    }
    syncAction();
    runNext();
}

void Window::perform(App app, const QString &operation, const QString &message, Work work,
                     std::function<void(Store::Result)> finish) {
    if (loading) return;
    Store::Job job(app,Action::Install);
    job.operation = operation;
    busy(message,true,&app);
    async([job,work,history=log,path=logFile,test=smoke] {
        auto result = work();
        auto saved = history;
        saved.append(job,result);
        return std::make_pair(result,test || saved.save(path));
    },[this,job,finish](auto outcome) {
        auto &[result,saved] = outcome;
        log.append(job,result);
        busy({});
        auto summary = result.ok ? Koi::tr("%1 completed") : Koi::tr("%1 failed. Check Activity.");
        summary = summary.arg(Koi::tr(job.verb().toUtf8().constData()));
        if (!saved) summary += Koi::tr(" · Could not save history");
        notifyDesktop(job.app.name,summary);
        finish(result);
        if (!saved && !loading) notice(summary,statusDetails);
    });
}

void Window::runNext() {
#ifdef STORE_UI_TESTS
    if (smoke && !simulateJob) return;
#endif
    if (queue.current) return;
    if (!queue.startNext()) {
        busy({});
        QString summary = Koi::tr("%1 completed, %2 failed").arg(successes).arg(errors);
        if (cancellations) summary += Koi::tr(", %1 canceled").arg(cancellations);
        if (outcomes.size() == 1) summary = outcomes.first();
        else if (skippedCleanups) summary += Koi::tr(" · Data cleanup skipped for %1. Check Activity.").arg(skippedCleanups);
        skippedCleanups = 0;
        if (!historySaved) summary += Koi::tr(" · Could not save history");
        historySaved = true;
        if (restartNeeded) summary += Koi::tr(" · Restart required");
        notifyDesktop(Koi::tr("Koi Store"),summary);
        successes = errors = cancellations = 0;
        outcomes.clear();
        if (smoke) notice(summary);
        else reload(false,false,summary);
        return;
    }
    const auto job = *queue.current;
    const auto task = job.action == Action::Install ? Koi::tr("Installing %1…") :
                      job.action == Action::Update ? Koi::tr("Updating %1…") : Koi::tr("Removing %1…");
    busy(task.arg(job.app.name),true,&job.app);
    cancelJob = std::stop_source();
    async([this,job,brew=catalog.brew,path=logFile,history=log,stop=cancelJob.get_token()] {
#ifdef STORE_UI_TESTS
        if (smoke) return std::make_pair(simulateJob(job),true);
#endif
        const auto report = [this,id=job.eventId](const Store::Progress &event) {
            QMetaObject::invokeMethod(this,[this,id,event] {
                if (queue.current && queue.current->eventId == id) updateProgress(event);
            },Qt::QueuedConnection);
        };
        auto result = job.action == Action::Remove ? Store::removeApp(job.app,brew,job.cleanup)
            : Store::transact(job.app,job.action,brew,report,stop);
        if (result.ok) result.observedVersion = job.installedVersion(brew);
        auto saved = history;
        saved.append(job,result);
        return std::make_pair(result,saved.save(path));
    },[this,job](auto response) {
        const auto &[result,saved] = response;
        log.append(job,result);
        queue.current.reset();
        if (result.ok) {
            ++successes;
            if (result.cleanup == Store::Cleanup::Skipped) ++skippedCleanups;
            completedUpdates.insert(job.app.updateId());
            restartNeeded |= result.restart;
            outcomes << (job.action == Action::Remove ? result.text : job.app.name +
                (job.action == Action::Update ? Koi::tr(" updated.") : Koi::tr(" installed.")));
        } else if (result.canceled) {
            ++cancellations;
            outcomes << job.app.name + Koi::tr(" canceled.");
        } else {
            ++errors;
            failures.prepend({job,result.text});
            while (failures.size() > 50) failures.removeLast();
            outcomes << Koi::tr("%1 failed. Open Activity for details.").arg(Koi::tr(job.verb().toUtf8().constData()));
        }
        historySaved &= saved;
        runNext();
    });
}

void Window::activityDialog() {
    QDialog dialog(this);
    auto body = dialogBody(dialog,Koi::tr("Activity"));
    dialog.resize(qMin(700,width()-32),qMin(600,height()-48));
    auto area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    Controls::useScrollBar(area);
    auto content = new QWidget;
    content->setObjectName("sheet");
    auto rows = new QVBoxLayout(content);
    rows->setContentsMargins(4,4,4,4);
    area->setWidget(content);
    body->addWidget(area,1);
    auto done = button(Koi::tr("Done"),"action");
    connect(done,&QPushButton::clicked,&dialog,&QDialog::accept);
    body->addWidget(done,0,Qt::AlignRight);
    std::optional<Store::Job> retry;
    auto filter = Controls::picker();
    filter->setAccessibleName(Koi::tr("Show activity"));
    filter->addItems({Koi::tr("All activity"),Koi::tr("Needs attention"),Koi::tr("Completed")});
    body->insertWidget(0,filter,0,Qt::AlignLeft);
    auto progressText = paragraph({});
    body->insertWidget(0,progressText);
    auto version = QString();
    auto refresh = [&] {
        const bool all = filter->currentIndex() == 0;
        progressText->setVisible(all && writing);
        progressText->setText(statusMessage + "  " + activity.stage +
            (activity.percent < 0 ? "" : QString("  %1%").arg(activity.percent)));
        const auto state = QString("%1/%2/%3/%4").arg(queue.pending.size()).arg(log.records.size())
            .arg(failures.size()).arg(queue.current ? queue.current->app.key() : QString());
        const auto revision = state + "/" + QString::number(filter->currentIndex()) +
            (log.records.isEmpty() ? QString() : log.records.first().toObject()["event"].toString());
        if (version == revision) return;
        version = revision;
        while (auto item = rows->takeAt(0)) {
            if (item->widget()) { item->widget()->hide(); item->widget()->deleteLater(); }
            delete item;
        }
        auto entry = [&](const QString &name,const QString &info,const QString &time = {},
                         const QString &outcome = {},const QString &reason = {}) {
            auto box = panel(rows);
            auto line = row(box);
            auto title = label(name,13,QFont::DemiBold);
            title->setWordWrap(true);
            line->addWidget(title,1);
            if (!time.isEmpty()) {
                auto timestamp = label(time,12,QFont::Normal,true);
                timestamp->setObjectName("activityTime");
                line->addWidget(timestamp);
            }
            if (!outcome.isEmpty()) {
                auto status = label(outcome,13,QFont::Medium);
                status->setObjectName("activityOutcome");
                box->addWidget(status);
            }
            box->addWidget(paragraph(info));
            if (!reason.isEmpty()) {
                auto message = paragraph(reason,false);
                message->setObjectName("activityReason");
                box->addWidget(message);
            }
            return line;
        };
        if (all) for (const auto &job : std::as_const(queue.pending)) {
            auto line = entry(job.app.name,Koi::tr(job.verb().toUtf8().constData()) + Koi::tr("  ·  Queued  ·  ") + job.app.provider());
            auto cancel = button(Koi::tr("Cancel"),"cancel");
            line->addWidget(cancel);
            connect(cancel,&QPushButton::clicked,&dialog,[this,key=job.app.updateId(),cancel] {
                queue.cancel(key);
                cancel->setEnabled(false);
                syncAction();
            });
        }
        int count = 0;
        for (auto record : std::as_const(log.records)) {
            auto o = record.toObject();
            const bool attention = (!o["success"].toBool() && !o["canceled"].toBool()) || o["cleanup"] == "skipped";
            if ((filter->currentIndex() == 1 && !attention) ||
                (filter->currentIndex() == 2 && (!o["success"].toBool() || attention))) continue;
            if (!count++) rows->addWidget(label(Koi::tr("History"),15,QFont::DemiBold));
            QStringList fields;
            const auto time = QDateTime::fromString(o["time"].toString(),Qt::ISODate).toLocalTime();
            const auto timestamp = QLocale().toString(time,QLocale::ShortFormat);
            if (o["scope"] == "user") fields << Koi::tr("Current user");
            if (o["scope"] == "system") fields << Koi::tr("All users");
            for (auto key : {"source","origin","arch","branch","version"})
                if (!o[key].toString().isEmpty()) fields << o[key].toString();
            if (o["success"].toBool() && !o["auxiliary"].toBool() && o["action"] != "Remove") {
                const auto version = o["installedVersion"].toString();
                fields << (version.isEmpty() ? Koi::tr("Installed version unconfirmed")
                                            : Koi::tr("Installed %1").arg(version.size() == 64 ? version.left(12) : version));
            } else if (!o["next"].toString().isEmpty()) fields << Koi::tr("Requested %1").arg(o["next"].toString());
            if (o["cleanup"] == "skipped") fields << Koi::tr("Data cleanup skipped. Check the app folder and Trash.");
            if (o["cleanup"] == "trashed") fields << Koi::tr("Private data moved to Trash");
            if (o["restart"].toBool()) fields << Koi::tr("Restart required");
            const auto action = Koi::tr(o["action"].toString().toUtf8().constData());
            const auto outcome = o["canceled"].toBool() ? Koi::tr("%1 canceled") :
                o["success"].toBool() ? Koi::tr("%1 completed") : Koi::tr("%1 failed");
            auto line = entry(o["name"].toString(),fields.join("  ·  "),timestamp,
                              outcome.arg(action),Store::recoveryHint(o));
            for (const auto &[job,error] : std::as_const(failures)) {
                if (job.eventId != o["event"].toString()) continue;
                auto details = button(Koi::tr("Details"),"text");
                line->addWidget(details);
                connect(details,&QPushButton::clicked,&dialog,[&dialog,error] {
                    messageDialog(&dialog,Koi::tr("Provider message"),error);
                });
                auto again = button(Koi::tr("Review and Retry"),"secondary");
                again->setObjectName("retry");
                line->addWidget(again);
                connect(again,&QPushButton::clicked,&dialog,[&,job] { retry = job; dialog.accept(); });
            }
        }
        if (!count && (!all || (!writing && queue.pending.isEmpty())))
            rows->addWidget(paragraph(all ? Koi::tr("No activity yet.") : Koi::tr("No matching activity.")));
        rows->addStretch();
    };
    connect(filter,&QComboBox::activated,&dialog,refresh);
    QTimer timer;
    connect(&timer,&QTimer::timeout,&dialog,refresh);
    timer.start(300);
    refresh();
    dialog.exec();
    if (!retry) return;
    if (retry->file.staging) showApp(retry->app,retry->file);
    else {
        const int i = catalog.find(retry->app.key());
        if (i < 0) { notice(Koi::tr("This package is no longer available. Refresh the catalog.")); return; }
        showApp(catalog.apps.at(i));
    }
}
