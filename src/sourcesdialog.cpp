#include "i18n.h"
#include "window.h"
#include "sources.h"
#include "brewsetup.h"
#include "widgets.h"
#include "controls.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QSettings>

using namespace Widgets;
using namespace Store;

namespace {
const Remote flathub{"user","flathub","https://dl.flathub.org/repo/flathub.flatpakrepo"};

void commandStep(QVBoxLayout *body, const QString &title, const QString &command) {
    auto box = panel(body);
    auto header = row(box);
    header->addWidget(label(title,13,QFont::DemiBold),1);
    auto copy = button(Koi::tr("Copy Command"),"secondary");
    copy->setAccessibleName(Koi::tr("Copy command for %1").arg(title));
    header->addWidget(copy);
    box->addWidget(paragraph(command,false));
    QObject::connect(copy,&QPushButton::clicked,copy,[copy,command] {
        QApplication::clipboard()->setText(command);
        copy->setText(Koi::tr("Copied"));
        QTimer::singleShot(1800,copy,[copy] { copy->setText(Koi::tr("Copy Command")); });
    });
}
}

void Window::sourceSuggestions(QVBoxLayout *body) {
    const bool flatpak = !catalog.flatpaks;
    const bool brew = catalog.brew.isEmpty();
    if (!catalogLoaded || suggestionsDismissed || (!flatpak && !brew)) return;
    auto box = panel(body);
    auto heading = row(box);
    heading->addWidget(label(Koi::tr("More software sources"),14,QFont::DemiBold),1);
    auto dismiss = button(Koi::tr("Dismiss"),"text");
    heading->addWidget(dismiss);
    connect(dismiss,&QPushButton::clicked,this,[this] {
        suggestionsDismissed = true;
        if (!smoke) QSettings().setValue("sources/dismissed",true);
        render();
    });
    auto suggest = [&](Filter target, const QString &text, const QString &action) {
        auto line = row(box);
        line->addWidget(paragraph(text,false),1);
        auto setup = button(action,"secondary");
        line->addWidget(setup);
        connect(setup,&QPushButton::clicked,this,[this,target] { navigate(target); });
    };
    if (flatpak) {
        const bool setup = catalog.flatpakState == FlatpakState::NoSources || catalog.flatpakState == FlatpakState::Missing;
        suggest(Filter::Flatpak,setup ? Koi::tr("Browse desktop apps from Flathub or another Flatpak source.") :
            Koi::tr("No Flatpak apps were loaded. Check disabled or unavailable sources."),
            setup ? Koi::tr("Set Up Flatpak") : Koi::tr("Check Flatpak"));
    }
    if (brew) suggest(Filter::Brew,Koi::tr("Use Homebrew to install command-line tools and libraries."),
                      Koi::tr("Set Up Homebrew"));
}

void Window::setupHomebrew() {
    if (loading || !catalog.brew.isEmpty()) return;
    auto review = [this,serial=generation](BrewSetup plan) {
        busy({});
        if (generation != serial || section != Filter::Brew) return;
        if (!plan.error.isEmpty()) {
            messageDialog(this,Koi::tr("Could not prepare Homebrew"),plan.error);
            return;
        }
        QString details = Koi::tr("Koi will verify and run the official Homebrew installer for your account in %1. Your shell settings will stay unchanged.").arg(plan.prefix);
        if (plan.changes.isEmpty()) {
            details += "\n\n" + Koi::tr("All Debian prerequisites are installed.");
        } else {
            details += "\n\n" + Koi::tr("Debian changes apply to all users and may require authorization. They will remain if Homebrew setup fails.") +
                       "\n\n" + plan.changes.join('\n');
        }
        if (!messageDialog(this,Koi::tr("Install Homebrew?"),details,Koi::tr("Install")) ||
            smoke || loading || generation != serial) return;
        App tool;
        tool.source = Source::Brew;
        tool.id = tool.name = "Homebrew";
        perform(tool,QT_TRANSLATE_NOOP("Koi","Set Up Homebrew"),Koi::tr("Installing Homebrew…"),[this,plan] {
            return Store::installHomebrew(plan,[this](const Progress &event) {
                QMetaObject::invokeMethod(this,[this,event] { updateProgress(event); },Qt::QueuedConnection);
            });
        },[this](Result result) {
            if (!result.ok && isVisible())
                messageDialog(this,Koi::tr("Homebrew setup did not finish"),result.text);
            reload(false,false,result.ok ? Koi::tr("Homebrew installed.") : Koi::tr("Homebrew setup incomplete."));
        });
    };
#ifdef STORE_UI_TESTS
    if (smoke) {
        BrewSetup sample;
        sample.prefix = "/home/user/.linuxbrew";
        sample.changes = {"Install build-essential:amd64 12.12","Install g++:amd64 14.2.0"};
        review(sample);
        return;
    }
#endif
    busy(Koi::tr("Checking Homebrew prerequisites…"));
    async([data=catalog] { return prepareHomebrew(data); },review);
}

