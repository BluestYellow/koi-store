#include "i18n.h"
#include "widgets.h"
#include "controls.h"
#include "design.h"
#include "removal.h"
#include <QDir>
#include <QApplication>
#include <QScreen>
#include <QScrollArea>

namespace Widgets {
namespace {
using namespace Store;

QLabel *wrapped(const QString &text, int size = 13, int weight = QFont::Normal, bool muted = false) {
    auto l = label(text,size,weight,muted);
    l->setWordWrap(true);
    l->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return l;
}

void fields(QVBoxLayout *box, const PackageReview::Rows &rows) {
    box->setContentsMargins(14,12,14,12);
    box->setSpacing(8);
    for (const auto &[key,value,revealPath] : rows) {
        auto line = row(box);
        auto caption = label(key,12,QFont::Normal,true);
        caption->setWordWrap(true);
        caption->setFixedWidth(Design::font(12).pixelSize()*8);
        line->addWidget(caption,0,Qt::AlignTop);
        auto text = revealPath.isEmpty() ? Controls::detailValue(value) : fileLocation(value,revealPath);
        caption->setBuddy(text);
        line->addWidget(text,1);
    }
}

void changes(QVBoxLayout *box, const QStringList &names, bool upgrades) {
    if (names.isEmpty()) return;
    auto line = row(box,10);
    if (names.size() <= 3) {
        auto caption = label(upgrades ? Koi::tr("Updates") : Koi::tr("Also installs"),13,QFont::DemiBold);
        caption->setMinimumWidth(QFontMetrics(caption->font()).horizontalAdvance(Koi::tr("Also installs")) + 10);
        line->addWidget(caption,0,Qt::AlignTop);
        line->addWidget(Controls::detailValue(names.join(", ")),1);
        return;
    }
    const auto title = QString::number(names.size()) + (upgrades ? " packages to update" : " additional packages");
    line->addWidget(wrapped(title,13,QFont::DemiBold),1);
    auto all = button(Koi::tr("View all"),"text");
    all->setMinimumWidth(qMax(90,all->minimumWidth()));
    all->setAccessibleName(Koi::tr("View all ") + title);
    QObject::connect(all,&QPushButton::clicked,all,[all,title,names] {
        messageDialog(all,title,names.join("\n"));
    });
    line->addWidget(all);
}

void installImpact(QVBoxLayout *body, const InstallImpact &impact, const InstallPlan &plan, Source source) {
    if (!impact.caution.isEmpty()) body->addWidget(wrapped(impact.caution));
    if (!impact.replacement.isEmpty())
        body->addWidget(wrapped(Koi::tr("Replace installed version   ") + impact.replacement,13,QFont::DemiBold));
    if (!impact.download.isEmpty()) {
        auto box = panel(body);
        box->setContentsMargins(14,11,14,11);
        box->setSpacing(5);
        auto line = row(box,8);
        auto caption = label(Koi::tr("Estimated download"),13,QFont::DemiBold);
        caption->setMinimumWidth(caption->sizeHint().width() + 10);
        line->addWidget(caption,0,Qt::AlignTop);
        auto amount = wrapped(impact.download,13,QFont::DemiBold);
        amount->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
        line->addWidget(amount,1);
        if (!impact.note.isEmpty()) box->addWidget(wrapped(impact.note,12,QFont::Normal,true));
    } else if (!impact.note.isEmpty()) body->addWidget(wrapped(impact.note));
    if (source == Source::Flatpak) return;
    if (!plan.checked) {
        body->addWidget(wrapped(Koi::tr("Additional package changes could not be confirmed."),12));
        return;
    }
    if (plan.additional.isEmpty() && plan.upgrades.isEmpty()) return;
    auto box = panel(body);
    changes(box,plan.additional,false);
    changes(box,plan.upgrades,true);
}

void permissions(QVBoxLayout *layout, const Preview &p) {
    auto list = new QVBoxLayout;
    list->setSpacing(6);
    layout->addLayout(list);
    list->addWidget(label(Koi::tr("Permissions"),13,QFont::DemiBold));
    if (p.permissions.isEmpty()) {
        list->addWidget(wrapped(Koi::tr("Permissions unavailable. Requested access is unknown.")));
        return;
    }
    if (p.accessSummary().isEmpty()) {
        list->addWidget(wrapped(Koi::tr("Review the full Flatpak manifest for declared access.")));
        return;
    }
    auto entry = [list](const QString &name, const QString &icon) {
        auto line = row(list,8);
        line->addWidget(Controls::permissionIcon(icon),0,Qt::AlignTop);
        line->addWidget(wrapped(name),1);
    };
    for (const auto &access : p.systemAccess) entry(Koi::tr(access.toUtf8().constData()),"computer");
    for (const auto &file : p.files) entry(file,"folder");
    for (const auto &access : p.access) {
        static const QHash<QString,QString> icons{
            {"Audio and microphone","audio-input-microphone"}, {"Network","network-wireless"},
            {"Printing","printer"}, {"X11 display","video-display"}, {"Graphics acceleration","video-display"}
        };
        entry(Koi::tr(access.toUtf8().constData()),icons.value(access,"computer"));
    }
}

QCheckBox *removalOptions(QVBoxLayout *layout, const App &app, const RemovalReview &review) {
    auto options = panel(layout);
    options->setContentsMargins(14,12,14,12);
    options->setSpacing(6);
    if (review.scope == RemovalReview::Scope::PackageOnly) {
        options->addWidget(label(app.source == Source::Brew ? Koi::tr("Remove formula only") : Koi::tr("Remove package only"),13,QFont::DemiBold));
        options->addWidget(wrapped(review.reason,12,QFont::Normal,true));
        return nullptr;
    }
    if (!review.available()) {
        options->addWidget(label(Koi::tr("Your data will be kept"),13,QFont::DemiBold));
        options->addWidget(wrapped(Koi::tr("Deep cleanup unavailable. ") + review.reason,12,QFont::Normal,true));
        return nullptr;
    }
    options->addWidget(label(Koi::tr("Deep cleanup"),13,QFont::DemiBold));
    auto cleanup = Controls::checkBox(Koi::tr("Move my app data to Trash"));
    cleanup->setObjectName("deepCleanup");
    options->addWidget(cleanup);
    auto path = Controls::detailValue(QDir::home().relativeFilePath(review.folder).prepend("~/"));
    cleanup->setAccessibleDescription(Koi::tr("Move %1 to Trash after removing %2").arg(review.folder,app.name));
    options->addWidget(path);
    options->addWidget(wrapped(Koi::tr("This includes all files, settings, and cache in this folder. You can restore it from Trash."),12,QFont::Normal,true));
    return cleanup;
}

enum class Decision { Cancel, Confirm, ConfirmWithData };

Decision packageDialog(QWidget *parent, const App &app, const Preview &preview,
                       const RemovalReview *removal, const QStringList *cache = nullptr, qint64 bytes = -1) {
    const QString verb = cache ? Koi::tr("Clear Cache") : removal ? Koi::tr("Remove") : Koi::tr("Install");
    const QString question = cache ? Koi::tr("Clear cache for %1?").arg(app.name) : Koi::tr("%1 %2?").arg(verb,app.name);
    const bool installing = !cache && !removal;
    const auto impact = installing ? preview.installation(app) : InstallImpact{};
    auto review = preview.review(app,app.archiveDigest);
    QDialog dialog(parent->window());
    auto body = dialogBody(dialog,QApplication::applicationDisplayName());
    body->setContentsMargins(20,8,20,16);
    dialog.setAccessibleName(question);
    const auto available = parent->screen()->availableGeometry().size();
    const int room = dialog.windowFlags().testFlag(Qt::FramelessWindowHint) ? 32 : 64;
    dialog.setFixedWidth(qMin(available.width()-32,qMax(440,Design::font(13).pixelSize()*33)));

    // Only the review scrolls. Both actions stay reachable on short screens.
    auto header = row(body,12);
    auto scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet("QScrollArea { background: transparent; border: none; }");
    Controls::useScrollBar(scroll);
    auto page = new QWidget;
    auto layout = new QVBoxLayout(page);
    layout->setContentsMargins(0,0,0,0);
    layout->setSpacing(12);
    layout->setAlignment(Qt::AlignTop);
    scroll->setWidget(page);
    page->setAutoFillBackground(false);
    body->addWidget(scroll,1);

    auto icon = new QLabel;
    icon->setFixedSize(44,44);
    Controls::setPicture(icon,Design::artwork(app,44,parent->devicePixelRatioF()));
    header->addWidget(icon);
    auto title = new QVBoxLayout;
    title->setSpacing(2);
    title->addWidget(wrapped(question,17,QFont::DemiBold));
    const auto subtitle = installing ? impact.scope : cache ? app.provider() + Koi::tr(" · Your account") : review.source;
    title->addWidget(wrapped(subtitle,12,QFont::Normal,true));
    header->addLayout(title,1);

    QCheckBox *cleanup = nullptr;
    if (cache) {
        layout->addWidget(wrapped(Koi::tr("Close the app first. Files inside these folders will be permanently deleted.")));
        auto box = panel(layout);
        box->addWidget(label(Koi::tr("Cache and temporary files"),13,QFont::DemiBold));
        auto size = label(bytes < 0 ? Koi::tr("Space estimate unavailable") :
            Koi::tr("Estimated space to free: %1").arg(QLocale().formattedDataSize(bytes,1,QLocale::DataSizeSIFormat)),13);
        size->setObjectName("cacheEstimate");
        box->addWidget(size);
        for (const auto &dir : *cache) box->addWidget(Controls::detailValue(dir));
        layout->addWidget(wrapped(Koi::tr("Your settings and saved app data will be kept."),12,QFont::Normal,true));
    } else if (removal) {
        if (removal->scope == RemovalReview::Scope::PackageOnly) {
            auto package = app.id;
            if (!app.version.isEmpty()) package += " · " + app.version;
            layout->addWidget(Controls::detailValue(package));
        } else {
            auto summary = new QVBoxLayout;
            summary->setSpacing(4);
            layout->addLayout(summary);
            summary->addWidget(label(app.scope == "user" ? Koi::tr("Remove from your account") : Koi::tr("Remove for all users"),13,QFont::DemiBold));
            summary->addWidget(Controls::detailValue(app.ref));
        }
        cleanup = removalOptions(layout,app,*removal);
    } else {
        const auto version = preview.version.isEmpty() ? app.version : preview.version;
        layout->addWidget(wrapped(version.isEmpty() ? Koi::tr("Version unavailable") :
            Koi::tr("Version %1").arg(version),13,QFont::DemiBold));
        if (!preview.warning.isEmpty()) layout->addWidget(wrapped(preview.warning));
        installImpact(layout,impact,preview.plan,app.source);
        if (app.source == Source::Flatpak && !app.isRuntime) {
            auto access = panel(layout);
            access->addWidget(label(preview.accessLevel(),14,QFont::DemiBold));
            permissions(access,preview);
        }
        review.technical = review.facts + review.technical;
    }
    QPushButton *toggle = nullptr;
    QWidget *details = nullptr;
    {
        if (!installing && !app.version.isEmpty()) review.technical.append({Koi::tr("Installed"),app.version});
        auto disclosure = new QVBoxLayout;
        disclosure->setSpacing(4);
        layout->addLayout(disclosure);
        disclosure->addWidget(rule());
        toggle = Controls::disclosure(Koi::tr("Technical details"));
        toggle->setObjectName("technicalDetails");
        disclosure->addWidget(toggle);
        details = technicalDetails(review,preview);
        disclosure->addWidget(details);
    }

    auto buttons = row(body,8);
    auto cancel = button(Koi::tr("Cancel"),"cancel");
    auto confirm = button(verb,removal || cache ? "remove" : "action");
    if (installing && app.source == Source::Flatpak && !app.isRuntime && preview.permissions.isEmpty())
        requireAccessConsent(layout,confirm);
    if (cleanup) QObject::connect(cleanup,&QCheckBox::toggled,confirm,[confirm](bool enabled) {
        confirm->setText(enabled ? Koi::tr("Remove and Clean Up") : Koi::tr("Remove"));
    });
    for (auto b : {cancel,confirm}) {
        b->setMinimumHeight(36);
        buttons->addWidget(b,1);
    }
    cancel->setDefault(true);
    // Enter still cancels. Show the button focus ring only after keyboard navigation.
    if (toggle) QWidget::setTabOrder(scroll,toggle);
    if (layout->isEmpty()) {
        scroll->hide();
        dialog.setFocusPolicy(Qt::StrongFocus);
        dialog.setFocus(Qt::OtherFocusReason);
    } else scroll->setFocus(Qt::OtherFocusReason);
    QObject::connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    QObject::connect(confirm,&QPushButton::clicked,&dialog,&QDialog::accept);

    auto fit = [&](bool expanded) {
        if (details) details->setVisible(expanded);
        layout->invalidate();
        const int width = dialog.width()-body->contentsMargins().left()-body->contentsMargins().right();
        const int height = layout->isEmpty() ? 0 : layout->heightForWidth(width) - scroll->minimumSizeHint().height();
        const int fixed = dialog.layout()->minimumSize().height()
            + qMax(0,header->heightForWidth(width)-header->minimumSize().height());
        dialog.setFixedHeight(qMin(available.height()-room,fixed + height));
        // Preserve the scroll position when expanding. Scrolling to the last
        // field here can cut the heading off the top of the download panel.
        if (dialog.isVisible()) {
            const auto bounds = parent->screen()->availableGeometry();
            if (dialog.geometry().bottom() > bounds.bottom()-16)
                dialog.move(dialog.x(),bounds.bottom()-dialog.height()-16);
        }
    };
    fit(false);
    if (toggle) QObject::connect(toggle,&QPushButton::toggled,&dialog,fit);
    if (dialog.exec() != QDialog::Accepted || !confirm->isEnabled()) return Decision::Cancel;
    return cleanup && cleanup->isChecked() ? Decision::ConfirmWithData : Decision::Confirm;
}
}

void requireAccessConsent(QVBoxLayout *layout, QPushButton *confirm) {
    auto consent = Controls::checkBox(Koi::tr("Install with unknown permissions"));
    consent->setObjectName("unknownPermissions");
    layout->addWidget(consent);
    confirm->setEnabled(false);
    QObject::connect(consent,&QCheckBox::toggled,confirm,&QPushButton::setEnabled);
}

QWidget *technicalDetails(const Store::PackageReview &review, const Store::Preview &p) {
    auto content = new QFrame;
    content->setObjectName("panel");
    Controls::usePanel(content);
    auto box = new QVBoxLayout(content);
    fields(box,review.technical);
    auto document = [&](const QString &title, const QString &caption, const QString &data) {
        if (data.isEmpty()) return;
        auto view = button(title,"text");
        box->addWidget(view);
        QObject::connect(view,&QPushButton::clicked,content,[content,caption,data] {
            messageDialog(content,caption,data);
        });
    };
    document(Koi::tr("View Current Permissions"),Koi::tr("Flatpak permissions including overrides"),p.effectiveAccess);
    document(Koi::tr("View Flatpak Manifest"),Koi::tr("Declared Flatpak permissions"),p.permissions);
    document(p.brew.architecture.isEmpty() ? Koi::tr("View Dependencies") : Koi::tr("Direct Dependencies"),
             Koi::tr("Declared dependencies"),p.dependencies.split(", ").join("\n"));
    document(Koi::tr("Build Dependencies"),Koi::tr("Build dependencies"),p.brew.buildDependencies.split(", ").join("\n"));
    return content;
}

void packageSummary(QVBoxLayout *body, const Store::App &app, const Store::Preview &p,
                    const Store::PackageReview &review) {
    if (!review.facts.isEmpty()) {
        auto facts = panel(body);
        facts->setObjectName("productFacts");
        fields(facts,review.facts);
    }
    if (p.brew.kegOnly)
        body->addWidget(wrapped(Koi::tr("Homebrew keeps this formula separate. Its commands may need to be added to PATH."),12));
    if (app.source == Store::Source::Flatpak && !app.isRuntime) {
        auto access = panel(body);
        access->addWidget(label(p.accessLevel(),14,QFont::DemiBold));
        access->addWidget(paragraph(Koi::tr("The manifest describes requested access. Overrides and portal grants can change actual access.")));
        permissions(access,p);
        if (!p.permissionChanges.isEmpty()) {
            access->addWidget(label(Koi::tr("Permission changes in this update"),13,QFont::DemiBold));
            access->addWidget(paragraph(p.permissionChanges,false));
        }
    }
}

bool cacheDialog(QWidget *parent, const Store::App &app, const QStringList &folders, qint64 bytes) {
    return app.installed && !folders.isEmpty() &&
           packageDialog(parent,app,{},nullptr,&folders,bytes) == Decision::Confirm;
}

bool installDialog(QWidget *parent, const Store::App &app, const Store::Preview &preview) {
    if (!preview.canInstall()) return false;
    return packageDialog(parent,app,preview,nullptr) == Decision::Confirm;
}

RemovalChoice removalDialog(QWidget *parent, const Store::App &app, const Store::RemovalReview &review) {
    const auto choice = packageDialog(parent,app,{},&review);
    if (choice == Decision::Cancel) return RemovalChoice::Cancel;
    return choice == Decision::ConfirmWithData ? RemovalChoice::RemoveAndTrash : RemovalChoice::Remove;
}
}
