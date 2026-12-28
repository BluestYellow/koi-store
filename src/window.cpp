#include "i18n.h"
#include "window.h"
#include "chrome.h"
#include "removal.h"
#include "controls.h"
#include "widgets.h"
#include <QApplication>
#include <QAccessible>
#include <QClipboard>
#include <QCloseEvent>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QComboBox>
#include <QSettings>
#include <QDBusConnection>
#include <QDateTime>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPixmapCache>
#include <QProcess>
#include <QScrollBar>
#include <QShortcut>
#include <QStandardPaths>
#include <QUrl>

namespace Widgets {

QLabel *label(const QString &text, int pixels, int weight, bool muted) {
    auto l = new QLabel;
    l->setTextFormat(Qt::PlainText);
    l->setText(text);
    l->setFont(Design::font(pixels,weight));
    if (muted) l->setObjectName("muted");
    Controls::useLabel(l,muted);
    return l;
}

QPushButton *button(const QString &text, const QString &kind) {
    return Controls::button(text,kind);
}

QFrame *rule() {
    auto line = new QFrame;
    line->setObjectName("rule");
    line->setFixedHeight(1);
    return line;
}

QHBoxLayout *row(QVBoxLayout *layout, int gap) {
    auto h = new QHBoxLayout;
    h->setSpacing(gap);
    layout->addLayout(h);
    return h;
}

QVBoxLayout *panel(QVBoxLayout *body) {
    auto box = new QFrame;
    box->setObjectName("panel");
    Controls::usePanel(box);
    auto stack = new QVBoxLayout(box);
    stack->setContentsMargins(12,12,12,12);
    stack->setSpacing(9);
    body->addWidget(box);
    return stack;
}

QVBoxLayout *dialogBody(QDialog &dialog, const QString &title) {
    auto parent = dialog.parentWidget()->window();
    const bool integrated = parent->windowFlags().testFlag(Qt::FramelessWindowHint);
    dialog.setWindowTitle(title);
    dialog.setObjectName("storeDialog");
    dialog.setWindowFlag(Qt::FramelessWindowHint,integrated);
    if (auto main = qobject_cast<QMainWindow *>(parent))
        dialog.setStyleSheet(main->centralWidget()->styleSheet());
    auto outer = new QVBoxLayout(&dialog);
    outer->setContentsMargins(0,0,0,0);
    outer->setSpacing(0);
    if (integrated) {
        auto header = Chrome::titleRegion(true);
        header->setFixedHeight(42);
        auto row = new QHBoxLayout(header);
        row->setContentsMargins(5,0,12,0);
        auto close = Controls::headerButton(Controls::HeaderAction::Close);
        QObject::connect(close,&QPushButton::clicked,&dialog,&QDialog::reject);
        row->addWidget(close);
        auto caption = label(title,12,QFont::DemiBold);
        caption->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        row->addWidget(caption,1);
        outer->addWidget(header);
    }
    auto body = new QVBoxLayout;
    body->setContentsMargins(16,integrated ? 0 : 16,16,16);
    body->setSpacing(12);
    outer->addLayout(body,1);
    return body;
}

bool messageDialog(QWidget *parent, const QString &title, const QString &message, const QString &action) {
    QDialog dialog(parent->window());
    auto body = dialogBody(dialog,action.isEmpty() ? title : QApplication::applicationDisplayName());
    if (!action.isEmpty() && Controls::alert(dialog,body,title,message,action))
        return dialog.exec() == QDialog::Accepted;
    dialog.setFixedWidth(440);
    if (!action.isEmpty()) {
        auto heading = label(title,15,QFont::DemiBold);
        heading->setWordWrap(true);
        body->addWidget(heading);
    }
    body->addWidget(Controls::document(message));
    auto buttons = row(body);
    auto dismiss = button(action.isEmpty() ? Koi::tr("Done") : Koi::tr("Cancel"),"cancel");
    dismiss->setDefault(true);
    dismiss->setFocus();
    QObject::connect(dismiss,&QPushButton::clicked,&dialog,&QDialog::reject);
    buttons->addWidget(dismiss,1);
    if (!action.isEmpty()) {
        auto accept = button(action,action == "Remove" ? "remove" : "action");
        QObject::connect(accept,&QPushButton::clicked,&dialog,&QDialog::accept);
        buttons->addWidget(accept,1);
    }
    return dialog.exec() == QDialog::Accepted;
}

QLabel *paragraph(const QString &text, bool muted) {
    auto l = label(text,12,QFont::Normal,muted);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    Controls::useTextMenu(l);
    return l;
}

}

using namespace Widgets;
namespace {
using namespace Store;

QString titleFor(Filter section) {
    switch (section) {
    case Filter::Installed: case Filter::System: case Filter::Packages: return Koi::tr("Installed");
    case Filter::AllApps: return Koi::tr("All Apps");
    case Filter::Updates: return Koi::tr("Updates");
    case Filter::Flatpak: return Koi::tr("Flatpak");
    case Filter::Debian: return Koi::tr("Debian & APT");
    case Filter::Brew: return Koi::tr("Homebrew");
    default: return Koi::tr("Discover");
    }
}

bool installedSection(Filter section) {
    return section == Filter::Installed || section == Filter::System || section == Filter::Packages;
}

QString description(const App &app) {
    if (app.source == Source::Flatpak)
        return app.provider() + "  ·  " + app.origin + (app.scope == "system" ? "  ·  All users" : "  ·  Current user") +
               "  ·  " + app.ref.section('/',2);
    return app.provider() + (app.system ? "  ·  System app" : "");
}

QString shortPath(QString path) {
    if (path.startsWith(QDir::homePath() + "/")) path.replace(0,QDir::homePath().size(),"~");
    return path;
}
}

Window::Window(bool test, const QString &deb, const QString &appId)
    : smoke(test), integrated(Chrome::supported(test)) {
    if (!deb.isEmpty() || !appId.isEmpty()) requests.append({deb,appId});
    if (integrated) setWindowFlag(Qt::FramelessWindowHint);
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
    debounce.setInterval(150);
    connect(&debounce, &QTimer::timeout, this, &Window::render);
    new QShortcut(QKeySequence("Ctrl+J"), this, [this] { activityDialog(); });
    new QShortcut(QKeySequence::Find, this, [this] { search->setFocus(); search->selectAll(); });
    new QShortcut(QKeySequence::Back, this, [this] { back(); });
    new QShortcut(QKeySequence::Forward, this, [this] { forward(); });
    new QShortcut(QKeySequence::Refresh, this, [this] { reload(true,section == Filter::Updates); });
    new QShortcut(QKeySequence::Open, this, [this] { installFile({}); });
    new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] {
        if (selected || section == Filter::AllApps) back();
        else if (!query.isEmpty()) search->clear();
    });
    if (!smoke) {
        setOnlineExtras(QSettings().value("privacy/onlineExtras",true).toBool());
        suggestionsDismissed = QSettings().value("sources/dismissed",false).toBool();
        logFile = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/activity.json";
        async([path=logFile] { return ActivityLog::load(path); },[this](ActivityLog saved) {
            if (log.records.isEmpty()) log = std::move(saved);
        });
        auto bus = QDBusConnection::sessionBus();
        for (const auto &signal : {"darkModeChanged","accentColorChanged","systemFontChanged","systemFontPointSizeChanged","iconThemeChanged","coloredWindowControlsChanged"})
            bus.connect("org.cutefish.Services", "/org/cutefish/Services/Appearance",
                        "org.cutefish.Services.Appearance", signal, this, SLOT(updateTheme()));
    }
    configureMonitor();
    updateTheme();
    container->setFocus(Qt::OtherFocusReason);
    reload();
}

void Window::updateTheme() {
    const bool searching = search && search->hasFocus();
    if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
    theme = Design::appearance(darkPreview,smoke);
    QPixmapCache::clear();
    build();
    render();
    if (searching) search->setFocus();
    else container->setFocus();
}

void Window::build() {
    if (centralWidget()) takeCentralWidget()->deleteLater();
    auto root = new QWidget;
    root->setObjectName("root");
    setCentralWidget(root);
    auto columns = new QHBoxLayout(root);
    columns->setContentsMargins(0,0,0,0);
    columns->setSpacing(0);
    auto rail = new QWidget;
    rail->setObjectName("rail");
    rail->setFixedWidth(sidebarWidth);
    columns->addWidget(rail);
    auto railLayout = new QVBoxLayout(rail);
    railLayout->setContentsMargins(0,0,0,0);
    railLayout->setSpacing(0);
    if (integrated) railLayout->addWidget(Chrome::controls(theme.dark,theme.coloredControls));
    auto side = new QVBoxLayout;
    side->setObjectName("sidebarContent");
    railLayout->addLayout(side,1);
    side->setContentsMargins(9,integrated ? 10 : 14,10,12);
    side->setSpacing(3);
    search = Controls::search(side,query);
    side->addSpacing(9);
    connect(search,&QLineEdit::textChanged,this,[this](const QString &text) {
        if (query == text) return;
        if (selected || query.isEmpty()) rememberPage();
        else future.clear();
        clearSelection();
        query = text;
        searchGroup = -1;
        scrollPosition = 0;
        if (section == Filter::Updates) section = Filter::Discover;
        debounce.start();
    });
    connect(search,&QLineEdit::returnPressed,this,[this] {
        debounce.stop();
        render();
        if (list && model->rowCount()) { list->setFocus(); list->setCurrentIndex(model->index(0)); }
    });
    auto sidebarButton = [&](const QString &title, const QString &icon) {
        auto b = Controls::sidebar(title,icon);
        // A click should also dismiss any previous keyboard focus ring.
        connect(b,&QPushButton::pressed,this,[this] {
            if (QApplication::mouseButtons() & Qt::LeftButton) container->setFocus(Qt::MouseFocusReason);
        });
        side->addWidget(b);
        return b;
    };
    installedTabs = nullptr;
    navigation.clear();
    auto nav = [&](Filter filter, const QString &icon) {
        auto b = sidebarButton(titleFor(filter),icon);
        b->setCheckable(true);
        navigation.append({filter,b});
        connect(b,&QPushButton::clicked,this,[this,filter] { navigate(filter); });
    };
    nav(Filter::Discover,"discover");
    nav(Filter::Installed,"installed");
    nav(Filter::Updates,"updates");
    auto timeline = sidebarButton(Koi::tr("Activity"),"activity");
    timeline->setToolTip(Koi::tr("Activity (Ctrl+J)"));
    connect(timeline,&QPushButton::clicked,this,&Window::activityDialog);
    side->addSpacing(19);
    side->addWidget(label(Koi::tr("  Sources"),12,QFont::DemiBold,true));
    side->addSpacing(4);
    nav(Filter::Flatpak,"flatpak");
    nav(Filter::Debian,"debian");
    nav(Filter::Brew,"brew");
    side->addStretch();
    auto manage = sidebarButton(Koi::tr("Software Sources"),"sources");
    whenIdle(manage);
    connect(manage,&QPushButton::clicked,this,&Window::manageSources);
    side->addWidget(rule());
    side->addSpacing(8);
    auto open = sidebarButton(Koi::tr("Open Package"),"open");
    whenIdle(open);
    connect(open,&QPushButton::clicked,this,[this] { installFile({}); });
    nextRequest = sidebarButton({},"open");
    connect(nextRequest,&QPushButton::clicked,this,&Window::openNextRequest);
    syncRequests();
    auto about = sidebarButton(Koi::tr("About"),"about");
    connect(about,&QPushButton::clicked,this,&Window::aboutDialog);
    auto main = new QVBoxLayout;
    columns->addLayout(main,1);
    main->setContentsMargins(0,0,0,0);
    main->setSpacing(0);
    container = new QWidget;
    container->setObjectName("page");
    layout = new QVBoxLayout(container);
    layout->setContentsMargins(15,integrated ? 0 : 8,12,8);
    layout->setSpacing(6);
    main->addWidget(container,1);
    buildFooter(main);
    root->setStyleSheet(Design::style(theme));
    Chrome::addSidebarDivider(rail,[this](int width) {
        sidebarWidth = width;
    });
    if (integrated) Chrome::addResizeGrips(root);
}