void Window::sourceSetup(QVBoxLayout *body) {
    if (!catalogLoaded) {
        body->addWidget(paragraph(Koi::tr("Checking software sources…")));
        return;
    }
    auto check = [&](const QString &text, bool refresh) {
        auto retry = button(text,"action");
        whenIdle(retry);
        connect(retry,&QPushButton::clicked,this,[this,refresh] { reload(refresh); });
        return retry;
    };
    if (section == Filter::Brew) {
        auto box = panel(body);
        if (!catalog.brew.isEmpty()) {
            box->addWidget(label(Koi::tr("Homebrew is installed"),17,QFont::DemiBold));
            const bool hasFormulae = std::any_of(catalog.apps.cbegin(),catalog.apps.cend(),
                [](const App &app) { return app.source == Source::Brew; });
            box->addWidget(paragraph(hasFormulae ? Koi::tr("Search Discover for a formula by name or description.") :
                Koi::tr("No formulae were loaded. Retry the inventory or update Homebrew above.")));
            box->addWidget(check(Koi::tr("Retry Inventory"),false),0,Qt::AlignRight);
            return;
        }
        box->addWidget(label(Koi::tr("Install Homebrew"),17,QFont::DemiBold));
        box->addWidget(paragraph(Koi::tr("Get command-line tools and libraries from Homebrew. Koi will install it in your home folder and load the catalog automatically."),false));
        box->addWidget(paragraph(Koi::tr("Review any required Debian packages before you install. Your desktop may ask for authorization. Some formulae may need to build from source in this location.")));
        auto actions = row(box);
        auto site = button(Koi::tr("Visit brew.sh"),"secondary");
        connect(site,&QPushButton::clicked,this,[this] {
            const QUrl url("https://brew.sh/");
            if (!QDesktopServices::openUrl(url)) messageDialog(this,Koi::tr("Open this address in your browser"),url.toString());
        });
        actions->addWidget(site);
        actions->addStretch();
        auto retry = button(Koi::tr("Check Again"),"secondary");
        whenIdle(retry);
        connect(retry,&QPushButton::clicked,this,[this] { reload(); });
        actions->addWidget(retry);
        auto install = button(Koi::tr("Install Homebrew…"),"action");
        whenIdle(install);
        connect(install,&QPushButton::clicked,this,&Window::setupHomebrew);
        actions->addWidget(install);
        return;
    }
    if (catalog.flatpakState == FlatpakState::Missing) {
        body->addWidget(label(Koi::tr("Set up Flatpak"),17,QFont::DemiBold));
        body->addWidget(paragraph(Koi::tr("Koi couldn’t find Flatpak. Run this command in a terminal, review the changes, then check again.")));
        commandStep(body,Koi::tr("Install Flatpak on Debian"),"sudo apt install flatpak");
        body->addWidget(check(Koi::tr("Check for Flatpak"),false),0,Qt::AlignRight);
        return;
    }
    const bool add = catalog.flatpakState == FlatpakState::NoSources;
    auto box = panel(body);
    QString title, info;
    if (add) {
        title = Koi::tr("Choose a Flatpak source");
        info = Koi::tr("Flatpak is installed. Add Flathub for your account to browse and update apps. For all users or a different source, open Software Sources.");
    } else if (catalog.flatpakState == FlatpakState::Disabled) {
        title = Koi::tr("Flatpak sources are disabled");
        info = Koi::tr("Open Software Sources and enable a source you trust to load its apps.");
    } else if (catalog.flatpakState == FlatpakState::Unavailable) {
        title = Koi::tr("Couldn’t read Flatpak sources");
        info = Koi::tr("Check your sources or try refreshing the catalog again.");
    } else {
        title = Koi::tr("No Flatpak apps found");
        info = Koi::tr("A Flatpak source is enabled. Connect to the internet and refresh to load available apps.");
    }
    box->addWidget(label(title,17,QFont::DemiBold));
    box->addWidget(paragraph(info,false));
    auto actions = row(box);
    auto manage = button(Koi::tr("Software Sources"),"secondary");
    whenIdle(manage);
    connect(manage,&QPushButton::clicked,this,&Window::manageSources);
    actions->addWidget(manage);
    actions->addStretch();
    if (add) {
        auto enable = button(Koi::tr("Add Flathub…"),"action");
        whenIdle(enable);
        connect(enable,&QPushButton::clicked,this,[this] { reviewSource(flathub,RemoteAction::Add,Koi::tr("Add")); });
        actions->addWidget(enable);
    } else if (catalog.flatpakState != FlatpakState::Disabled) {
        actions->addWidget(check(Koi::tr("Refresh Catalog"),true));
    }
}

