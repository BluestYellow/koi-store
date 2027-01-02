#include "window.h"
#include "widgets.h"
#include "controls.h"
#include "i18n.h"
#include <QApplication>
#include <QFileDialog>
#include <QProcess>
#include <QScrollArea>
#include <QScreen>

using namespace Store;
using namespace Widgets;

namespace {
QString version(const Image::Revision &image) {
    return (image.version.isEmpty() ? Koi::tr("Unknown version") : image.version) +
        "  ·  " + QLocale().formattedDataSize(image.bytes) + "  ·  x86-64";
}

QString identity(const Image::Revision &image) {
    return image.name + "  ·  " + version(image) + "\nSHA-256  " + image.digest;
}

std::optional<App> repairFor(const Catalog &catalog,const Image::Revision &image,Image::Host host) {
    if (!Image::check(image,host).missingLibrary) return {};
    for (const auto &app : catalog.apps)
        if (Image::repairCandidate(image,host,app)) return app;
    return {};
}

QCheckBox *launchChoice(QVBoxLayout *box,const Image::Revision &image,Image::Host host,bool installing) {
    const auto status = Image::check(image,host);
    auto mode = Controls::checkBox(Koi::tr("Run without FUSE"));
    mode->setObjectName("withoutFuse");
    mode->setEnabled(image.extract);
    mode->setChecked(image.extract && (image.withoutFuse || (installing && !status.normal)));
    box->addWidget(mode);
    if (!status.warning.isEmpty()) box->addWidget(paragraph(status.warning,false));
    box->addWidget(paragraph(image.extract
        ? Koi::tr("Extract at startup instead of mounting. This uses extra time and disk space.")
        : Koi::tr("This runtime does not advertise extraction support.")));
    return mode;
}
}

void Window::openImage(const QString &file,std::shared_ptr<const Image::Entry> target) {
    busy(Koi::tr("Inspecting AppImage…"));
    async([file] { return std::make_pair(Image::inspect(file),Image::probe()); },
          [this,target](auto result) {
        busy({});
        const auto &[review,host] = result;
        if (!review.error.isEmpty()) notice(Koi::tr("Cannot open this AppImage."),review.error);
        else reviewImage(review,host,target);
    });
}