void Window::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::BackButton) back();
    else if (event->button() == Qt::ForwardButton) forward();
    else QMainWindow::mousePressEvent(event);
}

Window::Page Window::currentPage() const {
    return {section,query,selected ? selected->key() : QString(),collection,
            scrollArea ? scrollArea->verticalScrollBar()->value() : scrollPosition,reviewed,order,searchGroup};
}

void Window::rememberPage() {
    // Keep at most one previous staged file. A new review must never reopen
    // a different file at the same path or retain an unbounded set of copies.
    if (reviewed.staging) past.removeIf([](const Page &page) { return bool(page.local.staging); });
    if (past.size() >= 64) past.removeFirst();
    past.append(currentPage());
    future.clear();
}

void Window::navigate(Filter next, const QString &topic) {
    debounce.stop();
    if (selected || next != section || !query.isEmpty() || collection != topic) rememberPage();
    collection = topic;
    searchGroup = -1;
    order = Store::Order::Default;
    clearSelection();
    scrollPosition = 0;
    section = next;
    query.clear();
    search->clear();
    render();
}

void Window::travel(QList<Page> &from, QList<Page> &to) {
    if (from.isEmpty()) return;
    debounce.stop();
    to.append(currentPage());
    const auto page = from.takeLast();
    section = page.section;
    collection = page.collection;
    order = page.order;
    searchGroup = page.searchGroup;
    query = page.query;
    scrollPosition = page.scroll;
    search->setText(query);
    // Re-resolve the complete identity after a refresh. Never substitute an
    // app from another installation, remote, architecture or branch.
    if (!page.key.isEmpty()) {
        if (page.local.staging) return showApp(page.local.app,page.local,false);
        const int index = catalog.find(page.key);
        if (index >= 0) return showApp(catalog.apps.at(index),{},false);
        notice(Koi::tr("This package is no longer in the catalog."));
    }
    clearSelection();
    render();
    if (list) list->setFocus();
}

void Window::back() { travel(past,future); }
void Window::forward() { travel(future,past); }

void Window::restoreScroll(QAbstractScrollArea *area) {
    Controls::useScrollBar(area);
    scrollArea = area;
    QTimer::singleShot(0,area,[area,value=scrollPosition] {
        area->verticalScrollBar()->setValue(value);
    });
}

void Window::loadVisibleListings() {
    if (!isVisible()) return;
    auto request = [this](const App &app) {
        if (!app.flathub || fetching.contains(app.id) || Design::listings().contains(app.id) ||
            fetching.size() >= listingWorkers.maxThreadCount()) return;
        const auto id = app.id;
        fetching.insert(id);
        const bool offline = !onlineExtras() || (smoke && !qEnvironmentVariableIsSet("STORE_TEST_LIVE"));
        async([id,offline] { return Store::loadFlathubListing(id,offline); },
              [this,id](Store::FlathubListing data) {
            fetching.remove(id);
            Design::listings().insert(id,std::move(data));
            if (selected && selected->flathub && selected->id == id) {
                if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
                render();
            }
            // Recheck the current viewport instead of queuing rows scrolled out of view.
            if (!listingDelay.isActive()) loadVisibleListings();
        }, &listingWorkers);
    };
    if (selected) request(*selected);
    else if (list && model) {
        const int offset = list->verticalScrollBar()->value();
        const int last = (offset + list->viewport()->height() - 1) / Design::rowHeight();
        for (int i = offset / Design::rowHeight(); i <= last && i < model->rowCount(); ++i)
            request(model->app(i));
    } else if (section == Filter::Discover && query.trimmed().isEmpty() && ratings) {
        for (const auto &pick : std::as_const(picks.local)) request(catalog.apps.at(pick.index));
        for (const auto &pick : std::as_const(picks.top)) request(catalog.apps.at(pick.index));
        for (const auto &pick : std::as_const(picks.creative)) request(catalog.apps.at(pick.index));
        for (const auto &pick : std::as_const(picks.work)) request(catalog.apps.at(pick.index));
        for (const auto &pick : std::as_const(picks.daily)) request(catalog.apps.at(pick.index));
    }
}