void Window::manageSources() {
    if (loading) return;
    busy(Koi::tr("Reading software sources…"));
    async([] { return sources(); },[this](Sources available) {
        busy({});
        sourcesDialog(available);
    });
}

void Window::reviewSource(Remote remote, RemoteAction action, const QString &verb, QDialog *dialog) {
    if (loading) return;
    const auto scope = remote.scope == "user" ? Koi::tr("your account") : Koi::tr("all users");
    const auto url = QUrl(remote.url).adjusted(QUrl::RemoveUserInfo|QUrl::RemoveQuery|QUrl::RemoveFragment).toDisplayString();
    QString review = Koi::tr("%1 for %2").arg(remote.name,scope) + "\n" + url;
    if (action == RemoteAction::Add) review += Koi::tr("\n\nThis source can provide software and updates. Only add sources you trust.");
    if (action == RemoteAction::Disable || action == RemoteAction::Remove)
        review += Koi::tr("\n\nApps from this source may stop receiving updates. Installed apps and their data will be kept.");
    if (!messageDialog(dialog ? static_cast<QWidget *>(dialog) : this,Koi::tr("%1 source?").arg(verb),review,verb,action == RemoteAction::Remove)) return;
    if (smoke || loading) return;
    if (dialog) dialog->accept();
    App source;
    source.source = Source::Flatpak;
    source.scope = remote.scope;
    source.id = source.name = remote.name;
    const auto operation = action == RemoteAction::Add ? QT_TRANSLATE_NOOP("Koi","Add Source") :
        action == RemoteAction::Enable ? QT_TRANSLATE_NOOP("Koi","Enable Source") :
        action == RemoteAction::Disable ? QT_TRANSLATE_NOOP("Koi","Disable Source") : QT_TRANSLATE_NOOP("Koi","Remove Source");
    perform(source,operation,Koi::tr("Updating software sources…"),
            [remote,action] { return editRemote(remote,action); },[this](Result result) {
        if (!result.ok) notice(Koi::tr("Could not update the source."),result.text);
        else reload(true,false,Koi::tr("Software sources updated."));
    });
}