void Window::reviewImage(const Image::Review &review,Image::Host host,std::shared_ptr<const Image::Entry> target) {
    QDialog dialog(this);
    const auto &image = review.image;
    auto layout = dialogBody(dialog,Koi::tr("Review AppImage"));
    dialog.setFixedWidth(dialogWidth(*this,490));
    auto area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setStyleSheet("QScrollArea { background: transparent; border: none; }");
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    Controls::useScrollBar(area);
    auto content = new QWidget;
    auto body = new QVBoxLayout(content);
    body->setContentsMargins(2,2,2,2);
    body->setSpacing(10);
    area->setWidget(content);
    content->setAutoFillBackground(false);
    layout->addWidget(area,1);
    auto heading = label(image.name,19,QFont::DemiBold);
    heading->setWordWrap(true);
    auto title = row(body);
    if (!review.icon.isEmpty()) {
        auto icon = new QLabel;
        icon->setFixedSize(48,48);
        auto png = QImage::fromData(review.icon,"PNG");
        Controls::setPicture(icon,QPixmap::fromImage(png.scaled(48,48,Qt::KeepAspectRatio,Qt::SmoothTransformation)));
        title->addWidget(icon);
    }
    auto names = new QVBoxLayout;
    names->addWidget(heading);
    names->addWidget(paragraph(version(image),false));
    title->addLayout(names,1);
    body->addWidget(paragraph(review.path));
    if (target) {
        body->addWidget(paragraph(Koi::tr("Replaces the selected installation. Verify the publisher before continuing."),false));
        body->addWidget(paragraph(identity(target->current)));
    }
    body->addWidget(paragraph(Koi::tr("Only run software you trust. This app can access your personal files."),false));
    body->addWidget(paragraph(Koi::tr("Koi keeps the original. Copies use a separate location and may use a different profile.")));
    auto mode = launchChoice(panel(body),image,host,true);
    if (target && target->current.withoutFuse && image.extract) mode->setChecked(true);
    QCheckBox *updates = nullptr;
    if (!target && !review.suggestion.isEmpty()) {
        auto source = panel(body);
        updates = Controls::checkBox(Koi::tr("Check this source for updates"));
        updates->setObjectName("imageSourceChoice");
        source->addWidget(updates);
        source->addWidget(Controls::detailValue(review.suggestion));
    }
    auto technical = Controls::disclosure(Koi::tr("File details"));
    body->addWidget(technical);
    auto facts = paragraph(Koi::tr("Install folder") + "\n" + Image::root() + "\nSHA-256  " + image.digest);
    facts->hide();
    body->addWidget(facts);
    connect(technical,&QPushButton::toggled,facts,&QWidget::setVisible);
    auto candidate = repairFor(catalog,image,host);
    if (candidate) {
        auto repair = button(Koi::tr("Review Legacy FUSE Support"),"secondary");
        body->addWidget(repair);
        connect(repair,&QPushButton::clicked,&dialog,[&dialog] { dialog.done(3); });
    }
    body->addStretch();
    auto actions = row(layout);
    auto cancel = button(Koi::tr("Cancel"),"cancel");
    connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    actions->addWidget(cancel);
    cancel->setDefault(true);
    area->setFocus(Qt::OtherFocusReason);
    actions->addStretch();
    if (!target) {
        auto run = button(Koi::tr("Run Once"),"secondary");
        actions->addWidget(run);
        connect(run,&QPushButton::clicked,&dialog,[&dialog] { dialog.done(2); });
        if (!Image::check(image,host).normal) {
            run->setEnabled(mode->isChecked());
            connect(mode,&QCheckBox::toggled,run,&QPushButton::setEnabled);
        }
    }
    auto install = button(target ? Koi::tr("Replace") : Koi::tr("Install"),"action");
    actions->addWidget(install);
    connect(install,&QPushButton::clicked,&dialog,&QDialog::accept);
    dialog.resize(dialog.width(),qMin(target || candidate ? 540 : 450,screen()->availableGeometry().height()-48));
    const auto choice = dialog.exec();
    if (smoke || loading || !choice) return;
    if (choice == 3 && candidate) {
        repairImage(image,*candidate);
    } else if (choice == 2 && !target) {
        QStringList args{"--run-appimage-once",image.digest};
        if (mode->isChecked()) args << "--without-fuse";
        args << "--" << review.path;
        if (!QProcess::startDetached(QCoreApplication::applicationFilePath(),args))
            notice(Koi::tr("Could not start the AppImage launcher."));
    } else if (choice == QDialog::Accepted) {
        Image::Entry entry;
        if (target) entry = *target;
        else entry.id = Image::newId();
        Image::Request request{target ? Image::Change::Replace : Image::Change::Install,entry,review,mode->isChecked()};
        if (updates) request.source = updates->isChecked() ? review.suggestion : QString();
        saveImage(request);
    }
}

