#include "i18n.h"
#include "updatepolicy.h"
#include "window.h"
#include "controls.h"
#include "widgets.h"
#include <QApplication>
#include "chrome.h"
#include <QComboBox>
#include <QGridLayout>
#include <QScrollBar>
#include <QShortcut>
#include <QSettings>
#include <QStandardPaths>

using namespace Widgets;
using namespace Store;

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
            const bool changed = !data.summary.isEmpty() || !data.icon.isNull();
            Design::listings().insert(id,std::move(data));
            if (changed && selected && selected->flathub && selected->id == id) {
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

void Window::searchAsYouType() {
    if (section != Filter::Discover || selected || query.trimmed().isEmpty()) return render();
    // Keep the previous page inert until the current search finishes.
    searches.clear();
    async([data=catalog,text=query] { return data.search(Filter::Discover,text); },
          [this,serial=searchSerial](QList<int> matches) {
        if (serial == searchSerial) render(std::move(matches));
    },&searches);
}

void Window::updateSidebarCount() {
    for (auto &[filter,b] : navigation) {
        if (filter == Filter::Updates) {
            const auto count = catalog.search(Filter::Updates,{}).size();
            const auto title = count ? Koi::tr("Updates (%1)").arg(QLocale().toString(count)) : titleFor(filter);
            b->setText(title);
            b->setAccessibleName(title);
        }
    }
}

void Window::render(std::optional<QList<int>> matches) {
    debounce.stop();
    if (selected || section != Filter::Updates) checkOnEntry = false;
    if (checkOnEntry && catalogLoaded && !loading) startPageCheck(false);
    container->setEnabled(true);
    if (section == Filter::Flatpak && catalog.flatpaks) section = Filter::Discover;
    const auto scope = section == Filter::AllApps ? Koi::tr("Search this collection") :
        section == Filter::Installed ? Koi::tr("Search installed apps") :
        installedSection(section) ? Koi::tr("Search installed packages by name or description") :
        Koi::tr("Search apps, tools and libraries");
    search->setToolTip(scope);
    search->setAccessibleName(scope);
    ++searchSerial;
    searches.clear();
    changeButton = nullptr;
    dailyRotation.stop();
    picks = {};
    listingDelay.start();
    scrollArea = nullptr;
    restoreListFocus = list && list->hasFocus();
    if (list) {
        layout->removeWidget(list);
        list->hide();
    }
    const bool showTabs = !selected && installedSection(section);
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
    updateSidebarCount();
    for (auto &[filter,b] : navigation) {
        b->setChecked(section == filter || (section == Filter::AllApps && filter == Filter::Discover) || (filter == Filter::Installed && installedSection(section)));
    }
    auto header = Chrome::titleRegion(integrated);
    header->setObjectName("pageHeader");
    auto bar = new QHBoxLayout(header);
    const bool updates = !selected && section == Filter::Updates;
    if (!checkingSources.isEmpty()) footer->setVisible(!updates);
    bar->setContentsMargins(0,0,updates ? 6 : 0,0);
    header->setFixedHeight(40);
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
        auto actions = new QHBoxLayout;
        actions->setSpacing(4);
        bar->addLayout(actions);
        auto check = Controls::headerButton(Controls::HeaderAction::Refresh);
        check->setObjectName("checkUpdates");
        whenIdle(check,catalogLoaded);
        check->setAccessibleName(Koi::tr("Check for Updates"));
        check->setToolTip(Koi::tr("Check for Updates and refresh APT (F5)"));
        connect(check,&QPushButton::clicked,this,[this] { reload(true,true); });
        actions->addWidget(check);
        auto preferences = Controls::headerButton(Controls::HeaderAction::Preferences);
        preferences->setObjectName("updatePreferences");
        connect(preferences,&QPushButton::clicked,this,&Window::updateOptions);
        actions->addWidget(preferences);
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
                perform(tool,QT_TRANSLATE_NOOP("Koi","Update Homebrew"),Koi::tr("Updating Homebrew…"),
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
    const bool setup = section == Filter::Brew || section == Filter::Flatpak;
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
        if (restartNeeded) layout->addWidget(paragraph(Koi::tr("Restart your computer to finish applying updates."),false));
        updateSummary();
        if (catalog.search(Filter::Updates,{}).isEmpty()) return;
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
    if (matches) return showResults(std::move(*matches));
    auto filter = [data=catalog,section=section,ratings=ratings,collection=collection,query=query,order=order] {
        const static Ratings empty;
        if (section != Filter::AllApps) return data.search(section,query);
        auto indices = browse(data,ratings ? *ratings : empty,collection,query,QDate::currentDate());
        orderApps(indices,data,ratings ? *ratings : empty,order);
        return indices;
    };
    if (!query.trimmed().isEmpty() || (section == Filter::AllApps && (order != Order::Default || !collection.isEmpty()))) {
        auto pending = paragraph(Koi::tr("Searching…"));
        layout->addWidget(pending);
        async(filter,[this,serial=searchSerial,pending](QList<int> indices) {
            if (serial != searchSerial) return;
            layout->removeWidget(pending);
            pending->hide();
            pending->deleteLater();
            showResults(std::move(indices));
        },&searches);
    } else showResults(filter());
}

void Window::updateSummary() {
    const auto pending = catalog.pendingUpdates();
    const bool empty = pending.isEmpty();
    const bool checking = !checkingSources.isEmpty();
    const auto names = [](const auto &sources) {
        QStringList providers;
        if (sources.contains(Source::Apt)) providers << "APT";
        if (sources.contains(Source::Flatpak)) providers << "Flatpak";
        if (sources.contains(Source::Brew)) providers << "Homebrew";
        if (sources.contains(Source::AppImage)) providers << "AppImage";
        return providers.join(", ");
    };
    QString title, state;
    if (checking) {
        title = Koi::tr("Checking for updates…");
        const auto providers = names(checkingSources);
        state = empty ? providers : Koi::tr("Checking %1…").arg(providers);
    } else {
        if (!catalogLoaded) title = Koi::tr("Finding installed software…");
        else if (checked) title = Koi::tr("No updates available");
        else if (pageAttempted) title = Koi::tr("Update check incomplete");
        else title = Koi::tr("Ready to check for updates");
        if (pageAttempted && !checked) {
            const auto sources = names(catalog.incomplete);
            if (!empty) state = Koi::tr("Update check incomplete");
            if (!sources.isEmpty()) {
                if (!state.isEmpty()) state += "  ·  ";
                state += Koi::tr("Unavailable sources: %1").arg(sources);
            }
        }
        if (lastCheck.isValid()) {
            if (!state.isEmpty()) state += "\n";
            state += Koi::tr("Last checked  ·  ") + lastCheck.toString("MMM d, yyyy h:mm AP");
            if (localApt && checked) state += Koi::tr("  ·  Local APT index");
        }
    }
    QHBoxLayout *summary = nullptr;
    QVBoxLayout *lines = nullptr;
    if (empty) {
        layout->addStretch();
        lines = layout;
    } else {
        summary = row(layout);
        summary->setContentsMargins(0,8,6,8);
        lines = new QVBoxLayout;
        lines->setSpacing(4);
        summary->addLayout(lines,1);
        title = pending.size() == 1 ? Koi::tr("1 update available") :
                Koi::tr("%1 updates available").arg(QLocale().toString(pending.size()));
    }
    auto heading = label(title,17,QFont::DemiBold);
    heading->setWordWrap(true);
    if (empty) heading->setObjectName("emptyTitle");
    lines->addWidget(heading,0,empty ? Qt::AlignCenter : Qt::AlignLeft);
    if (!state.isEmpty()) {
        auto caption = paragraph(state);
        if (empty) caption->setAlignment(Qt::AlignCenter);
        lines->addWidget(caption);
    }
    if (checking) {
        auto bar = Controls::progress();
        bar->setObjectName("updateProgress");
        bar->setAccessibleName(state);
        bar->setFixedWidth(220);
        const int completed = sourceCount - checkingSources.size();
        if (!completed) bar->setRange(0,0);
        else bar->setValue(100 * completed / sourceCount);
        lines->addSpacing(4);
        lines->addWidget(bar,0,empty ? Qt::AlignCenter : Qt::AlignLeft);
    }
    if (empty) {
        layout->addStretch();
        return;
    }
    auto review = button(Koi::tr("Update All…"),"action");
    whenIdle(review,catalogLoaded && std::any_of(pending.cbegin(),pending.cend(),
        [this](const App &app) { return catalog.canUpdate(app); }));
    review->setAccessibleName(Koi::tr("Review and select updates"));
    connect(review,&QPushButton::clicked,this,[this,pending] {
        if (loading || smoke) return;
        busy(Koi::tr("Comparing update permissions…"));
        async([pending,brew=catalog.brew] {
            return prepareUpdates(pending,brew);
        },[this](QList<App> items) {
            busy({});
            QList<Job> jobs;
            for (const auto &app : reviewUpdates(items)) jobs.emplaceBack(app,Action::Update);
            if (!jobs.isEmpty()) enqueue(jobs);
        });
    });
    summary->addWidget(review);
}

void Window::showResults(QList<int> indices) {
    const bool activate = focusResults;
    if (catalogLoaded || !indices.isEmpty()) focusResults = false;
    if (!query.trimmed().isEmpty() && section == Filter::Discover) {
        auto [apps,tools,libraries] = catalog.groupResults(indices);
        QList<QList<int> *> groups{&apps,&tools,&libraries};
        const QStringList labels{Koi::tr("Apps (%1)").arg(apps.size()),Koi::tr("Tools (%1)").arg(tools.size()),
                                 Koi::tr("Libraries (%1)").arg(libraries.size())};
        QList<int> visible;
        QStringList titles;
        int group = -1;
        for (int i = 0; i < groups.size(); ++i) {
            if (groups[i]->isEmpty()) continue;
            visible << i;
            titles << labels[i];
            if (i == searchGroup) group = i;
        }
        if (visible.size() > 1) {
            if (group < 0) {
                group = visible.first();
                for (auto i : visible) {
                    const auto &first = catalog.apps.at(groups[i]->first());
                    if (!first.id.compare(query.trimmed(),Qt::CaseInsensitive)) { group = i; break; }
                }
            }
            auto tabs = Controls::tabs(titles,[this,visible](int i) {
                resultKey.clear();
                searchGroup = visible.at(i);
                scrollPosition = 0;
                render();
            });
            Controls::selectTab(tabs,visible.indexOf(group));
            layout->addWidget(tabs,0,Qt::AlignHCenter);
            indices = std::move(*groups[group]);
        }
    }
    if (indices.isEmpty()) {
        auto empty = new QWidget;
        auto center = new QVBoxLayout(empty);
        center->addStretch();
        QString heading = Koi::tr("No matches"), info = Koi::tr("Try another name or search in Discover.");
        if (!catalogLoaded) {
            heading = query.trimmed().isEmpty() ? Koi::tr("Finding apps…") : Koi::tr("Searching…");
            info.clear();
        } else if (query.trimmed().isEmpty() && section == Filter::AllApps) {
            if (collection == "Popular Apps") {
                heading = Koi::tr("No ratings available");
                info = Koi::tr("Browse All Apps or check online content settings in Software Sources.");
            } else if (collection == "New Releases" || collection == "Recently Updated") {
                heading = Koi::tr("No recent releases");
                info = Koi::tr("No matching release dates are available. Choose another collection or All Apps.");
            } else {
                heading = Koi::tr("No apps available");
                info = Koi::tr("Try another collection or check Software Sources.");
            }
        } else if (query.trimmed().isEmpty() && installedSection(section)) {
            heading = Koi::tr("No installed items in this view");
            info = Koi::tr("Choose another installed category or browse Discover.");
        }
        auto title = label(heading,17,QFont::DemiBold);
        title->setObjectName("emptyTitle");
        center->addWidget(title,0,Qt::AlignCenter);
        auto msg = paragraph(info);
        msg->setAlignment(Qt::AlignCenter);
        center->addWidget(msg);
        center->addStretch();
        layout->addWidget(empty,1);
        return;
    }
    if (section != Filter::Updates) {
        const auto count = QLocale().toString(indices.size());
        const auto sortHint = installedSection(section) && (section != Filter::Installed || query.trimmed().isEmpty()) ? Koi::tr("  ·  Name A–Z") : QString();
        layout->addWidget(label(count + (indices.size()==1 ? Koi::tr(" result") : Koi::tr(" results")) + sortHint,12,QFont::Normal,true));
    }
    if (!resultView) {
        resultView = new QListView(container);
        resultView->setModel(new Design::Model(resultView));
        connect(resultView->selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex &index) {
            if (index.isValid() && model && list && list->isEnabled()) resultKey = model->app(index.row()).key();
        });
        Controls::useList(resultView);
        Controls::useScrollBar(resultView);
        resultView->setUniformItemSizes(true);
        resultView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        resultView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        resultView->setMouseTracking(true);
        connect(resultView,&QListView::clicked,this,[this](QModelIndex i) {
            if (list && list->isEnabled() && model && i.isValid() && i.model() == model && i.row() < model->rowCount()) showApp(model->app(i.row()));
        });
        new QShortcut(QKeySequence(Qt::Key_Return),resultView,[this] {
            if (list && list->isEnabled() && list->currentIndex().isValid()) showApp(model->app(list->currentIndex().row()));
        },Qt::WidgetShortcut);
        auto scroll = resultView->verticalScrollBar();
        connect(scroll,&QScrollBar::valueChanged,&listingDelay,qOverload<>(&QTimer::start));
        connect(scroll,&QScrollBar::rangeChanged,&listingDelay,qOverload<>(&QTimer::start));
    }
    list = resultView;
    model = static_cast<Design::Model *>(list->model());
    list->setAccessibleName(titleFor(section));
    const int restored = resultKey.isEmpty() ? -1 : indices.indexOf(catalog.find(resultKey));
    model->reset(&catalog,std::move(indices));
    layout->addWidget(list,1);
    list->show();
    if (restoreListFocus || activate) list->setFocus();
    if (restored >= 0) list->setCurrentIndex(model->index(restored));
    else if (activate) list->setCurrentIndex(model->index(0));
    else if (catalogLoaded) resultKey.clear();
    listingDelay.start();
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
    const auto path = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/discover.json";
    if (!smoke && !cacheRequested && !catalogLoaded && !catalog.monitorOnly) {
        cacheRequested = true;
        async([path] { return DiscoverCache::read(path,QDate::currentDate()); },
              [this](DiscoverCache cache) {
            if (cache.rows.isEmpty() || (catalogLoaded && ratings)) return;
            discoverCache = std::move(cache);
            if (!selected && section == Filter::Discover && query.isEmpty()) render();
        });
    }
    if (!ratings) requestRatings(false);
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
    auto all = button(Koi::tr("Show All Apps"));
    all->setObjectName("showAllApps");
    connect(all,&QPushButton::clicked,this,[this] { navigate(Filter::AllApps); });
    browseRow->addWidget(all);
    const bool cached = !catalogLoaded || !ratings;
    if (discoverCache.day.isValid() && discoverCache.day != now.date()) {
        discoverCache = {};
        savedCatalog = -1;
    }
    bool waitForIcons = false;
    if (!cached) {
        // Retain today's visible order only if every exact package still exists.
        const auto previous = discoverCache.resolve(catalog);
        if (previous) picks = *previous;
        else picks = Store::discoverApps(catalog,*ratings,now.date());
        if (!smoke && savedCatalog != catalogSerial) {
            savedCatalog = catalogSerial;
            if (!previous) discoverCache = {};
            // Resolve local artwork off the GUI thread before exposing new rows.
            async([data=catalog,selection=picks,day=now.date(),path] {
                auto snapshot = DiscoverCache::capture(data,selection,day);
                if (data.incomplete.isEmpty()) snapshot.save(path);
                return snapshot;
            },[this,serial=catalogSerial](DiscoverCache snapshot) {
                if (serial != catalogSerial) return;
                const bool waiting = !discoverCache.day.isValid();
                if (waiting) discoverCache = std::move(snapshot);
                if (waiting && !selected && section == Filter::Discover && query.isEmpty()) render();
            },&catalogs);
        }
        waitForIcons = !smoke && !discoverCache.day.isValid();
    }
    if ((cached && discoverCache.rows.isEmpty()) || waitForIcons) {
        auto indicator = Controls::progress();
        indicator->setObjectName("discoverLoading");
        indicator->setRange(0,0);
        indicator->setAccessibleName(Koi::tr("Loading recommendations…"));
        body->addWidget(paragraph(indicator->accessibleName()));
        body->addWidget(indicator);
        return;
    }
    const auto &visible = cached ? discoverCache.groups : picks;
    if (visible.local.isEmpty() && visible.top.isEmpty() && visible.daily.isEmpty() &&
        visible.creative.isEmpty() && visible.work.isEmpty())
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
            auto app = cached ? discoverCache.rows.at(index) : catalog.apps.at(index);
            const auto key = cached ? discoverCache.keys.at(index) : app.key();
            const auto score = !votesNeeded ? app.provider() : QString("★ %1").arg(rating.average,0,'f',2);
            const auto votes = !votesNeeded ? (app.installed ? Koi::tr("Installed") : app.toolkitEstimate()) : QLocale().toString(rating.count) + Koi::tr(" ratings");
            if (group->count()) group->addWidget(rule());
            const auto listing = app.flathub ? discoverCache.listings.value(app.id) : FlathubListing{};
            if (!listing.summary.isEmpty()) app.summary = listing.summary;
            auto entry = Controls::ratedAppRow(app,score,votes,devicePixelRatioF(),listing.icon);
            connect(entry,&QPushButton::clicked,this,[this,key] {
                if (!catalogLoaded) {
                    pendingDiscoverKey = key;
                    notice(Koi::tr("Loading app details…"));
                    return;
                }
                const auto i = catalog.find(key);
                if (i >= 0) showApp(catalog.apps.at(catalog.preferred(i)));
                else notice(Koi::tr("This application is not available in the current catalog."));
            });
            group->addWidget(entry);
        }
    };
    collection(Koi::tr("Explore the Catalog"),0,visible.local);
    collection(Koi::tr("Top-Rated Qt 6 Apps"),DiscoverPicks::topVotes,visible.top);
    collection(Koi::tr("Create and Edit"),DiscoverPicks::dailyVotes,visible.creative);
    collection(Koi::tr("Work and Learn"),DiscoverPicks::dailyVotes,visible.work);
    collection(Koi::tr("Today’s Qt 6 Picks"),DiscoverPicks::dailyVotes,visible.daily);
    sourceSuggestions(body);
}
