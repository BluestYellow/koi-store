#include "i18n.h"
#include "window.h"
#include "sources.h"
#include "widgets.h"
#include "controls.h"
#include <QComboBox>
#include <QSettings>

using namespace Widgets;
using namespace Store;

void Window::manageSources() {
    if (loading) return;
    busy(Koi::tr("Reading software sources…"));
    async([] { return sources(); },[this](Sources available) {
        busy({});
        sourcesDialog(available);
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
    auto header = row(items);
    header->addWidget(label(Koi::tr("Preferred source"),14,QFont::DemiBold));
    auto preferred = Controls::picker();
    preferred->setObjectName("preferredSource");
    preferred->setAccessibleName(Koi::tr("Preferred source"));
    preferred->addItem(Koi::tr("Automatic"),QString());
    preferred->addItem(Koi::tr("Debian / APT"),"apt");
    header->addStretch();
    header->addWidget(preferred);
    items->addWidget(paragraph(Koi::tr("Installed copies and stable releases take priority. Choose a source for other matches.")));
    items->addWidget(label(Koi::tr("Flatpak"),15,QFont::DemiBold));
    for (const auto &error : available.errors) items->addWidget(paragraph(error));
    auto edit = [&](Remote remote,RemoteAction action,const QString &verb) {
        if (smoke || loading) return;
        const auto scope = remote.scope == "user" ? "your account" : "all users";
        const auto url = QUrl(remote.url).adjusted(QUrl::RemoveUserInfo|QUrl::RemoveQuery|QUrl::RemoveFragment).toDisplayString();
        QString review = remote.name + " for " + scope + "\n" + url;
        if (action == RemoteAction::Add) review += "\n\nThis source can provide software and updates. Only add sources you trust.";
        if (action == RemoteAction::Disable || action == RemoteAction::Remove)
            review += "\n\nApps from this source may stop receiving updates. Installed apps and their data will be kept.";
        if (!messageDialog(&dialog,verb + " source?",review,verb)) return;
        dialog.accept();
        busy(Koi::tr("Updating software sources…"),true);
        async([remote,action] { return editRemote(remote,action); },[this](Result result) {
            busy({});
            if (!result.ok) notice(Koi::tr("Could not update the source."),result.text);
            else reload(true,false,"Software sources updated.");
        });
    };
    for (const auto &remote : available.remotes) {
        const auto title = remote.name + (remote.scope == "user" ? "  ·  Current user" : "  ·  All users");
        if (!remote.disabled) preferred->addItem(title,remote.channel());
        auto box = panel(items);
        auto line = row(box);
        auto name = label(title,13,QFont::DemiBold);
        name->setWordWrap(true);
        line->addWidget(name,1);
        const QString verb = remote.disabled ? "Enable" : "Disable";
        auto toggle = button(verb,"secondary");
        auto remove = button(Koi::tr("Remove"),"remove");
        line->addWidget(toggle);
        line->addWidget(remove);
        connect(toggle,&QPushButton::clicked,&dialog,[&,remote,verb] {
            edit(remote,remote.disabled ? RemoteAction::Enable : RemoteAction::Disable,verb);
        });
        connect(remove,&QPushButton::clicked,&dialog,[&,remote] { edit(remote,RemoteAction::Remove,"Remove"); });
        box->addWidget(paragraph(QUrl(remote.url).adjusted(QUrl::RemoveUserInfo|QUrl::RemoveQuery|QUrl::RemoveFragment).toDisplayString()));
    }
    preferred->setCurrentIndex(qMax(0,preferred->findData(catalog.preferredChannel)));
    connect(preferred,&QComboBox::activated,&dialog,[this,preferred] {
        if (smoke) return;
        catalog.preferredChannel = preferred->currentData().toString();
        QSettings().setValue("preferredChannel",catalog.preferredChannel);
        render();
    });
    auto add = panel(items);
    auto top = row(add);
    top->addWidget(label(Koi::tr("Add a Flatpak source"),13,QFont::DemiBold),1);
    auto scope = Controls::picker();
    scope->addItems({Koi::tr("Current user"),Koi::tr("All users")});
    scope->setAccessibleName(Koi::tr("New source installation"));
    top->addWidget(scope);
    auto name = Controls::textField(add,Koi::tr("Remote name"),"flathub");
    auto url = Controls::textField(add,Koi::tr("HTTPS .flatpakrepo URL"),
                                   "https://dl.flathub.org/repo/flathub.flatpakrepo");
    name->setObjectName("remoteName");
    url->setObjectName("remoteUrl");
    auto addButton = button(Koi::tr("Add Source…"),"action");
    add->addWidget(addButton,0,Qt::AlignRight);
    connect(addButton,&QPushButton::clicked,&dialog,[&] {
        Remote target{scope->currentIndex() ? "system" : "user",name->text().trimmed(),url->text().trimmed()};
        if (sourceArgs(target,RemoteAction::Add).isEmpty()) {
            messageDialog(&dialog,Koi::tr("Invalid Source"),"Enter a name and an HTTPS URL ending in .flatpakrepo.");
            return;
        }
        edit(target,RemoteAction::Add,"Add");
    });
    items->addWidget(label(Koi::tr("Debian & APT"),15,QFont::DemiBold));
    items->addWidget(paragraph(Koi::tr("System repository configuration is read-only here.")));
    for (const auto &line : available.apt) items->addWidget(paragraph(line,false));
    if (available.apt.isEmpty()) items->addWidget(paragraph(Koi::tr("No APT sources found.")));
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
    dialog.setFixedWidth(qMin(560,width()-40));
    auto body = dialogBody(dialog,repo ? "Review Flatpak Source" : "Review Flatpak Installation");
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
    if (!file.origin.isEmpty()) lines << "Source  ·  " + file.origin;
    if (!file.runtimeRepo.isEmpty()) lines << "Runtime source  ·  " + file.runtimeRepo;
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
    buttons->addWidget(cancel,1);
    buttons->addWidget(apply,1);
    connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(apply,&QPushButton::clicked,&dialog,&QDialog::accept);
    if (dialog.exec() != QDialog::Accepted || loading) return;
    if (repo) file.name = name->text().trimmed();
    const QString target = scope->currentIndex() ? "system" : "user";
    if (flatpakFileArgs(file,target).isEmpty()) { notice(Koi::tr("Invalid source name or installation.")); return; }
    busy(repo ? "Adding source…" : "Installing " + file.name + "…",true);
    async([file,target] { return applyFlatpakFile(file,target); },[this,repo](Result result) {
        busy({});
        if (result.ok) reload(repo,false,repo ? "Source added." : "Flatpak installed.");
        else notice(Koi::tr("Flatpak could not apply the file."),result.text);
    });
}