void Window::saveImage(const Image::Request &request) {
    if (smoke || loading) return;
    App app;
    app.source = Source::AppImage;
    app.id = request.target.id;
    app.name = request.change == Image::Change::Install ? request.review.image.name : request.target.current.name;
    app.scope = "user";
    app.arch = "amd64";
    QString verb;
    switch (request.change) {
    case Image::Change::Install: verb = QT_TRANSLATE_NOOP("Koi","Install"); break;
    case Image::Change::Configure: verb = QT_TRANSLATE_NOOP("Koi","Change update source"); break;
    case Image::Change::Update: verb = QT_TRANSLATE_NOOP("Koi","Update"); break;
    case Image::Change::Preference: verb = QT_TRANSLATE_NOOP("Koi","Save launch mode"); break;
    case Image::Change::Replace: verb = QT_TRANSLATE_NOOP("Koi","Replace"); break;
    case Image::Change::Rollback: verb = QT_TRANSLATE_NOOP("Koi","Roll Back"); break;
    case Image::Change::Remove: verb = QT_TRANSLATE_NOOP("Koi","Remove"); break;
    }
    perform(app,verb,Koi::tr("Saving AppImage changes…"),[request] {
        auto error = Image::apply(request);
        return Result{error.isEmpty(),error};
    },[this,request](Result result) {
        if (!result.ok) notice(Koi::tr("AppImage change failed."),result.text);
        else if (request.change == Image::Change::Configure && request.source && !request.source->isEmpty() &&
                 selected && selected->id == request.target.id) reload(false,true);
        else reload(false,false,Koi::tr("AppImage changes saved."));
    });
}

void Window::repairImage(const Image::Revision &image, App candidate) {
    if (smoke || loading) return;
    busy(Koi::tr("Checking legacy FUSE support…"));
    async([image,candidate] {
        return Image::repairCandidate(image,Image::probe(),candidate) ? debianPlan(candidate) : InstallPlan{};
    },[this,image,candidate](InstallPlan plan) mutable {
        busy({});
        if (!Image::safeRepair(candidate,plan)) {
            notice(Koi::tr("Could not confirm a library-only installation. No system changes were made."),plan.blocked);
            return;
        }
        if (!messageDialog(this,Koi::tr("Install legacy FUSE support?"),
            Koi::tr("Install %1:%2 %3 for all users through APT. FUSE 3 will stay installed. This will not start the AppImage.")
                .arg(candidate.id,candidate.arch,candidate.version),Koi::tr("Install")) || loading) return;
        candidate.approvedPlan = plan;
        perform(candidate,QT_TRANSLATE_NOOP("Koi","Install"),Koi::tr("Installing legacy FUSE support…"),[image,candidate] {
            if (!Image::repairCandidate(image,Image::probe(),candidate))
                return Result{false,Koi::tr("FUSE availability changed. Review the app again.")};
            auto result = transact(candidate,Action::Install,{});
            if (result.ok && !Image::probe().library)
                return Result{false,Koi::tr("The library is still unavailable after installation.")};
            return result;
        },[this](Result result) {
            if (!result.ok) notice(Koi::tr("Could not enable legacy FUSE support."),result.text);
            else reload(false,false,Koi::tr("Legacy FUSE support installed. Review the app again."));
        });
    });
}

