#include "i18n.h"
#include "window.h"
#include "controls.h"
#include "widgets.h"
#include <QApplication>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QScrollBar>

using namespace Widgets;
using namespace Store;

QString Window::description(const App &app) {
    if (app.source == Source::Flatpak)
        return app.provider() + "  ·  " + app.origin + (app.scope == "system" ? Koi::tr("  ·  All users") : Koi::tr("  ·  Current user")) +
               "  ·  " + app.ref.section('/',2);
    return app.provider() + (app.system ? Koi::tr("  ·  System app") : "");
}

static QString shortPath(QString path) {
    if (path.startsWith(QDir::homePath() + "/")) path.replace(0,QDir::homePath().size(),"~");
    return path;
}

void Window::clearSelection() {
    if (!pendingDiscoverKey.isEmpty()) {
        pendingDiscoverKey.clear();
        notice({});
    }
    ++generation;
    previews.clear();
    selected.reset();
    reviewed = {};
    details = {};
    imageIndex = 0;
    screenshot = {};
}

void Window::showApp(App app, Store::Deb local, bool remember) {
    if (app.lastKnownOnly) {
        notice(Koi::tr("Last known update. Check this source again before installing."));
        return;
    }
    if (remember) {
        rememberPage();
        scrollPosition = 0;
    }
    debounce.stop();
    clearSelection();
    resultKey.clear();
    selected = app;
    paths.clear();
    reviewed = std::move(local);
    inspecting = app.source != Source::File && app.source != Source::AppImage;
    details = reviewed.preview;
    if (!app.installed && inspecting) {
        details.version = app.version;
        if (app.listing) {
            details.downloadSize = app.listing->downloadSize;
            details.installedSize = app.listing->installedSize;
        }
    }
    render();
    if (app.installed && inspecting) inspectFolders(app);
    else if (inspecting) {
        async([app,brew=catalog.brew,offline=smoke && !qEnvironmentVariableIsSet("STORE_TEST_LIVE")] {
            auto info = Store::preview(app,brew,offline);
            if (app.source == Source::Apt) {
                info.plan = Store::debianPlan(app);
                if (!info.warning.isEmpty() && info.plan.blocked.isEmpty())
                    info.plan.blocked = Koi::tr("Refresh APT to confirm package details before installing.");
            }
            return info;
        },
              [this,serial=generation](Store::Preview info) {
            if (serial != generation) return;
            inspecting = false;
            details = std::move(info);
            render();
            loadImage();
        }, &previews);
    }
}

void Window::inspectFolders(const App &app) {
    async([app,brew=catalog.brew,offline=smoke && !qEnvironmentVariableIsSet("STORE_TEST_LIVE")] {
        auto info = Store::preview(app,brew,offline);
        if (!offline && app.source == Source::Apt && !app.next.isEmpty()) info.plan = debianPlan(app);
        return std::make_pair(app.isRuntime ? QList<Folder>{} : Store::folders(app,brew),std::move(info));
    },[this,serial=generation](auto result) {
        if (serial != generation || !selected) return;
        paths = std::move(result.first);
        details = std::move(result.second);
        inspecting = false;
        render();
        loadImage();
    });
}