void Window::sourcesDialog(const Sources &available) {
    QDialog dialog(this);
    auto body = dialogBody(dialog,Koi::tr("Software Sources"));
    dialog.resize(qMin(680,width()-32),qMin(640,height()-32));
    auto area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    Controls::useScrollBar(area);
    auto sheet = new QWidget;
    sheet->setObjectName("sheet");
    auto items = new QVBoxLayout(sheet);
    items->setContentsMargins(6,4,6,4);
    items->setSpacing(12);
    area->setWidget(sheet);
    body->addWidget(area,1);
    auto preference = panel(items);
    auto header = row(preference);
    header->addWidget(label(Koi::tr("Preferred source"),14,QFont::DemiBold));
    auto preferred = Controls::picker();
    preferred->setObjectName("preferredSource");
    preferred->setAccessibleName(Koi::tr("Preferred source"));
    preferred->addItem(Koi::tr("Automatic"),QString());
    preferred->addItem(Koi::tr("Debian / APT"),"apt");
    header->addStretch();
    header->addWidget(preferred);
    preference->addWidget(paragraph(Koi::tr("Installed copies and stable releases take priority. Choose a source for other matches.")));
    auto sourceAction = [&](const QString &title, const QString &action, Filter target) {
        auto line = row(items);
        line->addWidget(label(title,15,QFont::DemiBold),1);
        if (action.isEmpty()) return;
        auto manage = button(action,"secondary");
        line->addWidget(manage);
        connect(manage,&QPushButton::clicked,&dialog,[this,&dialog,target] {
            dialog.accept();
            navigate(target);
        });
    };
    sourceAction(Koi::tr("Homebrew"),catalog.brew.isEmpty() ? Koi::tr("Set Up Homebrew") :
                 Koi::tr("Manage Homebrew"),Filter::Brew);
    items->addWidget(rule());
    sourceAction(Koi::tr("Flatpak"),catalog.flatpaks ? QString() : Koi::tr("Set Up Flatpak"),Filter::Flatpak);
    for (const auto &error : available.errors) items->addWidget(paragraph(error));
    for (const auto &remote : available.remotes) {
        const auto title = remote.name + (remote.scope == "user" ? Koi::tr("  ·  Current user") : Koi::tr("  ·  All users"));
        if (!remote.disabled) preferred->addItem(title,remote.channel());
        auto box = panel(items);
        auto line = row(box);
        auto name = label(title,13,QFont::DemiBold);
        name->setWordWrap(true);
        line->addWidget(name,1);
        const QString verb = remote.disabled ? Koi::tr("Enable") : Koi::tr("Disable");
        auto toggle = button(verb,"secondary");
        auto remove = button(Koi::tr("Remove"),"remove");
        line->addWidget(toggle);
        line->addWidget(remove);
        connect(toggle,&QPushButton::clicked,&dialog,[&,remote,verb] {
            reviewSource(remote,remote.disabled ? RemoteAction::Enable : RemoteAction::Disable,verb,&dialog);
        });
        connect(remove,&QPushButton::clicked,&dialog,[&,remote] { reviewSource(remote,RemoteAction::Remove,Koi::tr("Remove"),&dialog); });
        box->addWidget(paragraph(QUrl(remote.url).adjusted(QUrl::RemoveUserInfo|QUrl::RemoveQuery|QUrl::RemoveFragment).toDisplayString()));
    }
    preferred->setCurrentIndex(qMax(0,preferred->findData(catalog.preferredChannel)));
    connect(preferred,&QComboBox::activated,&dialog,[this,preferred] {
        if (smoke) return;
        catalog.preferredChannel = preferred->currentData().toString();
        QSettings().setValue("preferredChannel",catalog.preferredChannel);
        render();
    });
    auto expand = Controls::disclosure(Koi::tr("Add a Flatpak source"));
    expand->setObjectName("addSourceForm");
    items->addWidget(expand);
    auto add = panel(items);
    add->parentWidget()->hide();
    connect(expand,&QPushButton::toggled,add->parentWidget(),&QWidget::setVisible);
    auto top = row(add);
    top->addWidget(label(Koi::tr("Installation"),13,QFont::DemiBold),1);
    auto scope = Controls::picker();
    scope->addItems({Koi::tr("Current user"),Koi::tr("All users")});
    scope->setAccessibleName(Koi::tr("New source installation"));
    top->addWidget(scope);
    auto nameLabel = label(Koi::tr("Remote name"),12,QFont::Medium);
    add->addWidget(nameLabel);
    auto name = Controls::textField(add,Koi::tr("Remote name"),flathub.name);
    nameLabel->setBuddy(name);
    auto urlLabel = label(Koi::tr("HTTPS .flatpakrepo URL"),12,QFont::Medium);
    add->addWidget(urlLabel);
    auto url = Controls::textField(add,Koi::tr("HTTPS .flatpakrepo URL"),flathub.url);
    urlLabel->setBuddy(url);
    connect(expand,&QPushButton::toggled,&dialog,[area,name](bool open) {
        if (open) QTimer::singleShot(0,name,[area,name] { name->setFocus(); area->ensureWidgetVisible(name); });
    });
    name->setObjectName("remoteName");
    url->setObjectName("remoteUrl");
    auto addButton = button(Koi::tr("Add Source…"),"action");
    add->addWidget(addButton,0,Qt::AlignRight);
    connect(addButton,&QPushButton::clicked,&dialog,[&] {
        Remote target{scope->currentIndex() ? "system" : "user",name->text().trimmed(),url->text().trimmed()};
        if (sourceArgs(target,RemoteAction::Add).isEmpty()) {
            messageDialog(&dialog,Koi::tr("Invalid Source"),Koi::tr("Enter a name and an HTTPS URL ending in .flatpakrepo."));
            return;
        }
        reviewSource(target,RemoteAction::Add,Koi::tr("Add"),&dialog);
    });
    items->addWidget(rule());
    items->addWidget(label(Koi::tr("Debian & APT"),15,QFont::DemiBold));
    items->addWidget(paragraph(Koi::tr("System repository configuration is read-only here.")));
    for (const auto &line : available.apt) items->addWidget(paragraph(line,false));
    if (available.apt.isEmpty()) items->addWidget(paragraph(Koi::tr("No APT sources found.")));
    items->addWidget(rule());
    auto privacy = Controls::disclosure(Koi::tr("Online content and privacy"));
    privacy->setObjectName("privacyDisclosure");
    items->addWidget(privacy);
    auto preferences = panel(items);
    preferences->parentWidget()->hide();
    connect(privacy,&QPushButton::toggled,preferences->parentWidget(),&QWidget::setVisible);
    auto extras = Controls::checkBox(Koi::tr("Load optional online content"));
    extras->setObjectName("onlineExtras");
    extras->setChecked(onlineExtras());
    preferences->addWidget(extras);
    preferences->addWidget(paragraph(Koi::tr("Fetch ratings and reviews from GNOME and app details, icons and screenshots from Flathub and Debian. Turning this off keeps cached content. Package checks and downloads still use the network.")));
    connect(extras,&QCheckBox::toggled,&dialog,[this](bool enabled) {
        if (smoke) return;
        setOnlineExtras(enabled);
        QSettings().setValue("privacy/onlineExtras",enabled);
        Design::listings().clear();
        if (enabled) requestRatings(true);
        render();
    });
    items->addStretch();
    auto done = button(Koi::tr("Done"),"action");
    connect(done,&QPushButton::clicked,&dialog,&QDialog::accept);
    body->addWidget(done,0,Qt::AlignRight);
    dialog.exec();
}