QList<Image::Request> Window::chooseImageSources() {
    QList<Image::Request> choices;
    for (const auto &app : std::as_const(catalog.apps)) {
        if (app.source == Source::AppImage && app.image && !app.image->source && !app.image->suggestion.isEmpty())
            choices.append({Image::Change::Configure,*app.image});
    }
    if (choices.isEmpty()) return {};
    QDialog dialog(this);
    auto body = dialogBody(dialog,Koi::tr("AppImage Updates"));
    dialog.setFixedWidth(dialogWidth(*this,520));
    body->addWidget(paragraph(Koi::tr("Choose which AppImages to check for updates. Only select sources you trust. You can change these choices on each app’s page."),false));
    auto area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    Controls::useScrollBar(area);
    auto sheet = new QWidget;
    auto rows = new QVBoxLayout(sheet);
    rows->setContentsMargins(0,0,8,0);
    QList<QCheckBox *> checks;
    for (const auto &request : std::as_const(choices)) {
        const auto &entry = request.target;
        auto box = panel(rows);
        auto choice = Controls::checkBox(entry.current.name);
        choice->setObjectName("imageSourceChoice");
        choice->setAccessibleDescription(entry.suggestion);
        choice->setMinimumWidth(0);
        choice->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        box->addWidget(choice);
        auto source = Controls::detailValue(entry.suggestion);
        box->addWidget(source);
        checks << choice;
    }
    rows->addStretch();
    area->setWidget(sheet);
    sheet->setAutoFillBackground(false);
    body->addWidget(area,1);
    auto buttons = row(body);
    auto skip = button(Koi::tr("Skip for Now"),"cancel");
    auto save = button(Koi::tr("Save and Check"),"action");
    buttons->addWidget(skip);
    buttons->addStretch();
    buttons->addWidget(save);
    skip->setDefault(true);
    connect(skip,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(save,&QPushButton::clicked,&dialog,&QDialog::accept);
    dialog.resize(dialog.width(),qMin(460,205+int(choices.size())*104));
    if (dialog.exec() != QDialog::Accepted) return {};
    for (int i=0;i<checks.size();++i)
        choices[i].source = checks[i]->isChecked() ? choices.at(i).target.suggestion : QString();
    return choices;
}

void Window::editImageSource(const Image::Entry &entry) {
    if (loading) return;
    QDialog dialog(this);
    auto body = dialogBody(dialog,Koi::tr("AppImage Update Source"));
    dialog.setFixedWidth(dialogWidth(*this,510));
    auto title = label(entry.current.name,17,QFont::DemiBold);
    title->setWordWrap(true);
    body->addWidget(title);
    body->addWidget(paragraph(Koi::tr("Enter a GitHub project URL or an HTTPS link to an AppImage or .zsync file. Only enable sources you trust."),false));
    auto input = Controls::textField(body,Koi::tr("Update source"),entry.source && !entry.source->isEmpty() ?
                                     *entry.source : entry.suggestion);
    input->setObjectName("imageSource");
    input->setCursorPosition(0);
    body->addWidget(paragraph(Koi::tr("GitHub checks the latest stable release. Direct AppImage links only detect changes in file size.")));
    auto buttons = row(body);
    auto cancel = button(Koi::tr("Cancel"),"cancel");
    buttons->addWidget(cancel);
    cancel->setDefault(true);
    connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    buttons->addStretch();
    if (entry.source && !entry.source->isEmpty()) {
        auto disable = button(Koi::tr("Disable"),"secondary");
        buttons->addWidget(disable);
        connect(disable,&QPushButton::clicked,&dialog,[&dialog] { dialog.done(2); });
    }
    auto save = button(Koi::tr("Save and Check"),"action");
    auto validate = [input,save] { save->setEnabled(Image::validSource(input->text().trimmed())); };
    connect(input,&QLineEdit::textChanged,&dialog,validate);
    validate();
    buttons->addWidget(save);
    connect(save,&QPushButton::clicked,&dialog,&QDialog::accept);
    const auto choice = dialog.exec();
    if (!choice || loading || smoke) return;
    saveImage({Image::Change::Configure,entry,{},false,choice == 2 ? QString() : input->text().trimmed()});
}

void Window::imageDetail(QVBoxLayout *body,QHBoxLayout *actions,const App &app,const PackageReview &review) {
    const auto entry = app.image;
    const auto &image = entry->current;
    auto replace = button(Koi::tr("Replace from File"),"secondary");
    whenIdle(replace);
    actions->addWidget(replace);
    connect(replace,&QPushButton::clicked,this,[this,entry] {
        if (loading || smoke) return;
        auto file = QFileDialog::getOpenFileName(this,Koi::tr("Replace from File"),{},
                                                Koi::tr("AppImages (*.AppImage *.appimage)"));
        if (!file.isEmpty() && !loading) openImage(file,entry);
    });
    auto remove = button(Koi::tr("Remove…"),"remove");
    whenIdle(remove);
    actions->addWidget(remove);
    actions->addStretch();
    connect(remove,&QPushButton::clicked,this,[this,entry] {
        if (smoke || loading) return;
        auto message = Koi::tr("Remove the managed versions and menu shortcut? Your original files and settings will stay in place.");
        message += "\n\n"+entry->path();
        if (!entry->previous.digest.isEmpty()) message += "\n"+entry->previous.digest+".AppImage";
        if (messageDialog(this,Koi::tr("Remove %1?").arg(entry->current.name),message,Koi::tr("Remove"),true))
            saveImage({Image::Change::Remove,*entry});
    });
    packageSummary(body,app,details,review);
    if (entry->currentMissing)
        body->addWidget(paragraph(!entry->previous.digest.isEmpty() && !entry->previousMissing
            ? Koi::tr("The AppImage file is missing. Roll back to the previous version or replace it from a file.")
            : Koi::tr("The AppImage file is missing. Replace it from a file or remove the installation."),false));
    else if (entry->previousMissing)
        body->addWidget(paragraph(Koi::tr("The previous AppImage file is missing. Rollback is unavailable."),false));
    auto options = panel(body);
    options->addWidget(label(Koi::tr("Launch options"),15,QFont::DemiBold));
    auto mode = launchChoice(options,image,entry->host,false);
    mode->setEnabled(image.extract && !loading);
    connect(mode,&QCheckBox::clicked,this,[this,entry,mode](bool enabled) {
        mode->setChecked(entry->current.withoutFuse);
        saveImage({Image::Change::Preference,*entry,{},enabled});
    });
    if (auto candidate = repairFor(catalog,image,entry->host)) {
        auto repair = button(Koi::tr("Review Legacy FUSE Support"),"secondary");
        whenIdle(repair);
        options->addWidget(repair,0,Qt::AlignLeft);
        connect(repair,&QPushButton::clicked,this,[this,image,candidate] { repairImage(image,*candidate); });
    }
    auto updates = panel(body);
    auto line = row(updates);
    line->addWidget(label(Koi::tr("Updates"),15,QFont::DemiBold));
    line->addStretch();
    const bool enabled = entry->source && !entry->source->isEmpty();
    if (enabled) {
        auto check = button(Koi::tr("Check for Updates"),"secondary");
        whenIdle(check);
        line->addWidget(check);
        connect(check,&QPushButton::clicked,this,[this] { reload(false,true); });
    }
    auto configure = button(enabled ? Koi::tr("Edit Source…") : Koi::tr("Set Up Updates…"),"secondary");
    whenIdle(configure);
    line->addWidget(configure);
    connect(configure,&QPushButton::clicked,this,[this,entry] { editImageSource(*entry); });
    if (enabled) {
        if (!entry->checkError.isEmpty()) updates->addWidget(paragraph(entry->checkError,false));
        else if (!app.next.isEmpty())
            updates->addWidget(paragraph(Koi::tr("Available: %1  ·  %2").arg(app.next,updateSize({app})),false));
        else if (entry->checked) updates->addWidget(paragraph(Koi::tr("No update found."),false));
        updates->addWidget(Controls::detailValue(*entry->source));
    } else {
        updates->addWidget(paragraph(entry->suggestion.isEmpty()
            ? Koi::tr("Add an update source to include this AppImage in Updates.")
            : Koi::tr("This AppImage suggests an update source. Review it to enable checks.")));
    }
    if (!entry->previous.digest.isEmpty() && !entry->previousMissing) {
        auto prior = row(panel(body));
        auto info = new QVBoxLayout;
        info->addWidget(label(Koi::tr("Previous version"),15,QFont::DemiBold));
        info->addWidget(paragraph(version(entry->previous)));
        prior->addLayout(info,1);
        auto rollback = button(Koi::tr("Roll Back"),"secondary");
        whenIdle(rollback);
        prior->addWidget(rollback);
        connect(rollback,&QPushButton::clicked,this,[this,entry] {
            if (loading || smoke) return;
            if (messageDialog(this,Koi::tr("Restore the previous version?"),
                identity(entry->previous)+"\n\n"+Koi::tr("This restores the launch mode but cannot undo changes to your personal files."),
                Koi::tr("Roll Back"))) saveImage({Image::Change::Rollback,*entry});
        });
    }
}