void Window::detail(QVBoxLayout *body, const App &app) {
    auto heading = row(body,app.installed ? 10 : 18);
    auto logo = new QLabel;
    const int size = app.installed ? 68 : 84;
    logo->setFixedSize(size,size);
    Controls::setPicture(logo,Design::artwork(app,size,devicePixelRatioF()));
    connect(&Design::listings(),&Design::Listings::iconReady,logo,[this,logo,app,size](const QString &name) {
        if (app.icon == name) Controls::setPicture(logo,Design::artwork(app,size,devicePixelRatioF()));
    });
    heading->addWidget(logo);
    auto text = new QVBoxLayout;
    auto name = label(app.name,21,QFont::DemiBold);
    name->setWordWrap(true);
    text->setAlignment(Qt::AlignVCenter);
    text->setSpacing(5);
    if (app.installed && !app.next.isEmpty()) {
        auto title = row(text,10);
        title->addWidget(name,1);
        auto update = button(Koi::tr("Update"),"action");
        connect(update,&QPushButton::clicked,this,[this,app] { change(app,Action::Update); });
        title->addWidget(update);
        changeButton = update;
        syncAction();
    } else text->addWidget(name);
    const auto review = details.review(app,reviewed.digest);
    const auto summary = details.summary.isEmpty() ? Design::summary(app) : review.summary;
    if (!app.installed && !summary.isEmpty()) text->addWidget(paragraph(summary,false));
    text->addWidget(paragraph(review.source));
    heading->addLayout(text,1);
    const bool appImage = app.source == Source::AppImage;
    if (appImage && (!app.installed || !app.image)) return;
    const auto variants = catalog.alternatives(app);
    if (variants.size() > 1) {
        auto sources = row(body);
        auto prompt = label(Koi::tr("Source"),13,QFont::DemiBold);
        auto picker = Controls::picker();
        picker->setObjectName("sourcePicker");
        picker->setAccessibleName(Koi::tr("Source and installation"));
        picker->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        prompt->setBuddy(picker);
        sources->addWidget(prompt);
        sources->addStretch();
        sources->addWidget(picker);
        for (int index : variants) {
            const auto &other = catalog.apps.at(index);
            QString title = description(other);
            if (other.source == Source::Apt) title += "  ·  " + other.id;
            if (!other.arch.isEmpty()) title += "  ·  " + other.arch;
            if (!other.version.isEmpty()) title += "  ·  " + other.version;
            if (other.installed) title += Koi::tr("  ·  Installed");
            picker->addItem(title,other.key());
            if (other.key() == app.key()) picker->setCurrentIndex(picker->count()-1);
        }
        connect(picker,&QComboBox::activated,this,[this,picker,serial=generation](int row) {
            if (serial != generation || !selected) return;
            const int index = catalog.find(picker->itemData(row).toString());
            if (index >= 0 && selected->key() != catalog.apps.at(index).key()) showApp(catalog.apps.at(index));
        });
    }
    if (!app.installed) {
        auto get = button(Koi::tr("Install"),"action");
        changeButton = get;
        syncAction();
        get->setMinimumWidth(88);
        connect(get,&QPushButton::clicked,this,[this,app] { change(app,Action::Install,reviewed); });
        heading->addWidget(get);
        previewContent(body,app,review);
        return;
    }

    auto actions = row(text,6);
    actions->setObjectName("appActions");
    if (appImage || !app.desktop.isEmpty() || (app.source == Source::Flatpak && !app.isRuntime)) {
        auto open = button(Koi::tr("Open"),app.next.isEmpty() ? "action" : "secondary");
        open->setMinimumWidth(60);
        if (appImage) whenIdle(open,!app.image->currentMissing);
        connect(open,&QPushButton::clicked,this,[this,app] { launch(app); });
        actions->addWidget(open);
    }
    if (appImage) {
        imageDetail(body,actions,app,review);
        return;
    }
    if (app.next.isEmpty() && app.managed()) {
        auto check = button(Koi::tr("Check for Updates"),"secondary");
        whenIdle(check);
        connect(check,&QPushButton::clicked,this,[this] { reload(true,true); });
        actions->addWidget(check);
    }
    const bool canClean = !inspecting && std::any_of(paths.cbegin(),paths.cend(),[](const Folder &p) { return p.disposable; });
    auto clean = button(Koi::tr("Clear Cache"),"secondary");
    whenIdle(clean,canClean);
    clean->setToolTip(inspecting ? Koi::tr("Checking app folders…") : canClean ? Koi::tr("Clear private cache and temporary files") :
                      Koi::tr("No private cache or temporary folder was found."));
    connect(clean,&QPushButton::clicked,this,[this,app] { cleanup(app); });
    actions->addWidget(clean);
    auto remove = button(Koi::tr("Remove…"),"remove");
    whenIdle(remove,app.managed() && !app.protectedPackage);
    connect(remove,&QPushButton::clicked,this,[this,app] { change(app,Action::Remove); });
    actions->addWidget(remove);
    actions->addStretch();
    if (!summary.isEmpty()) body->addWidget(paragraph(summary,false));
    previewContent(body,app,review);
    if (app.protectedPackage) body->addWidget(paragraph(Koi::tr("This system package is protected from removal in the store.")));
    if (!app.managed()) body->addWidget(paragraph(Koi::tr("This launcher has no known package owner. Use its original installer to update or remove it.")));
    if (app.isRuntime) return;
    body->addSpacing(5);
    body->addWidget(label(Koi::tr("Storage and file access"),17,QFont::DemiBold));
    body->addWidget(paragraph(Koi::tr("Known folders and declared permissions. Apps may also write to other locations you choose.")));
    if (inspecting || paths.isEmpty()) {
        body->addWidget(paragraph(inspecting ? Koi::tr("Looking for folders…") : Koi::tr("No app-specific folders were found.")));
    } else {
        auto folders = panel(body);
        for (const auto &folder : std::as_const(paths)) {
            auto h = row(folders);
            auto key = label(Koi::tr(folder.label.toUtf8().constData()),13,QFont::DemiBold,true);
            key->setFixedWidth(136);
            key->setWordWrap(true);
            h->addWidget(key);
            auto value = paragraph(shortPath(folder.path),false);
            value->setMinimumWidth(0);
            value->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
            value->setToolTip(folder.path);
            h->addWidget(value,1);
            if (folder.path.startsWith('/') && folder.directory) {
                auto show = button(Koi::tr("Show"));
                show->setAccessibleName(Koi::tr("Show ") + folder.path);
                connect(show,&QPushButton::clicked,this,[this,path=folder.path] {
                    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path))) notice(Koi::tr("Could not open this folder."));
                });
                h->addWidget(show);
            }
        }
    }
    if (!canClean && !inspecting) body->addWidget(paragraph(Koi::tr("No private cache or temporary folder was identified for this app.")));
}