void Window::reviewFlatpakFile(FlatpakFile file) {
    if (smoke || loading) return;
    if (!file.error.isEmpty()) { notice(Koi::tr("Could not open this file."),file.error); return; }
    const bool repo = file.kind == "flatpakrepo";
    QDialog dialog(this);
    dialog.setFixedWidth(dialogWidth(*this,560));
    auto body = dialogBody(dialog,repo ? Koi::tr("Review Flatpak Source") : Koi::tr("Review Flatpak Installation"));
    auto scope = Controls::picker();
    scope->addItems({Koi::tr("Current user"),Koi::tr("All users")});
    scope->setAccessibleName(Koi::tr("Installation"));
    auto installation = row(body);
    installation->addWidget(label(Koi::tr("Installation"),13,QFont::DemiBold));
    installation->addStretch();
    installation->addWidget(scope);
    QLineEdit *name = nullptr;
    if (repo) {
        body->addWidget(label(Koi::tr("Remote name"),13));
        name = Controls::textField(body,Koi::tr("Remote name"),file.name);
    }
    QStringList lines;
    if (!file.ref.isEmpty()) lines << file.ref;
    if (!file.origin.isEmpty()) lines << Koi::tr("Source  ·  ") + file.origin;
    if (!file.runtimeRepo.isEmpty()) lines << Koi::tr("Runtime source  ·  ") + file.runtimeRepo;
    if (!repo) {
        lines << file.preview.accessLevel();
        if (!file.preview.permissions.isEmpty()) lines << file.preview.permissions;
    }
    lines << "SHA-256  ·  " + file.digest;
    body->addWidget(Controls::document(lines.join("\n\n")));
    body->addWidget(paragraph(Koi::tr("Only proceed if you trust the publisher. This file can add software sources and signing keys. A checksum does not verify the publisher."),false));
    auto buttons = row(body);
    auto cancel = button(Koi::tr("Cancel"),"cancel");
    cancel->setDefault(true);
    cancel->setFocus();
    auto apply = button(repo ? Koi::tr("Add Source") : Koi::tr("Install"),"action");
    if (file.ref.startsWith("app/") && file.preview.permissions.isEmpty())
        requireAccessConsent(body,apply);
    buttons->addWidget(cancel,1);
    buttons->addWidget(apply,1);
    connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(apply,&QPushButton::clicked,&dialog,&QDialog::accept);
    if (dialog.exec() != QDialog::Accepted || !apply->isEnabled() || loading) return;
    if (repo) file.name = name->text().trimmed();
    const QString target = scope->currentIndex() ? "system" : "user";
    if (flatpakFileArgs(file,target).isEmpty()) { notice(Koi::tr("Invalid source name or installation.")); return; }
    App item;
    item.source = Source::Flatpak;
    item.id = item.name = file.name;
    item.ref = file.ref.section('/',1);
    item.arch = file.ref.section('/',2,2);
    item.scope = target;
    perform(item,repo ? QT_TRANSLATE_NOOP("Koi","Add Source") : QT_TRANSLATE_NOOP("Koi","Install Flatpak File"),
            repo ? Koi::tr("Adding source…") : Koi::tr("Installing %1…").arg(file.name),
            [file,target] { return applyFlatpakFile(file,target); },[this,repo](Result result) {
        if (result.ok) reload(repo,false,repo ? Koi::tr("Source added.") : Koi::tr("Flatpak installed."));
        else notice(Koi::tr("Flatpak could not apply the file."),result.text);
    });
}
