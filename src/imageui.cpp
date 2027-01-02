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

QCheckBox *launchChoice(QVBoxLayout *body,const Image::Revision &image,Image::Host host,bool installing) {
    const auto status = Image::check(image,host);
    auto box = panel(body);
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
    auto mode = launchChoice(body,image,host,true);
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
    cancel->setDefault(true);
    cancel->setFocus();
    connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    actions->addWidget(cancel);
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
        saveImage({target ? Image::Change::Replace : Image::Change::Install,entry,review,mode->isChecked()});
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
    case Image::Change::Preference: verb = QT_TRANSLATE_NOOP("Koi","Save launch mode"); break;
    case Image::Change::Replace: verb = QT_TRANSLATE_NOOP("Koi","Replace"); break;
    case Image::Change::Rollback: verb = QT_TRANSLATE_NOOP("Koi","Roll Back"); break;
    case Image::Change::Remove: verb = QT_TRANSLATE_NOOP("Koi","Remove"); break;
    }
    perform(app,verb,Koi::tr("Saving AppImage changes…"),[request] {
        auto error = Image::apply(request);
        return Result{error.isEmpty(),error};
    },[this](Result result) {
        if (!result.ok) notice(Koi::tr("AppImage change failed."),result.text);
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

void Window::imageDetail(QVBoxLayout *body,const App &app) {
    const auto entry = app.image;
    if (!entry) return;
    const auto &image = entry->current;
    auto actions = row(body);
    auto open = button(Koi::tr("Open"),"action");
    whenIdle(open);
    connect(open,&QPushButton::clicked,this,[this,app] { launch(app); });
    actions->addWidget(open);
    auto replace = button(Koi::tr("Replace from File"),"secondary");
    whenIdle(replace);
    actions->addWidget(replace);
    connect(replace,&QPushButton::clicked,this,[this,entry] {
        if (loading || smoke) return;
        auto file = QFileDialog::getOpenFileName(this,Koi::tr("Replace from File"),{},
                                                Koi::tr("AppImages (*.AppImage *.appimage)"));
        if (!file.isEmpty() && !loading) openImage(file,entry);
    });
    actions->addStretch();
    auto remove = button(Koi::tr("Remove…"),"remove");
    whenIdle(remove);
    actions->addWidget(remove);
    connect(remove,&QPushButton::clicked,this,[this,entry] {
        if (smoke || loading) return;
        auto message = Koi::tr("Remove the managed versions and menu shortcut? Your original files and settings will stay in place.");
        message += "\n\n"+entry->path();
        if (!entry->previous.digest.isEmpty()) message += "\n"+entry->previous.digest+".AppImage";
        if (messageDialog(this,Koi::tr("Remove %1?").arg(entry->current.name),message,Koi::tr("Remove"),true))
            saveImage({Image::Change::Remove,*entry});
    });
    body->addWidget(label(Koi::tr("Launch options"),16,QFont::DemiBold));
    auto mode = launchChoice(body,image,entry->host,false);
    mode->setEnabled(image.extract && !loading);
    connect(mode,&QCheckBox::clicked,this,[this,entry,mode](bool enabled) {
        mode->setChecked(entry->current.withoutFuse);
        saveImage({Image::Change::Preference,*entry,{},enabled});
    });
    if (auto candidate = repairFor(catalog,image,entry->host)) {
        auto repair = button(Koi::tr("Review Legacy FUSE Support"),"secondary");
        whenIdle(repair);
        body->addWidget(repair,0,Qt::AlignLeft);
        connect(repair,&QPushButton::clicked,this,[this,image,candidate] { repairImage(image,*candidate); });
    }
    body->addWidget(label(Koi::tr("Installed version"),16,QFont::DemiBold));
    auto files = panel(body);
    files->addWidget(paragraph(version(image),false));
    auto location = entry->path();
    if (location.startsWith(QDir::homePath()+"/")) location.replace(0,QDir::homePath().size(),"~");
    files->addWidget(paragraph(location));
    if (!entry->previous.digest.isEmpty()) {
        auto prior = row(files);
        prior->addWidget(paragraph(Koi::tr("Previous") + "  ·  " + version(entry->previous)),1);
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