// A layout does not own its widgets. Retire controls in nested filter
// and update rows too, so they cannot cover the next page's header.
static void clearPageLayout(QLayout *layout) {
    while (auto item = layout->takeAt(0)) {
        if (auto child = item->layout()) clearPageLayout(child);
        if (auto widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
}

void Window::render() {
    changeButton = nullptr;
    dailyRotation.stop();
    picks = {};
    listingDelay.start();
    scrollArea = nullptr;
    const bool showTabs = !selected && installedSection(section) && !catalog.apps.isEmpty();
    if (installedTabs) {
        layout->removeWidget(installedTabs);
        installedTabs->setVisible(showTabs);
    }
    if (container->isAncestorOf(focusWidget()) &&
        !(showTabs && installedTabs && installedTabs->isAncestorOf(focusWidget())))
        container->setFocus();
    list = nullptr;
    model = nullptr;
    clearPageLayout(layout);
    for (auto &[filter,b] : navigation)
        b->setChecked(section == filter || (section == Filter::AllApps && filter == Filter::Discover) || (filter == Filter::Installed && installedSection(section)));
    auto header = Chrome::titleRegion(integrated);
    header->setObjectName("pageHeader");
    auto bar = new QHBoxLayout(header);
    const bool updates = !selected && section == Filter::Updates;
    bar->setContentsMargins(0,0,updates ? 6 : 0,0);
    // Keep a 12 px inset above the 32 px action. Center both groups on
    // the same axis without moving the search field or the sidebar rows.
    header->setFixedHeight(updates ? 56 : 40);
    if (integrated) {
        const int offset = updates ? 8 : 0;
        auto caption = centralWidget()->findChild<QWidget *>("caption");
        caption->layout()->setContentsMargins(3,offset,0,0);
        auto side = centralWidget()->findChild<QVBoxLayout *>("sidebarContent");
        side->setContentsMargins(9,10-offset,10,12);
    }
    layout->addWidget(header);
    const bool home = section == Filter::Discover && query.trimmed().isEmpty();
    bar->setSpacing(13);
    auto history = Controls::arrows(Koi::tr("Back"),Koi::tr("Forward"),!past.isEmpty(),!future.isEmpty(),
                                    [this] { back(); },[this] { forward(); });
    history->setObjectName("history");
    bar->addWidget(history);
    auto title = label(section == Filter::Discover && !home ? Koi::tr("Search") : titleFor(section),12);
    bar->addWidget(title);
    bar->addStretch();
    if (updates) {
        const auto pending = catalog.pendingUpdates();
        if (!pending.isEmpty()) {
            auto review = button(Koi::tr("Update All…"),"secondary");
            whenIdle(review);
            review->setAccessibleName(Koi::tr("Review and select updates"));
            connect(review,&QPushButton::clicked,this,[this,pending] {
                if (loading || smoke) return;
                busy(Koi::tr("Comparing update permissions…"));
                async([pending] {
                    auto items = pending;
                    for (auto &item : items) {
                        if (item.source == Source::Apt) item.approvedPlan = debianPlan(item);
                        else reviewFlatpakAccess(item);
                    }
                    return items;
                },[this](QList<App> items) {
                    busy({});
                    QList<Job> jobs;
                    for (const auto &app : reviewUpdates(items)) jobs.emplaceBack(app,Action::Update);
                    if (!jobs.isEmpty()) enqueue(jobs);
                });
            });
            bar->addWidget(review);
        }
        auto check = button(Koi::tr("Check for Updates"),"action");
        whenIdle(check);
        check->setAccessibleName(Koi::tr("Check for Updates"));
        connect(check,&QPushButton::clicked,this,[this] { reload(true,true); });
        bar->addWidget(check);
    } else if (!selected) {
        if (section == Filter::Brew && !catalog.brew.isEmpty()) {
            auto update = button(Koi::tr("Update Homebrew…"),"secondary");
            whenIdle(update);
            connect(update,&QPushButton::clicked,this,[this] {
                if (loading || smoke || !messageDialog(this,Koi::tr("Update Homebrew?"),
                    Koi::tr("This updates Homebrew itself and its formula catalog. Installed formulae are reviewed separately."),
                    Koi::tr("Update")) || loading) return;
                App tool;
                tool.source = Source::Brew;
                tool.id = tool.name = "Homebrew";
                perform(tool,"Update Homebrew",Koi::tr("Updating Homebrew…"),
                        [brew=catalog.brew] { return run(brew,{"update"},-1); },[this](Result result) {
                    if (result.ok) reload(false,false,Koi::tr("Homebrew updated. Check for formula updates in Updates."));
                    else notice(Koi::tr("Homebrew update failed."),result.text);
                });
            });
            bar->addWidget(update);
        }
        auto refresh = Controls::headerButton(Controls::HeaderAction::Refresh);
        whenIdle(refresh);
        connect(refresh,&QPushButton::clicked,this,[this] { reload(true); });
        bar->addWidget(refresh);
    }
    const bool setup = catalogLoaded && ((section == Filter::Brew &&
                       (catalog.brew.isEmpty() || std::none_of(catalog.apps.cbegin(),catalog.apps.cend(),
                        [](const App &app) { return app.source == Source::Brew; }))) ||
                       (section == Filter::Flatpak && !catalog.flatpaks));
    if (!selected && ((!catalogLoaded && catalog.apps.isEmpty()) || (catalog.apps.isEmpty() && !home && !setup))) {
        auto empty = paragraph(loading || catalog.warnings.isEmpty() ? Koi::tr("Reading local catalogs…") : Koi::tr("No catalog is available. Refresh to retry."));
        empty->setAlignment(Qt::AlignCenter);
        layout->addWidget(empty,1);
        return;
    }
    if (selected || home || setup) {
        auto area = new QScrollArea;
        area->setWidgetResizable(true);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto sheet = new QWidget;
        sheet->setObjectName("sheet");
        auto body = new QVBoxLayout(sheet);
        body->setContentsMargins(0,5,8,22);
        body->setSpacing(12);
        if (selected) detail(body,*selected);
        else if (setup) sourceSetup(body);
        else discover(body);
        body->addStretch();
        area->setWidget(sheet);
        layout->addWidget(area,1);
        restoreScroll(area);
        return;
    }
    if (updates) {
        auto options = row(layout);
        options->addWidget(paragraph(lastCheck.isValid() ? Koi::tr("Last checked  ·  ") + lastCheck.toString("MMM d, yyyy h:mm AP")
                                                      : "No complete check yet"),1);
        auto settings = button(autoMode ? Koi::tr("Automatic Updates…") : Koi::tr("Update Preferences…"),"text");
        connect(settings,&QPushButton::clicked,this,&Window::updateOptions);
        options->addWidget(settings);
        if (restartNeeded) layout->addWidget(paragraph(Koi::tr("Restart your computer to finish applying updates."),false));
    }
    if (installedSection(section)) {
        constexpr std::array filters{Filter::Installed,Filter::System,Filter::Packages};
        const int current = std::find(filters.begin(),filters.end(),section) - filters.begin();
        if (!installedTabs) {
            installedTabs = Controls::tabs({Koi::tr("Apps"),Koi::tr("System Apps"),Koi::tr("All Packages")},
                                           [this,filters](int i) { navigate(filters[i]); });
        }
        Controls::selectTab(installedTabs,current);
        layout->addWidget(installedTabs,0,Qt::AlignHCenter);
    }
    if (section == Filter::AllApps) {
        auto filters = row(layout);
        auto picker = Controls::picker();
        picker->setObjectName("catalogFilter");
        picker->addItem(Koi::tr("All Apps"));
        for (const auto &key : Store::collections())
            picker->addItem(Koi::tr(key.toUtf8().constData()),key);
        picker->setCurrentIndex(collection.isEmpty() ? 0 : picker->findData(collection));
        picker->setAccessibleName(Koi::tr("Browse by category or collection"));
        connect(picker,&QComboBox::activated,this,[this,picker](int i) {
            rememberPage();
            order = Store::Order::Default;
            collection = i ? picker->itemData(i).toString() : QString();
            scrollPosition = 0;
            render();
        });
        filters->addWidget(picker);
        if (order == Store::Order::Default && collection == "Popular Apps") filters->addWidget(paragraph(Koi::tr("Ranked by number of ratings")));
        if (order == Store::Order::Default && collection == "Recently Updated") filters->addWidget(paragraph(Koi::tr("By latest known update")));
        if (order == Store::Order::Default && collection == "New Releases") filters->addWidget(paragraph(Koi::tr("Published in the last 90 days")));
        filters->addStretch();
        auto sort = Controls::picker();
        sort->setObjectName("sortOrder");
        sort->setAccessibleName(Koi::tr("Sort apps"));
        sort->addItems({collection.isEmpty() ? Koi::tr("Qt 6 first") : Koi::tr("Collection order"),Koi::tr("Name A–Z"),Koi::tr("Most ratings"),Koi::tr("Latest release")});
        sort->setCurrentIndex(int(order));
        connect(sort,&QComboBox::activated,this,[this](int index) {
            rememberPage();
            order = Store::Order(index);
            scrollPosition = 0;
            render();
        });
        filters->addWidget(sort);
    }
    const static Ratings emptyRatings;
    auto indices = section == Filter::AllApps
        ? Store::browse(catalog,ratings ? *ratings : emptyRatings,collection,query,QDate::currentDate())
        : catalog.search(section,query);
    if (section == Filter::AllApps) orderApps(indices,catalog,ratings ? *ratings : emptyRatings,order);
    if (!query.trimmed().isEmpty() && (section == Filter::Discover || section == Filter::Debian)) {
        auto [apps,tools] = catalog.groupResults(indices);
        if (!apps.isEmpty() && !tools.isEmpty()) {
            const auto &first = catalog.apps.at(indices.first());
            const bool exactTool = !first.graphical && !first.id.compare(query.trimmed(),Qt::CaseInsensitive);
            const int group = searchGroup < 0 ? int(exactTool) : searchGroup;
            auto tabs = Controls::tabs({Koi::tr("Apps (%1)").arg(apps.size()),
                                        Koi::tr("Tools and libraries (%1)").arg(tools.size())},[this](int i) {
                searchGroup = i;
                scrollPosition = 0;
                render();
            });
            Controls::selectTab(tabs,group);
            layout->addWidget(tabs,0,Qt::AlignHCenter);
            indices = group ? std::move(tools) : std::move(apps);
        }
    }
    if (indices.isEmpty()) {
        auto empty = new QWidget;
        auto center = new QVBoxLayout(empty);
        center->addStretch();
        QString heading = "No matches", info = "Try another name or search in Discover.";
        if (section == Filter::Brew && query.trimmed().isEmpty()) {
            heading = Koi::tr("No Homebrew formulae available");
            info = Koi::tr("Koi found Homebrew but couldn’t load any formulae. Check your internet connection and refresh the catalog.");
        } else if (section == Filter::Updates) {
            heading = checked ? "No updates available" : "Check for updates";
            info = checked ? "Your package managers reported no available updates." :
                             "Refresh Flatpak, APT, and available Homebrew sources to check installed software.";
        }
        center->addWidget(label(heading,17,QFont::DemiBold),0,Qt::AlignCenter);
        auto msg = paragraph(info);
        msg->setAlignment(Qt::AlignCenter);
        center->addWidget(msg);
        center->addStretch();
        layout->addWidget(empty,1);
        return;
    }
    const auto count = QLocale().toString(indices.size());
    const auto sortHint = installedSection(section) ? Koi::tr("  ·  Name A–Z") : QString();
    layout->addWidget(label(count + (indices.size()==1 ? " result" : " results") + sortHint,12,QFont::Normal,true));
    list = new QListView;
    list->setAccessibleName(titleFor(section));
    model = new Design::Model(list);
    model->reset(&catalog,std::move(indices));
    list->setModel(model);
    Controls::useList(list);
    list->setUniformItemSizes(true);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setMouseTracking(true);
    layout->addWidget(list,1);
    connect(list,&QListView::clicked,this,[this](QModelIndex i) { if (model) showApp(model->app(i.row())); });
    new QShortcut(QKeySequence(Qt::Key_Return), list, [this] {
        if (list && list->currentIndex().isValid()) showApp(model->app(list->currentIndex().row()));
    },Qt::WidgetShortcut);
    auto scroll = list->verticalScrollBar();
    connect(scroll,&QScrollBar::valueChanged,&listingDelay,qOverload<>(&QTimer::start));
    connect(scroll,&QScrollBar::rangeChanged,&listingDelay,qOverload<>(&QTimer::start));
    restoreScroll(list);
}

void Window::requestRatings(bool refresh) {
    if (loadingRatings || !isVisible()) return;
    loadingRatings = true;
    async([refresh,offline=smoke || !onlineExtras()] { return Store::loadRatings(refresh,offline); },
          [this](Store::Ratings data) {
        loadingRatings = false;
        if (!data.isEmpty() || !ratings) ratings = std::move(data);
        if (selected && !selected->componentId().isEmpty() && !inspecting) {
            if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
            render();
        } else if (!selected && ((section == Filter::Discover && query.trimmed().isEmpty()) ||
            (section == Filter::AllApps && (collection == "Popular Apps" || order == Store::Order::Ratings)))) {
            if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
            render();
        }
    });
}

void Window::discover(QVBoxLayout *body) {
    using Store::DiscoverPicks;
    const auto now = QDateTime::currentDateTime();
    dailyRotation.start(now.msecsTo(now.date().addDays(1).startOfDay()));
    if (!ratings) requestRatings(false);
    static const Ratings empty;
    picks = Store::discoverApps(catalog,ratings ? *ratings : empty,now.date());
    sourceSuggestions(body);
    auto browseRow = row(body,8);
    auto categories = Controls::picker();
    categories->setObjectName("categories");
    categories->setAccessibleName(Koi::tr("Browse apps"));
    categories->addItem(Koi::tr("Browse Categories"));
    for (const auto &key : Store::collections().mid(4))
        categories->addItem(Koi::tr(key.toUtf8().constData()),key);
    connect(categories,&QComboBox::activated,this,[this,categories](int i) {
        if (i) navigate(Filter::AllApps,categories->itemData(i).toString());
    });
    browseRow->addWidget(categories);
    browseRow->addStretch();
    auto featured = new QGridLayout;
    featured->setSpacing(8);
    panel(body)->addLayout(featured);
    const QStringList captions{Koi::tr("Apps for this desktop"),Koi::tr("Most community ratings"),
                               Koi::tr("Latest known updates"),Koi::tr("Releases in the last 90 days")};
    const auto names = Store::collections();
    for (int i = 0; i < 4; ++i) {
        const auto title = names.at(i);
        auto choice = Controls::collectionRow(Koi::tr(title.toUtf8().constData()),captions.at(i),i);
        connect(choice,&QPushButton::clicked,this,[this,title] { navigate(Filter::AllApps,title); });
        featured->addWidget(choice,i/2,i%2);
    }
    if (picks.local.isEmpty() && picks.top.isEmpty() && picks.daily.isEmpty() &&
        picks.creative.isEmpty() && picks.work.isEmpty())
        body->addWidget(paragraph(Koi::tr("No apps to display yet. Check Software Sources or refresh the catalog.")));
    auto collection = [&](const QString &title, int votesNeeded, const QList<Store::RatedApp> &apps) {
        if (apps.isEmpty()) return;
        auto heading = row(body);
        auto sectionTitle = label(title,14,QFont::DemiBold);
        sectionTitle->setObjectName("collectionTitle");
        heading->addWidget(sectionTitle);
        heading->addStretch();
        const auto criteria = !votesNeeded ? Koi::tr("A daily selection from available categories") : QString("%1+ ratings  ·  %2+ stars").arg(votesNeeded).arg(DiscoverPicks::minStars,0,'f',1);
        sectionTitle->setToolTip(criteria);
        sectionTitle->setAccessibleDescription(criteria);
        auto group = panel(body);
        group->setSpacing(0);
        group->setContentsMargins(0,0,0,0);
        for (const auto &[index,rating] : apps) {
            const auto &app = catalog.apps.at(index);
            const auto score = !votesNeeded ? app.provider() : QString("★ %1").arg(rating.average,0,'f',2);
            const auto votes = !votesNeeded ? (app.installed ? Koi::tr("Installed") : app.toolkitEstimate()) : QLocale().toString(rating.count) + " ratings";
            if (group->count()) group->addWidget(rule());
            auto entry = Controls::ratedAppRow(app,score,votes,devicePixelRatioF());
            connect(entry,&QPushButton::clicked,this,[this,app] {
                const auto i = catalog.find(app.key());
                if (i >= 0) showApp(catalog.apps.at(catalog.preferred(i)));
            });
            group->addWidget(entry);
        }
    };
    collection(Koi::tr("Explore the Catalog"),0,picks.local);
    collection(Koi::tr("Top-Rated Qt 6 Apps"),DiscoverPicks::topVotes,picks.top);
    collection(Koi::tr("Create and Edit"),DiscoverPicks::dailyVotes,picks.creative);
    collection(Koi::tr("Work and Learn"),DiscoverPicks::dailyVotes,picks.work);
    collection(Koi::tr("Today’s Qt 6 Picks"),DiscoverPicks::dailyVotes,picks.daily);
    auto all = button(Koi::tr("Show All Apps"));
    all->setObjectName("showAllApps");
    connect(all,&QPushButton::clicked,this,[this] { navigate(Filter::AllApps); });
    browseRow->addWidget(all);
}

void Window::clearSelection() {
    ++generation;
    previews.clear();
    selected.reset();
    reviewed = {};
    details = {};
    imageIndex = 0;
    screenshot = {};
}

void Window::showApp(App app, Store::Deb local, bool remember) {
    if (remember) {
        rememberPage();
        scrollPosition = 0;
    }
    debounce.stop();
    clearSelection();
    selected = app;
    paths.clear();
    reviewed = std::move(local);
    inspecting = app.source != Source::File;
    details = reviewed.preview;
    if (!app.installed && inspecting) {
        details.version = app.version;
        if (app.listing) {
            details.downloadSize = app.listing->downloadSize;
            details.installedSize = app.listing->installedSize;
        }
    }
    render();
    if (app.installed) inspectFolders(app);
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
            if (other.installed) title += "  ·  Installed";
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

    const bool canClean = !inspecting && std::any_of(paths.cbegin(),paths.cend(),[](const Folder &p) { return p.disposable; });
    auto actions = row(text,6);
    actions->setObjectName("appActions");
    if (!app.desktop.isEmpty() || (app.source == Source::Flatpak && !app.isRuntime)) {
        auto open = button(Koi::tr("Open"),app.next.isEmpty() ? "action" : "secondary");
        open->setMinimumWidth(60);
        connect(open,&QPushButton::clicked,this,[this,app] { launch(app); });
        actions->addWidget(open);
    }
    if (app.next.isEmpty() && app.managed()) {
        auto check = button(Koi::tr("Check for Updates"),"secondary");
        whenIdle(check);
        connect(check,&QPushButton::clicked,this,[this] { reload(true,true); });
        actions->addWidget(check);
    }
    auto clean = button(Koi::tr("Clear Cache"),"text");
    whenIdle(clean,canClean);
    clean->setToolTip(inspecting ? Koi::tr("Checking app folders…") : canClean ? Koi::tr("Clear private cache and temporary files") :
                      "No private cache or temporary folder was found.");
    connect(clean,&QPushButton::clicked,this,[this,app] { cleanup(app); });
    actions->addWidget(clean);
    auto remove = button(Koi::tr("Remove…"),"text");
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
            auto key = label(folder.label,13,QFont::DemiBold,true);
            key->setFixedWidth(136);
            key->setWordWrap(true);
            h->addWidget(key);
            auto value = paragraph(shortPath(folder.path),false);
            value->setMinimumWidth(0);
            value->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
            value->setToolTip(folder.path);
            h->addWidget(value,1);
            if (folder.path.startsWith('/') && folder.label != "Declared file access") {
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
    dismiss = Controls::headerButton(Controls::HeaderAction::Close);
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
    if (selected->installed)
        changeButton->setText(current ? Koi::tr("Updating…") : Koi::tr("Update"));
    else
        changeButton->setText(current ? Koi::tr("Installing…") : Koi::tr("Install"));
    const bool scheduled = queue.contains(*selected) || completedUpdates.contains(selected->updateId());
    if (scheduled && !current) changeButton->setText(queue.contains(*selected) ? Koi::tr("Queued") : Koi::tr("Done"));
    changeButton->setEnabled((!loading || queue.current.has_value()) && !scheduled &&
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
    if (!loading && !autoMode && !smoke && !isVisible()) {
        QTimer::singleShot(0,this,[this] {
            if (!loading && !autoMode && !isVisible() && !QApplication::activeModalWidget()) QApplication::quit();
        });
    }
    writing = changing;
    syncRequests();
    for (auto button : centralWidget()->findChildren<QPushButton *>())
        if (button->property("idleAction").toBool()) button->setEnabled(!loading);
    retryCatalog->hide();
    statusMessage = message;
    statusDetails.clear();
    activeApp = app ? std::optional(*app) : std::nullopt;
    activity = {app ? "Preparing…" : ""};
    syncFooter();
    syncAction();
}

void Window::reload(bool refresh, bool updates, QString completion, bool automatic) {
    if (loading) return;
    if (refresh) Design::listings().clear();
    if (refresh && !selected && section == Filter::Discover && query.trimmed().isEmpty())
        requestRatings(true);
    if (!completion.isEmpty()) busy(completion + " Refreshing catalog…");
    else busy(updates ? "Checking installed software for updates…" : "Reading app catalogs…");
    const QString checking = !automatic && updates && selected ? selected->key() : QString();
    const auto scope = !automatic && updates && selected ? std::optional(selected->source) : std::nullopt;
    CatalogReady first;
    if (!catalogLoaded && !smoke) first = [this](Catalog partial) {
        QMetaObject::invokeMethod(this,[this,partial=std::move(partial)]() mutable {
            if (catalogLoaded || !loading) return;
            catalog = std::move(partial);
            catalog.preferredChannel = QSettings().value("preferredChannel").toString();
            render();
        },Qt::QueuedConnection);
    };
    async([refresh,updates,scope,automatic,mode=autoMode,first] {
        auto data = Store::load(refresh,updates,scope,automatic,first);
        if (automatic && mode == 2 && data.checkedSource(Source::Flatpak)) checkAutomaticAccess(data);
        return data;
    },[this,updates,completion,checking,scope,automatic](Store::Catalog data) {
        busy({});
        if (scrollArea) scrollPosition = scrollArea->verticalScrollBar()->value();
        if (model) model->reset(nullptr,{});
        const bool recheckBrew = catalogLoaded && section == Filter::Brew && catalog.brew.isEmpty();
        catalogLoaded = true;
        data.retainUpdates(catalog,updates,scope,completedUpdates);
        completedUpdates.clear();
        catalog = std::move(data);
        if (!smoke) catalog.preferredChannel = QSettings().value("preferredChannel").toString();
        if (updates && !scope) {
            checked = catalog.warnings.isEmpty();
            if (checked) {
                lastCheck = QDateTime::currentDateTime();
                if (!smoke) QSettings().setValue("updates/lastCheck",lastCheck);
            }
        } else if (!catalog.warnings.isEmpty() || scope) checked = false;
        restartNeeded |= QFileInfo::exists("/run/reboot-required");
        const int idx = selected ? catalog.find(selected->key()) : -1;
        if (idx >= 0) showApp(catalog.apps.at(idx),{},false);
        else {
            clearSelection();
            render();
        }
        if (!catalog.warnings.isEmpty()) catalogWarning(completion,updates);
        else if (!completion.isEmpty()) notice(completion);
        else if (selected && selected->key() == checking)
            notice(selected->next.isEmpty() ? "No update found for " + selected->name + "." : "An update is available for " + selected->name + ".");
        else if (updates) notice(Koi::tr("Update check complete."));
        else if (recheckBrew) notice(catalog.brew.isEmpty()
            ? Koi::tr("Homebrew was not found. Choose Install Homebrew to set it up.")
            : Koi::tr("Homebrew detected."));
        if (smoke) { QTimer::singleShot(120,this,&Window::verifyUi); return; }
        if (automatic && requests.isEmpty()) finishScheduledCheck();
    });
}

void Window::change(App app, Action action, Store::Deb deb) {
    if (smoke || (loading && !queue.current) || queue.contains(app)) return;
    if (action == Action::Remove) {
        async([app] { return Store::reviewRemoval(app); },
              [this,app,serial=generation](Store::RemovalReview review) {
            if (serial != generation || !selected || queue.contains(app)) return;
            const auto choice = removalDialog(this,app,review);
            if (choice == RemovalChoice::Cancel || serial != generation) return;
            const auto cleanup = choice == RemovalChoice::RemoveAndTrash ? std::optional(review) : std::nullopt;
            enqueue({Job{app,Action::Remove,{},cleanup}});
        });
        return;
    }
    if (app.source == Source::Flatpak) {
        if (details.revision.isEmpty()) return;
        app.revision = details.revision;
    }
    if (app.source == Source::File || app.source == Source::Apt) app.approvedPlan = details.plan;
    const QString verb = action == Action::Install ? "Install" : "Update";
    if (action == Action::Install) {
        if (!selected || selected->key() != app.key() || inspecting) return;
        if (!installDialog(this,app,details)) return;
    } else {
        QString message = description(app) + "\n" + (app.ref.isEmpty() ? app.id : app.ref);
        if (!app.version.isEmpty()) message += "  " + app.version;
        message += "  →  " + app.next + "\n\nRequired dependencies may also be installed.";
        if (!details.plan.additional.isEmpty()) message += "\nAlso installs: " + details.plan.additional.join(", ");
        if (!details.plan.upgrades.isEmpty()) message += "\nAlso updates: " + details.plan.upgrades.join(", ");
        if (!details.permissionChanges.isEmpty()) message += "\n\n" + details.permissionChanges;
        if (!messageDialog(this,verb + " " + app.name + "?",message,verb)) return;
    }
    enqueue({Job{app,action,deb}});
}

void Window::installFile(const QString &path) {
    if (loading || smoke) return;
    const auto file = path.isEmpty() ? QFileDialog::getOpenFileName(this,"Open Package",
        QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),"Software (*.deb *.flatpak *.flatpakref *.flatpakrepo)") : path;
    if (file.isEmpty()) return;
    busy(Koi::tr("Reading package metadata…"));
    if (!file.endsWith(".deb",Qt::CaseInsensitive)) {
        async([file] { return inspectFlatpak(file); },[this](FlatpakFile data) {
            busy({});
            reviewFlatpakFile(std::move(data));
        });
        return;
    }
    async([file] {
        auto deb = Store::inspectDeb(file);
        if (deb.error.isEmpty()) deb.preview.plan = Store::debianPlan(deb.app);
        return deb;
    },[this](Store::Deb deb) {
        busy({});
        if (!deb.error.isEmpty()) notice(Koi::tr("Could not open this package."),deb.error);
        else showApp(deb.app,deb);
    });
}

void Window::launch(const App &app) {
    if (smoke) return;
    if (app.source == Source::Flatpak)
        watchLaunch("flatpak",{"run","--"+app.scope,app.ref},app.name);
    else watchLaunch("gio",{"launch",app.desktop},app.name);
}

void Window::watchLaunch(const QString &program, const QStringList &args, const QString &name) {
    // The launched app must outlive this window. Do not retain its output pipes.
    auto process = new QProcess;
    process->setStandardInputFile(QProcess::nullDevice());
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    process->setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
    auto report = [this,name] {
        const auto message = Koi::tr("Could not start %1. Check that it is still installed.").arg(name);
        if (loading || !isVisible()) notifyDesktop(Koi::tr("Launch failed"),message);
        else notice(message);
    };
    connect(process,&QProcess::errorOccurred,this,[report](auto error) {
        if (error == QProcess::FailedToStart) report();
    });
    connect(process,&QProcess::errorOccurred,process,[process](auto error) {
        if (error == QProcess::FailedToStart) process->deleteLater();
    });
    QElapsedTimer elapsed;
    elapsed.start();
    connect(process,&QProcess::finished,this,[report,elapsed](int code,auto status) {
        if (elapsed.elapsed() < 15000 && (code || status != QProcess::NormalExit)) report();
    });
    connect(process,&QProcess::finished,process,&QObject::deleteLater);
    process->start(program,args);
}

void Window::cleanup(const App &app) {
    if (loading || smoke || inspecting || !selected || selected->key() != app.key()) return;
    QStringList dirs;
    for (const auto &path : std::as_const(paths)) if (path.disposable) dirs << path.path;
    const auto serial = generation;
    if (!cacheDialog(this,app,dirs) || serial != generation || loading) return;
    perform(app,"Clear Cache",Koi::tr("Clearing cache…"),
            [app,approved=paths] { return Store::clearCache(app,approved); },[this](Store::Result result) {
        notice(result.ok ? result.text : "Cleanup incomplete.",result.ok ? QString() : result.text);
    });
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
    } else QMainWindow::closeEvent(event);
}

void Window::dragEnterEvent(QDragEnterEvent *event) {
    auto urls = event->mimeData()->urls();
    if (!loading && urls.size() == 1 && urls.first().isLocalFile() &&
        QStringList{"deb","flatpak","flatpakref","flatpakrepo"}.contains(QFileInfo(urls.first().toLocalFile()).suffix().toLower())) event->acceptProposedAction();
}

void Window::dropEvent(QDropEvent *event) {
    event->acceptProposedAction();
    installFile(event->mimeData()->urls().value(0).toLocalFile());
}

void Window::verifyUi() {
    if (loadingRatings || listingDelay.isActive() || !fetching.isEmpty()) {
        QTimer::singleShot(20,this,&Window::verifyUi);
        return;
    }
    auto capture = [this](const QString &name) {
        QApplication::processEvents();
        auto image = grab();
        const auto dir = qEnvironmentVariable("STORE_TEST_OUTPUT");
        if (!dir.isEmpty() && !image.save(dir + "/" + name + ".png")) return false;
        return !image.isNull();
    };
    bool ok = capture(integrated ? "controls-hover" : "discover");
    bool finished = false;
    auto verifyContrast = [&] {
        ok &= Design::contrast(theme.muted,theme.panel) >= 4.5;
        ok &= Design::contrast(theme.muted,theme.rail) >= 4.5;
        ok &= Design::contrast(Qt::white,theme.accent) >= 4.5;
#ifdef STORE_CUTEFISH_CONTROLS
        ok &= Design::contrast(Qt::white,theme.danger) >= 4.5;
#endif
    };
    verifyContrast();
    const auto unavailable = catalog.incomplete;
    catalog.incomplete = {Source::Apt,Source::Brew};
    catalogWarning({},true);
    ok &= statusMessage.contains("APT") && statusMessage.contains("Homebrew") && retryCatalog->isVisible();
    catalog.incomplete = unavailable;
    notice({});
    ok &= retryCatalog->isHidden();
    const auto priorLog = log;
    perform(App{},"Clear Cache","Cleanup fixture",[] { return Result{false,"Timeout"}; },
            [&finished](Result result) { finished = !result.ok; });
    ok &= writing && pool.waitForDone(5000);
    QApplication::processEvents();
    ok &= finished && !writing && !log.records.isEmpty() &&
          log.records.first().toObject()["auxiliary"].toBool();
    log = priorLog;
    const auto originalRequests = requests;
    busy("Loading fixture");
    activateStore("first.deb",{});
    activateStore({},"org.example.Second");
    ok &= requests.size() == originalRequests.size()+2 && !nextRequest->isEnabled();
    ok &= requests.at(originalRequests.size()).first == "first.deb" && requests.last().second == "org.example.Second";
    requests = originalRequests;
    busy({});
    const auto priorStatus = statusMessage;
    for (const auto &program : {"/usr/bin/false","/nonexistent/koi-launcher"}) {
        watchLaunch(program,{},"Launch fixture");
        QElapsedTimer deadline;
        deadline.start();
        while (!statusMessage.contains("Launch fixture") && deadline.elapsed() < 2000)
            QApplication::processEvents(QEventLoop::AllEvents,10);
        ok &= statusMessage.contains("Launch fixture");
        notice(priorStatus);
    }
    const auto saveDir = qEnvironmentVariable("STORE_TEST_OUTPUT");
    if (!saveDir.isEmpty()) ok &= windowIcon().pixmap(128,128).save(saveDir + "/icon.png");
    if (integrated) {
        auto close = centralWidget()->findChild<QAbstractButton *>("captionClose");
        auto minimize = centralWidget()->findChild<QAbstractButton *>("captionMinimize");
        auto maximize = centralWidget()->findChild<QAbstractButton *>("captionMaximize");
        auto header = centralWidget()->findChild<QWidget *>("pageHeader");
        if (!close || !minimize || !maximize || !header) { QCoreApplication::exit(1); return; }
        ok &= windowFlags().testFlag(Qt::FramelessWindowHint);
        ok &= close->mapTo(this,QPoint(11,11)) == QPoint(19,20);
        ok &= maximize->x() - minimize->x() == 23;
        ok &= header->mapTo(this,QPoint(0,20)).y() == 20;
        maximize->click();
        QApplication::processEvents();
        ok &= isMaximized() && maximize->accessibleName() == "Restore";
        maximize->click();
        QApplication::processEvents();
        ok &= !isMaximized() && maximize->accessibleName() == "Maximize";
        minimize->click();
        QApplication::processEvents();
        ok &= isMinimized();
        showNormal();
        QApplication::processEvents();
        ok &= !isMinimized();
        theme.coloredControls = false;
        build();
        render();
        ok &= capture("monochrome");
        maximize = centralWidget()->findChild<QAbstractButton *>("captionMaximize");
        minimize = centralWidget()->findChild<QAbstractButton *>("captionMinimize");
        ok &= maximize && minimize && maximize->x() - minimize->x() == 28;
        theme.coloredControls = true;
        build();
        render();
        ok &= capture("discover");
    }
    auto verifyAbout = [&](const QString &name) {
        QPushButton *about = nullptr;
        for (auto b : centralWidget()->findChildren<QPushButton *>("nav"))
            if (b->accessibleName() == Koi::tr("About")) about = b;
        if (!about || !about->isVisible() || about->focusPolicy() != Qt::TabFocus) {
            ok = false;
            return;
        }
        QTimer::singleShot(70,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            ok &= dialog->windowTitle() == Koi::tr("About %1").arg(QApplication::applicationDisplayName());
            bool versionShown = false;
            for (auto text : dialog->findChildren<QLabel *>())
                if (text->isVisible() && text->text() == Koi::tr("Version %1").arg(STORE_VERSION))
                    versionShown = text->width() > text->fontMetrics().horizontalAdvance(text->text());
            ok &= versionShown;
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + ".png");
            const auto url = QStringLiteral("https://github.com/BluestYellow/koi-store");
            QPushButton *copy = nullptr;
            QPushButton *github = nullptr;
            for (auto b : dialog->findChildren<QPushButton *>("text")) {
                if (b->text() == Koi::tr("Copy Details")) copy = b;
                if (b->text() == Koi::tr("View on GitHub")) github = b;
            }
            ok &= github && github->isVisible() && github->isEnabled() && github->toolTip() == url;
            if (copy) {
                copy->click();
                const auto details = QApplication::clipboard()->text();
                ok &= copy->text() == Koi::tr("Copied") && details.contains(STORE_VERSION)
                    && details.contains(QT_VERSION_STR) && details.contains(QApplication::desktopFileName())
                    && details.endsWith(url);
            } else ok = false;
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
            QApplication::sendEvent(dialog,&escape);
            if (dialog->isVisible()) { ok = false; dialog->reject(); }
        });
        about->click();
    };
    verifyAbout("about");
    auto verifySidebar = [&] {
        for (const auto &[filter,b] : std::as_const(navigation)) {
            ok &= b->focusPolicy() == Qt::TabFocus;
            ok &= b->isChecked() == (filter == section);
            if (!b->isChecked()) continue;
            const auto image = b->grab().toImage();
            ok &= image.pixelColor(image.width()/2,0) != theme.accent;
            ok &= image.pixelColor(image.width()*4/5,image.height()/2) != theme.rail;
        }
    };
    auto historyButton = [&](const QString &id, bool enabled, bool click = false) {
        QApplication::processEvents();
        auto group = layout->itemAt(0)->widget()->findChild<QWidget *>("history");
        auto b = group ? group->findChild<QPushButton *>(id) : nullptr;
        if (!b || !b->isVisible() || b->isEnabled() != enabled || b->width() < 24 || b->height() < 24 ||
            group->childAt(b->geometry().center()) != b) {
            qWarning() << "Unexpected navigation button state" << id << b << (b ? b->geometry() : QRect());
            ok = false;
            return;
        }
        if (click) b->click();
    };
    auto divider = centralWidget()->findChild<QWidget *>("sidebarDivider");
    auto rail = centralWidget()->findChild<QWidget *>("rail");
    if (divider && rail) {
        auto drag = [divider](QEvent::Type event, int x) {
            const auto button = event == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
            const auto held = event == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
            QMouseEvent mouse(event,QPointF(4,50),QPointF(x,50),button,held,Qt::NoModifier);
            QApplication::sendEvent(divider,&mouse);
        };
        drag(QEvent::MouseButtonPress,188);
        drag(QEvent::MouseMove,232);
        drag(QEvent::MouseButtonRelease,232);
        ok &= rail->width() == 232 && sidebarWidth == 232;
        drag(QEvent::MouseButtonDblClick,232);
        drag(QEvent::MouseButtonRelease,232);
        ok &= rail->width() == 188 && sidebarWidth == 188;
    } else ok = false;
    historyButton("previous",false);
    historyButton("next",false);
#ifdef STORE_CUTEFISH_CONTROLS
    auto checkPicker = [&](QComboBox *box,const QString &name,bool select) {
        if (!box) { ok = false; return; }
        auto press = [](QWidget *widget,Qt::Key code) {
            QKeyEvent key(QEvent::KeyPress,code,Qt::NoModifier);
            QApplication::sendEvent(widget,&key);
        };
        const int previous = box->currentIndex();
        if (select) press(box,Qt::Key_Space);
        else box->showPopup();
        QApplication::processEvents();
        auto menu = QApplication::activePopupWidget();
        if (!menu || menu->objectName() != "cutefishMenu") {
            qWarning() << "Missing Cutefish menu" << name;
            box->hidePopup();
            ok = false;
            return;
        }
        if (!saveDir.isEmpty()) ok &= menu->grab().save(saveDir + "/" + name + ".png");
        if (select) {
            press(menu,Qt::Key_Down);
            press(menu,Qt::Key_Return);
        } else press(menu,Qt::Key_Escape);
        QApplication::processEvents();
        if (QApplication::activePopupWidget() || box->currentIndex() != previous + int(select)) {
            qWarning() << "Unexpected selection" << name << box->currentIndex();
            box->hidePopup();
            ok = false;
        }
    };
#endif
    for (auto title : scrollArea->findChildren<QLabel *>("collectionTitle"))
        ok &= !title->toolTip().isEmpty() && title->accessibleDescription() == title->toolTip() &&
              !title->text().contains("+ ratings");
    const auto rows = scrollArea->findChildren<QPushButton *>("collectionRow");
    ok &= rows.size() == 4;
    for (auto choice : rows) ok &= !choice->accessibleName().isEmpty() && !choice->accessibleDescription().isEmpty();
    auto topics = scrollArea ? scrollArea->findChild<QComboBox *>("categories") : nullptr;
    if (!topics || topics->count() != 11) { QCoreApplication::exit(1); return; }
#ifdef STORE_CUTEFISH_CONTROLS
    checkPicker(topics,"categories-menu",false);
#endif
    topics->activated(5);
    ok &= section == Filter::AllApps && collection == "Development";
    ok &= capture("development");
    QPointer<QComboBox> oldFilter = container->findChild<QComboBox *>("catalogFilter");
    ok &= oldFilter && oldFilter->isVisible();
    back();
    ok &= !oldFilter || !oldFilter->isVisible();
    ok &= collection.isEmpty() && section == Filter::Discover;
    QApplication::processEvents();
    auto all = scrollArea ? scrollArea->findChild<QPushButton *>("showAllApps") : nullptr;
    if (!all || !all->isVisible() || all->text() != "Show All Apps") { QCoreApplication::exit(1); return; }
    all->click();
    ok &= section == Filter::AllApps;
    QApplication::processEvents();
    listingDelay.stop();
    loadVisibleListings();
    while (!fetching.isEmpty()) {
        if (!listingWorkers.waitForDone(12000)) { ok = false; break; }
        QApplication::processEvents();
    }
    ok &= capture("all-apps");
    historyButton("previous",true,true);
    ok &= section == Filter::Discover;
    historyButton("next",true,true);
    ok &= section == Filter::AllApps;
    back();
    auto verifyListReturn = [&](const QString &name) {
        if (!model || !model->rowCount()) return;
        QApplication::processEvents();
        auto bar = list->verticalScrollBar();
        bar->setValue(qMin(156,bar->maximum()));
        const int position = bar->value();
        const QPoint point(40,Design::rowHeight()/2);
        const auto index = list->indexAt(point);
        if (!index.isValid()) { ok = false; return; }
        ok &= list->visualRect(index).height() == Design::rowHeight();
        ok &= index.row() == (position + point.y())/Design::rowHeight();
        const auto app = model->app(index.row());
        auto viewport = list->viewport();
        for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
            QMouseEvent click(type,point,viewport->mapToGlobal(point),Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(viewport,&click);
        }
        ok &= selected && selected->key() == app.key();
        historyButton("previous",true,true);
        ok &= capture(name);
        if (!list || selected || !list->hasFocus()) {
            qWarning() << "List focus after navigation" << name << focusWidget() << isActiveWindow();
            ok = false;
        }
        if (list) {
            ok &= list->verticalScrollBar()->value() == position;
            const auto image = list->grab().toImage();
            ok &= image.pixelColor(image.width()/2,0) != theme.accent;
        }
        historyButton("next",true,true);
        ok &= selected && selected->key() == app.key();
        back();
    };
    auto verifyDialog = [&](const QString &name) {
        QTimer::singleShot(40,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            ok &= cancel && cancel->isDefault();
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + ".png");
            if (cancel && cancel->width() > 40 && cancel->height() > 20) cancel->click();
            else { ok = false; dialog->reject(); }
        });
        ok &= !messageDialog(this,"Remove Example?","Example package for testing. No software will change.","Remove");
        // The offscreen platform has no compositor to reactivate the owner.
        activateWindow();
        QApplication::processEvents();
    };
    auto verifyInstall = [&](const QString &name, bool local = false) {
        App sample;
        sample.source = local ? Source::File : Source::Flatpak;
        sample.name = local ? "Example" : "Amberol";
        sample.id = local ? "example" : "io.bassi.Amberol";
        sample.arch = local ? "amd64" : "x86_64";
        sample.version = "1.2.3";
        if (!local) sample.icon = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
            "icons/Cutefish/apps/scalable/cutefish-music.svg");
        Store::Preview info;
        info.downloadSize = "5.5 MB";
        info.summary = "Description shown on the package page";
        info.license = "GPL-3.0-or-later";
        if (!local) {
            sample.origin = "flathub";
            sample.flathub = true;
            sample.scope = "system";
            sample.ref = sample.id + "/x86_64/stable";
            sample.runtime = "org.gnome.Platform/x86_64/51";
            info.installedSize = "11.8 MB";
            info.runtime = {"GNOME Platform 51","435.0 MB","1.1 GB"};
            Store::readPermissions(info,sample.id,"[Application]\nname=" + sample.id +
                "\n[Context]\nfilesystems=xdg-music:ro;\nsockets=pulseaudio;\ndevices=dri;\n");
        }
        QTimer::singleShot(50,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            auto install = dialog->findChild<QPushButton *>("action");
            ok &= cancel && cancel->isDefault() && install && !install->isDefault();
            if (!install || !cancel) { ok = false; dialog->reject(); return; }
            auto review = dialog->findChild<QScrollArea *>();
            if (!review) { ok = false; dialog->reject(); return; }
            ok &= !cancel->hasFocus() && !install->hasFocus() && dialog->findChild<QPushButton *>("technicalDetails") != nullptr;
            ok &= !dialog->findChildren<QWidget *>("detailValue").isEmpty();
            QStringList labels;
            for (auto item : dialog->findChildren<QLabel *>())
                if (item->isVisible()) labels << item->text();
            ok &= labels.contains("Version 1.2.3");
            if (!local) ok &= labels.contains("Permissions") && labels.contains("Audio and microphone");
            if (local) ok &= !labels.contains(info.downloadSize) && labels.join(" ").contains("administrator");
            else ok &= labels.contains("440.5 MB") && labels.join(" ").contains("GNOME Platform 51");
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + ".png");
            if (local) {
                QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
                QApplication::sendEvent(dialog,&escape);
                if (dialog->isVisible()) { ok = false; dialog->reject(); }
            } else if (!darkPreview) {
                QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
                QApplication::sendEvent(review,&enter);
                if (dialog->isVisible()) { ok = false; dialog->reject(); }
            } else cancel->click();
        });
        ok &= !installDialog(this,sample,info);
        busy("Installing " + sample.name,true,&sample);
        int idleActions = 0;
        for (auto button : centralWidget()->findChildren<QPushButton *>()) {
            if (!button->property("idleAction").toBool()) continue;
            ++idleActions;
            ok &= !button->isEnabled();
        }
        ok &= idleActions >= 2;
        QCloseEvent close;
        closeEvent(&close);
        ok &= !close.isAccepted() && !isVisible() && writing;
        show();
        ok &= progress->maximum() == 0 && percent->isHidden();
        updateProgress({local ? "Downloading packages…" : "GNOME Platform 51 (1 of 2)",63,"4.2 MB/s"});
        QApplication::processEvents();
        ok &= footer->isVisible() && progress->value() == 63 && percent->text() == "63%";
        ok &= stage->text().contains(sample.provider()) && rate->isVisible() && dismiss->isHidden();
        if (!saveDir.isEmpty()) {
            ok &= capture(name + "-activity");
            ok &= centralWidget()->grab(footer->geometry()).save(saveDir + "/" + name + "-progress.png");
        }
        updateProgress({"Finishing up…"});
        ok &= progress->maximum() == 0 && percent->isHidden() && rate->isHidden();
        busy({});
        ok &= footer->isHidden();
        for (auto button : centralWidget()->findChildren<QPushButton *>())
            if (button->property("idleAction").toBool()) ok &= button->isEnabled();
        activateWindow();
        QApplication::processEvents();
    };
    auto verifyRemoval = [&](const QString &name, bool available, RemovalChoice expected, Source provider = Source::Flatpak) {
        App sample;
        sample.name = "Amberol";
        sample.icon = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
            "icons/Cutefish/apps/scalable/cutefish-music.svg");
        sample.id = "io.bassi.Amberol";
        sample.arch = "x86_64";
        sample.installed = true;
        sample.source = Source::Flatpak;
        sample.scope = "system";
        sample.flathub = true;
        sample.origin = "flathub";
        sample.ref = sample.id + "/x86_64/stable";
        Store::RemovalReview review;
        if (provider != Source::Flatpak) {
            sample = {};
            sample.source = provider;
            sample.name = sample.id = provider == Source::Brew ? "jq" : "example-player";
            sample.installed = true;
            sample.version = "1.2.3";
            sample.arch = "amd64";
            review = Store::reviewRemoval(sample);
        } else if (available) review = {QDir::homePath()+"/.var/app/"+sample.id,{},"sample"};
        else review.reason = "Another installation or branch may use this folder.";
        QTimer::singleShot(50,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            auto remove = dialog->findChild<QPushButton *>("remove");
            auto deep = dialog->findChild<QCheckBox *>("deepCleanup");
            ok &= cancel && cancel->isDefault() && !cancel->hasFocus() && remove && !remove->isDefault();
            ok &= bool(deep) == available && (!deep || !deep->isChecked());
            if (provider != Source::Flatpak) {
                QStringList captions;
                for (auto field : dialog->findChildren<QLabel *>()) captions << field->text();
                ok &= captions.contains(review.reason) && !captions.join(" ").contains("Deep cleanup");
            }
            if (deep && expected != RemovalChoice::Remove) {
                deep->click();
                ok &= remove && remove->text() == "Remove and Clean Up";
            }
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + ".png");
            if (expected == RemovalChoice::Cancel) {
                QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
                QApplication::sendEvent(dialog,&enter);
                if (dialog->isVisible()) { ok = false; dialog->reject(); }
            } else if (remove) remove->click();
            else dialog->reject();
        });
        ok &= removalDialog(this,sample,review) == expected;
        activateWindow();
        QApplication::processEvents();
    };
    verifyRemoval("remove",true,RemovalChoice::Remove);
    verifyRemoval("remove-blocked",false,RemovalChoice::Remove);
    verifyRemoval("remove-apt",false,RemovalChoice::Cancel,Source::Apt);
    verifyRemoval("remove-brew",false,RemovalChoice::Cancel,Source::Brew);
    verifyRemoval("remove-cancel",true,RemovalChoice::Cancel);
    verifyInstall("install");
    verifyInstall("install-local",true);
    auto verifySources = [&](const QString &name) {
        QTimer::singleShot(70,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + ".png");
            auto field = dialog->findChild<QLineEdit *>("remoteName");
            auto expand = dialog->findChild<QPushButton *>("addSourceForm");
            ok &= field && !field->isVisible() && expand;
            if (expand) expand->click();
            QApplication::processEvents();
            ok &= field && field->isVisible();
#ifdef STORE_CUTEFISH_CONTROLS
            if (field) {
                field->setFocus();
                field->selectAll();
                field->customContextMenuRequested(field->rect().center());
                QApplication::processEvents();
                auto menu = QApplication::activePopupWidget();
                if (menu && menu->objectName() == "cutefishMenu") {
                    if (!saveDir.isEmpty()) ok &= menu->grab().save(saveDir + "/" + name + "-edit.png");
                    menu->close();
                } else ok = false;
                ok &= field->text() == "flathub";
            } else ok = false;
            if (expand) expand->click();
            QApplication::processEvents();
            auto preferred = dialog->findChild<QComboBox *>("preferredSource");
            checkPicker(preferred,name + "-menu",true);
            ok &= preferred && preferred->currentData().toString() == "apt";
            if (preferred) {
                preferred->showPopup();
                QApplication::processEvents();
                if (auto menu = QApplication::activePopupWidget()) {
                    QPointF firstRow(menu->width()/2.0,menu->height()/6.0);
                    for (auto type : {QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
                        QMouseEvent click(type,firstRow,menu->mapToGlobal(firstRow),Qt::LeftButton,
                            type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
                        QApplication::sendEvent(menu,&click);
                    }
                    QApplication::processEvents();
                    ok &= !QApplication::activePopupWidget() && preferred->currentIndex() == 0;
                } else ok = false;
            }
#endif
            dialog->reject();
        });
        sourcesDialog({{{"user","sample","https://example.org/repo",false}},{"Debian · trixie"},{}});
    };
    auto verifySetup = [&](const QString &suffix) {
        const auto saved = catalog;
        catalog = {};
        catalog.flatpakState = FlatpakState::NoSources;
        auto findAction = [&](const QString &text) -> QPushButton * {
            if (scrollArea) for (auto b : scrollArea->findChildren<QPushButton *>())
                if (b->text() == text) return b;
            return nullptr;
        };
        auto click = [&](const QString &text) {
            if (auto b = findAction(text)) b->click();
            else { qWarning() << "Missing setup action" << text; ok = false; }
        };
        navigate(Filter::Discover);
        ok &= capture("setup" + suffix);
        click("Set Up Flatpak");
        ok &= section == Filter::Flatpak && capture("setup-flatpak" + suffix);
        auto cancelReview = [&](const QString &action, const QString &file) {
            auto add = findAction(action);
            if (!add) { ok = false; return; }
            QTimer::singleShot(40,add,[&] {
                auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog) { ok = false; return; }
                auto cancel = dialog->findChild<QPushButton *>("cancel");
                ok &= cancel && cancel->isDefault();
                if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + file + suffix + ".png");
                dialog->reject();
            });
            add->click();
            ok &= !loading;
            activateWindow();
        };
        cancelReview("Add Flathub…","setup-review");
        for (auto state : {FlatpakState::Disabled,FlatpakState::Configured,FlatpakState::Unavailable}) {
            catalog.flatpakState = state;
            render();
            ok &= !findAction("Add Flathub…") && findAction("Software Sources");
        }
        catalog.flatpakState = FlatpakState::Missing;
        render();
        click("Copy Command");
        ok &= QApplication::clipboard()->text() == "sudo apt install flatpak";
        back();
        click("Set Up Homebrew");
        ok &= section == Filter::Brew && capture("setup-brew" + suffix);
        ok &= !findAction("Copy Command") && findAction("Check Again");
        cancelReview("Install Homebrew…","setup-brew-review");
        back();
        click("Dismiss");
        ok &= !findAction("Set Up Homebrew") && !findAction("Set Up Flatpak");
        suggestionsDismissed = false;
        catalog.flatpakState = FlatpakState::Configured;
        catalog.brew = "/example/bin/brew";
        render();
        ok &= findAction("Check Flatpak") != nullptr;
        navigate(Filter::Brew);
        ok &= findAction("Retry Inventory") && !findAction("Install Homebrew…");
        back();
        ok &= !findAction("Set Up Homebrew") && !findAction("Set Up Flatpak");
        catalog = saved;
        render();
    };
    verifySetup("-light");
    verifySources("sources");
    verifyDialog("confirmation");
    QTimer::singleShot(60,this,[&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) { ok = false; return; }
        auto content = dialog->findChild<QWidget *>("document");
        ok &= content && content->isVisible() && content->height() <= 320;
        if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/document.png");
        dialog->reject();
    });
    messageDialog(this,"Declared dependencies",QString("Example package and dependency information.\n").repeated(40));
    activateWindow();
    QApplication::processEvents();
    navigate(Filter::Installed);
    historyButton("next",false);
    ok &= capture("installed");
    verifyListReturn("installed-back");
    if (installedTabs) {
        auto tabs = installedTabs->findChildren<QPushButton *>();
        if (tabs.size() != 3) ok = false;
        else {
            tabs.at(1)->click();
            ok &= section == Filter::System && tabs.at(1)->isChecked();
        }
    }
    ok &= capture("system");
    navigate(Filter::Flatpak);
    ok &= capture("flatpak");
    navigate(Filter::Discover);
    search->setText("kate");
    debounce.stop();
    render();
    search->setFocus();
    ok &= capture("search");
    navigate(Filter::Brew);
    back();
    ok &= query == "kate" && search->text() == query;
    historyButton("next",true);
    if (auto clear = centralWidget()->findChild<QPushButton *>("clearSearch")) {
        ok &= clear->isVisible();
        clear->click();
        ok &= query.isEmpty() && clear->isHidden();
    } else search->clear();
    debounce.stop();
    render();
    historyButton("next",false);
    navigate(Filter::Debian);
    ok &= capture("debian");
    navigate(Filter::Brew);
    container->setFocus();
    ok &= capture("brew");
    verifySidebar();
    const auto searchTop = search->mapTo(this,QPoint()).y();
    navigate(Filter::Updates);
    container->setFocus();
    ok &= capture("updates");
    auto verifyUpdates = [&] {
        auto header = layout->itemAt(0)->widget();
        auto check = header->findChild<QPushButton *>("action");
        auto history = header->findChild<QWidget *>("history");
        if (!check || !history) { ok = false; return; }
        if (integrated) {
            auto close = centralWidget()->findChild<QAbstractButton *>("captionClose");
            ok &= close && qAbs(close->mapTo(this,close->rect().center()).y() -
                               check->mapTo(this,check->rect().center()).y()) <= 1;
            ok &= search->mapTo(this,QPoint()).y() == searchTop;
        }
        ok &= check->mapTo(this,QPoint()).y() >= 10;
        ok &= width() - check->mapTo(this,QPoint(check->width(),0)).x() >= 18;
        ok &= qAbs(check->geometry().center().y() - history->geometry().center().y()) <= 1;
    };
    verifyUpdates();
    QTimer::singleShot(60,this,[&] {
        auto dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dlg) { ok = false; return; }
        if (!saveDir.isEmpty()) ok &= dlg->grab().save(saveDir + "/automatic.png");
        dlg->reject();
    });
    updateOptions();
    ok &= autoMode == 0;
    auto verifyBatch = [&](const QString &name) {
        App one, two;
        one.id = one.name = "Editor";
        one.installed = true;
        one.next = "2.1";
        one.version = "2.0";
        one.approvedPlan.checked = true;
        one.updateBytes = 4200000;
        two = one;
        two.id = "org.example.Player";
        two.name = "Player";
        two.source = Source::Flatpak;
        two.origin = "flathub";
        two.scope = "user";
        two.arch = "x86_64";
        two.ref = two.id + "/x86_64/stable";
        two.revision = QString(64,'a');
        two.accessChanges = "Added access to your home folder.";
        QTimer::singleShot(80,this,[&] {
            auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!modal) { ok = false; return; }
            const auto choices = modal->findChildren<QCheckBox *>("updateChoice");
            auto toggle = modal->findChild<QPushButton *>("toggleSelection");
            auto apply = modal->findChild<QPushButton *>("action");
            if (choices.size() != 2 || !toggle || !apply) { ok = false; modal->reject(); return; }
            auto warning = modal->findChild<QLabel *>("accessChanges");
            ok &= warning && warning->isVisible() && warning->text() == two.accessChanges;
            ok &= apply->text() == "Update All" && choices.last()->accessibleDescription().contains("flathub");
            toggle->click();
            ok &= !apply->isEnabled() && !choices.first()->isChecked() && !choices.last()->isChecked();
            toggle->click();
            choices.first()->click();
            ok &= apply->isEnabled() && apply->text() == "Update Selected";
            if (!saveDir.isEmpty()) ok &= modal->grab().save(saveDir + "/" + name + ".png");
            modal->accept();
        });
        const auto chosen = reviewUpdates({one,two});
        ok &= chosen.size() == 1 && chosen.first().id == two.id;
    };
    verifyBatch("batch");
    navigate(Filter::Discover);
    auto previewCapture = [&](const QString &name) {
        ok &= capture(name);
        auto area = qobject_cast<QScrollArea *>(layout->itemAt(1)->widget());
        if (!area) { ok = false; return; }
        ok &= area->horizontalScrollBar()->maximum() == 0;
        area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
        ok &= capture(name + "-info");
        area->verticalScrollBar()->setValue(0);
    };
    {
        App app;
        app.graphical = true;
        app.name = "Editor";
        app.id = "org.example.EditorFixture";
        app.source = Source::Flatpak;
        app.origin = "example";
        app.arch = "x86_64";
        app.ref = app.id + "/x86_64/stable";
        app.scope = "user";
        catalog.apps.append(app);
        selected = app;
        Design::Model accessible(nullptr);
        accessible.reset(&catalog,{int(catalog.apps.size()-1)});
        const auto hint = accessible.index(0).data(Qt::AccessibleDescriptionRole).toString();
        ok &= hint.contains(app.origin) && hint.contains(app.arch) && hint.contains("stable");
        app.scope = "system";
        catalog.apps.append(app);
        render();
        previewCapture("source-picker");
        auto picker = scrollArea->findChild<QComboBox *>("sourcePicker");
        ok &= picker && picker->count() == 2;
        if (picker) {
            picker->activated(1);
            ok &= selected && selected->key() == app.key();
        }
        clearSelection();
        past.clear();
        catalog.apps.removeLast();
        catalog.apps.removeLast();
    }
    auto verifyActions = [&](const QString &name) {
        App app;
        app.id = "org.example.Player";
        app.name = "Player";
        app.source = Source::Flatpak;
        app.installed = true;
        app.version = "2.1.0";
        app.origin = "flathub";
        app.scope = "user";
        app.ref = app.id + "/x86_64/stable";
        app.arch = "x86_64";
        app.flathub = true;
        app.icon = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
            "icons/Cutefish/apps/scalable/cutefish-music.svg");
        if (darkPreview) app.next = "2.2.0";
        app.graphical = true;
        clearSelection();
        const auto originalRatings = ratings;
        if (!ratings) ratings.emplace();
        ratings->insert(app.id,{4.5,20,{0,1,1,5,13}});
        details.release = "2.2.0";
        details.notes = "Improved playback controls.";
        details.age = "Everyone";
        details.license = "GPL-3.0-or-later";
        Store::readPermissions(details,app.id,"[Application]\nname=" + app.id + "\n[Context]\nshared=network;\n");
        ok &= details.access.contains("Network");
        details.effectiveAccess = "Network";
        if (darkPreview) details.permissionChanges = "Added access to your home folder.";
        App addon = app;
        addon.extends = {app.id};
        addon.id += ".Plugin";
        addon.ref = addon.id + "/x86_64/stable";
        addon.installed = addon.graphical = false;
        addon.isRuntime = true;
        addon.name = "Audio plug-in";
        addon.next.clear();
        catalog.apps.append(addon);
        selected = app;
        inspecting = false;
        const auto base = QDir::homePath() + "/.var/app/" + app.id;
        paths = {{"Settings",base + "/config",false},{"Cache",base + "/cache",true},{"Temporary files",base + "/tmp",true}};
        render();
        previewCapture(name);
        auto area = qobject_cast<QScrollArea *>(layout->itemAt(1)->widget());
        auto actions = area ? area->widget()->findChild<QHBoxLayout *>("appActions") : nullptr;
        if (area) {
            const auto bars = area->findChildren<QProgressBar *>();
            ok &= bars.size() == 5 && bars.first()->value() == 65 &&
                !bars.last()->accessibleName().isEmpty();
            QStringList texts;
            for (auto l : area->findChildren<QLabel *>()) texts << l->text();
            ok &= texts.contains("Add-ons") && texts.contains("Ratings and reviews");
            if (darkPreview) ok &= texts.contains("Permission changes in this update");
            if (!bars.isEmpty()) {
                area->ensureWidgetVisible(bars.first(),0,200);
                ok &= capture(name + "-ratings");
                area->verticalScrollBar()->setValue(0);
            }
        }
        catalog.apps.removeLast();
        ratings = originalRatings;
        if (!actions || actions->count() != (darkPreview ? 4 : 5)) { ok = false; return; }
        int right = -1, center = -1;
        QStringList labels{"Open","Clear Cache","Remove…"};
        if (!darkPreview) labels.insert(1,"Check for Updates");
        ok &= area->widget()->findChildren<QPushButton *>("action").size() == 1;
        for (int i = 0; i < labels.size(); ++i) {
            auto b = qobject_cast<QPushButton *>(actions->itemAt(i)->widget());
            if (!b) { ok = false; continue; }
            ok &= b->isEnabled() && b->text() == labels[i] && b->geometry().left() > right;
            if (i) ok &= qAbs(center - b->geometry().center().y()) <= 1;
            center = b->geometry().center().y();
            right = b->geometry().right();
        }
        ok &= right < area->viewport()->width();
        QTimer::singleShot(45,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            auto clear = dialog->findChild<QPushButton *>("remove");
            ok &= cancel && cancel->isDefault() && !cancel->hasFocus() && clear && clear->text() == "Clear Cache";
            QStringList visible;
            for (auto value : dialog->findChildren<QWidget *>("detailValue"))
                if (value->isVisible()) visible << value->accessibleName();
            ok &= visible == QStringList({base + "/cache",base + "/tmp"});
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + "-cache.png");
            QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
            QApplication::sendEvent(dialog,&enter);
            if (dialog->isVisible()) { ok = false; dialog->reject(); }
        });
        ok &= !cacheDialog(this,app,{base + "/cache",base + "/tmp"});
        clearSelection();
        paths.clear();
        activateWindow();
        render();
    };
    auto verifyDebian = [&](const QString &name, Store::Deb deb) {
        clearSelection();
        selected = deb.app;
        reviewed = deb;
        details = deb.preview;
        inspecting = false;
        render();
        previewCapture(name);
        if (!details.canInstall()) {
            ok &= !installDialog(this,deb.app,details);
            clearSelection();
            render();
            return;
        }
        QTimer::singleShot(45,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            ok &= dialog->findChild<QPushButton *>("technicalDetails") != nullptr;
            QStringList labels;
            for (auto item : dialog->findChildren<QLabel *>())
                if (item->isVisible()) labels << item->text();
            ok &= !labels.contains(details.summary) && !labels.contains("Architecture") && !labels.contains("File size");
            if (!details.plan.downloadTotal.isEmpty()) ok &= labels.contains(details.plan.downloadTotal);
            if (!deb.digest.isEmpty()) ok &= labels.join(" ").contains("administrator");
            const auto updates = details.plan.upgrades.size();
            const auto extras = details.plan.additional.size();
            if (updates) ok &= labels.contains(updates > 3 ? QString::number(updates) + " packages to update" : "Updates");
            if (extras) ok &= labels.contains(extras > 3 ? QString::number(extras) + " additional packages" : "Also installs");
            for (auto field : dialog->findChildren<QWidget *>("detailValue"))
                ok &= field->height() >= field->heightForWidth(field->width());
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + "-install.png");
            dialog->reject();
        });
        ok &= !installDialog(this,deb.app,details);
        clearSelection();
        activateWindow();
        render();
    };
    verifyActions("actions");
    Store::Deb apt;
    apt.app.id = "example-player";
    apt.app.name = "Example Player";
    apt.app.arch = "amd64";
    apt.app.version = "2.0.1-2";
    apt.preview = Store::debianPreview({{"Version",apt.app.version},{"Size","1567200"},{"Installed-Size","4020"},
        {"Description","Play music and podcasts"},{"Maintainer","Example Team <team@example.org>"},
        {"Section","sound"},{"Depends","libaudio, libplayer (>= 2.0)"}});
    apt.preview.plan.checked = true;
    apt.preview.plan.additional = {"libaudio","libplayer"};
    apt.preview.plan.upgrades = {"player-data"};
    if (qEnvironmentVariableIsSet("STORE_TEST_APT")) {
        for (const auto &entry : std::as_const(catalog.apps)) {
            if (entry.source != Source::Apt || entry.id != "kate" || entry.installed) continue;
            showApp(entry,{},false);
            ok &= previews.waitForDone(25000);
            QApplication::processEvents();
            ok &= !inspecting && details.plan.checked;
            apt.app = entry;
            apt.preview = details;
            break;
        }
    }
    verifyDebian("apt-review",apt);
    auto verifyBrew = [&](const QString &name) {
        App formula;
        formula.name = formula.id = darkPreview ? "openssl@3" : "jq";
        formula.source = Source::Brew;
        clearSelection();
        selected = formula;
        inspecting = false;
        if (qEnvironmentVariableIsSet("STORE_TEST_BREW")) {
            showApp(formula,{},false);
            ok &= previews.waitForDone(24000);
            QApplication::processEvents();
            ok &= !inspecting && !details.summary.isEmpty() && !details.brew.cellar.isEmpty()
                && details.plan.checked && !details.brew.bottle.isEmpty();
        } else {
            details.summary = "Example command-line tool";
            details.version = "1.2.3";
            details.section = "homebrew/core";
            details.license = "MIT";
            details.brew.cellar = "/example/Cellar/" + formula.id;
            details.brew.architecture = "x86_64";
            details.brew.bottle = "Prebuilt package available";
            details.plan.checked = true;
            details.plan.additional = {"example-lib"};
            details.dependencies = "example-lib";
            render();
        }
        previewCapture(name);
        QTimer::singleShot(40,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto cancel = dialog->findChild<QPushButton *>("cancel");
            ok &= cancel && cancel->isDefault();
            ok &= dialog->findChild<QPushButton *>("technicalDetails") != nullptr;
            ok &= dialog->findChild<QPushButton *>("technicalDetails")->isVisible();
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + "-install.png");
            dialog->reject();
        });
        ok &= !installDialog(this,formula,details);
        auto standalone = details;
        standalone.plan = {};
        standalone.plan.checked = true;
        QTimer::singleShot(45,this,[&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) { ok = false; return; }
            auto scroll = dialog->findChild<QScrollArea *>();
            auto confirm = dialog->findChild<QPushButton *>("action");
            ok &= scroll && scroll->isVisible() && confirm && dialog->rect().contains(confirm->geometry());
            if (!saveDir.isEmpty()) ok &= dialog->grab().save(saveDir + "/" + name + "-standalone.png");
            QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
            QApplication::sendEvent(dialog,&enter);
            if (dialog->isVisible()) { ok = false; dialog->reject(); }
        });
        ok &= !installDialog(this,formula,standalone);
        busy("Installing " + formula.name,true,&formula);
        updateProgress({"Installing dependencies…"});
        ok &= changeButton && !changeButton->isEnabled() && changeButton->text() == "Installing…";
        updateTheme();
        ok &= changeButton && !changeButton->isEnabled() && stage->text().contains("Installing dependencies");
        ok &= capture(name + "-activity");
        busy({});
        ok &= changeButton && changeButton->isEnabled() && changeButton->text() == "Install";
        notice("Install failed.","Test error");
        ok &= !showDetails->isHidden() && !dismiss->isHidden() && progress->isHidden();
        dismiss->click();
        ok &= footer->isHidden();
        clearSelection();
        activateWindow();
        render();
    };
    verifyBrew("brew-preview");
    if (!requests.isEmpty() && !requests.first().first.isEmpty()) {
        auto deb = Store::inspectDeb(requests.first().first);
        ok &= deb.error.isEmpty();
        if (qEnvironmentVariableIsSet("STORE_TEST_APT")) {
            deb.preview.plan = Store::debianPlan(deb.app);
            ok &= deb.preview.plan.checked || !deb.preview.plan.blocked.isEmpty();
        }
        verifyDebian("local-review",deb);
        showApp(deb.app,deb);
        previewCapture("preview-local");
        back();
        forward();
        ok &= selected && reviewed.staging == deb.staging && reviewed.digest == deb.digest;
    }
    if (qEnvironmentVariableIsSet("STORE_TEST_LIVE")) {
        for (const auto &id : {"kate","org.kde.kate"}) {
            for (const auto &app : std::as_const(catalog.apps)) {
                if (app.installed || app.id != id || (app.source == Source::Flatpak && !app.ref.endsWith("/stable"))) continue;
                showApp(app);
                ok &= previews.waitForDone(16000);
                QApplication::processEvents();
                ok &= previews.waitForDone(7000);
                QApplication::processEvents();
                ok &= !inspecting && !details.downloadSize.isEmpty() && !details.about.isEmpty();
                if (app.source == Source::Flatpak)
                    ok &= !screenshot.isNull() && !details.permissions.isEmpty() && !details.release.isEmpty();
                previewCapture("preview-" + app.id);
                break;
            }
        }
    }
    if (!selected) {
        App sample;
        sample.source = Source::File;
        sample.name = "Example";
        sample.id = "example";
        sample.arch = "amd64";
        Store::Deb package;
        package.preview.version = "1.2.3";
        package.preview.about = "Test application for the offline package review.";
        package.preview.downloadSize = "1.2 MB";
        package.preview.installedSize = "3.5 MB";
        package.preview.dependencies = "example-data";
        App earlier;
        earlier.source = Source::Brew;
        earlier.id = earlier.name = "--invalid-id";
        showApp(earlier);
        showApp(sample,package);
        ok &= previews.waitForDone(10000);
        QApplication::processEvents();
        ok &= selected && selected->id == sample.id && details.version == "1.2.3";
        previewCapture("preview-offline");
        const auto overview = scrollArea->findChild<QHBoxLayout *>("productOverview");
        ok &= overview && overview->count() == 1 && overview->geometry().height() < 130;
        const auto facts = scrollArea->findChild<QVBoxLayout *>("productFacts");
        ok &= overview && facts && overview->geometry().top() <
              facts->parentWidget()->mapTo(overview->parentWidget(),QPoint()).y();
    }
    darkPreview = true;
    updateTheme();
    resize(minimumSize());
    verifyContrast();
    previewCapture("preview-narrow");
    verifyActions("actions-dark");
    verifyDebian("apt-review-dark",apt);
    verifyBrew("brew-preview-dark");
    resize(1120,770);
    navigate(Filter::Discover);
    updateTheme();
    ok &= capture("dark");
    verifyAbout("about-dark");
    verifySources("sources-dark");
    verifyBatch("batch-dark");
    verifyDialog("confirmation-dark");
    verifyInstall("install-dark");
    verifyRemoval("remove-dark",true,RemovalChoice::RemoveAndTrash);
    verifySidebar();
    resize(minimumSize());
    ok &= capture("narrow");
    verifySetup("-dark");
    navigate(Filter::Updates);
    ok &= capture("updates-dark");
    verifyUpdates();
    navigate(Filter::Installed);
    ok &= capture("installed-dark");
    verifyListReturn("installed-back-dark");
    if (model && model->rowCount()) {
        auto a = model->app(0);
        for (const auto &app : std::as_const(catalog.apps))
            if (app.installed && app.source == Source::Flatpak) { a = app; break; }
        showApp(a);
        ok &= pool.waitForDone(10000);
        QApplication::processEvents();
        ok &= !inspecting && selected && selected->key() == a.key();
        resize(1080,800);
        ok &= capture("detail");
    }
    {
        // Exercise the production dispatcher and Activity window without
        // touching a real provider, history file, or notification service.
        App editor;
        editor.id = "org.example.QueueEditor";
        editor.name = "Editor";
        editor.source = Source::Flatpak;
        editor.arch = "aarch64";
        editor.scope = "user";
        editor.origin = "fixture";
        editor.installed = true;
        editor.version = "1";
        editor.next = "2";
        editor.ref = editor.id + "/aarch64/stable";
        auto player = editor;
        player.id = "org.example.QueuePlayer";
        player.ref = player.id + "/aarch64/stable";
        player.name = "Player";
        catalog.apps.append(player);
        simulateJob = [player](const Job &job) {
            return job.app.id == player.id ? Result{false,"The source is offline."} : Result{true,{}};
        };
        auto finish = [&] {
            for (int attempts = 0; queue.current && attempts < 8; ++attempts) {
                ok &= pool.waitForDone(5000);
                QApplication::processEvents();
            }
            ok &= !queue.current && queue.pending.isEmpty() && !loading;
        };
        enqueue({Job{editor,Action::Update},Job{player,Action::Update},Job{editor,Action::Update}});
        finish();
        ok &= failures.size() == 1 && log.records.size() == 2 && statusMessage.startsWith("1 completed, 1 failed");
        QTimer::singleShot(80,this,[&] {
            auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!modal) { ok = false; return; }
            if (!saveDir.isEmpty()) ok &= modal->grab().save(saveDir + "/activity-dark.png");
            int playerRows = 0;
            for (auto caption : modal->findChildren<QLabel *>())
                if (caption->text().startsWith(player.name)) ++playerRows;
            ok &= playerRows == 1 && modal->findChild<QComboBox *>();
            auto retry = modal->findChild<QPushButton *>("retry");
            if (retry) retry->click();
            else { ok = false; modal->reject(); }
        });
        activityDialog();
        ok &= selected && selected->key() == player.key();
        simulateJob = [](const Job &) { return Result{true,{}}; };
        enqueue({Job{player,Action::Update}});
        finish();
        ok &= failures.isEmpty() && log.records.size() == 3 && completedUpdates.contains(player.updateId());
        simulateJob = {};
    }
    if (integrated) {
        auto close = centralWidget()->findChild<QAbstractButton *>("captionClose");
        if (close) close->click();
        ok &= !isVisible();
    }
    QCoreApplication::exit(ok ? 0 : 1);
}
