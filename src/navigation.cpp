#include "i18n.h"
#include "window.h"
#include "controls.h"
#include "widgets.h"
#include <QApplication>
#include "chrome.h"
#include <QScrollBar>
#include <QShortcut>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QSettings>

using namespace Widgets;
using namespace Store;

QString Window::titleFor(Filter section) {
    switch (section) {
    case Filter::Installed: case Filter::System: case Filter::Packages: return Koi::tr("Installed");
    case Filter::AllApps: return Koi::tr("All Apps");
    case Filter::Updates: return Koi::tr("Updates");
    case Filter::Flatpak: return Koi::tr("Flatpak");
    case Filter::Brew: return Koi::tr("Homebrew");
    default: return Koi::tr("Discover");
    }
}

bool Window::installedSection(Filter section) {
    return section == Filter::Installed || section == Filter::System || section == Filter::Packages;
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
        ++searchSerial;
        focusResults = false;
        resultKey.clear();
        query = text;
        searchGroup = -1;
        scrollPosition = 0;
        if (section == Filter::Updates || section == Filter::Flatpak || section == Filter::Brew) section = Filter::Discover;
        if (section == Filter::Discover && query.trimmed().isEmpty()) {
            debounce.stop();
            render();
        } else {
            container->setEnabled(false);
            debounce.start();
        }
    });
    connect(search,&QLineEdit::returnPressed,this,[this] {
        debounce.stop();
        focusResults = true;
        render();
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
    resultView = nullptr;
    list = nullptr;
    model = nullptr;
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

void Window::keyPressEvent(QKeyEvent *event) {
    // Focused controls handle their own shortcuts, navigation and text input first.
    const auto text = event->text();
    if (section == Filter::Discover && !selected && !search->hasFocus() &&
        !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) &&
        !text.isEmpty() && text.front().isPrint() && !text.front().isSpace()) {
        search->setFocus(Qt::ShortcutFocusReason);
        search->insert(text);
        event->accept();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

void Window::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::BackButton) back();
    else if (event->button() == Qt::ForwardButton) forward();
    else QMainWindow::mousePressEvent(event);
}

Window::Page Window::currentPage() const {
    return {section,query,selected ? selected->key() : QString(),collection,
            scrollArea ? scrollArea->verticalScrollBar()->value() : scrollPosition,reviewed,order,searchGroup,resultKey};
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
    focusResults = false;
    resultKey.clear();
    collection = topic;
    searchGroup = -1;
    order = Store::Order::Default;
    clearSelection();
    scrollPosition = 0;
    section = next;
    checkOnEntry = section == Filter::Updates && checkingSources.isEmpty();
    query.clear();
    search->clear();
    render();
    if (next == Filter::Discover) search->setFocus(Qt::OtherFocusReason);
}

void Window::travel(QList<Page> &from, QList<Page> &to) {
    if (from.isEmpty()) return;
    debounce.stop();
    to.append(currentPage());
    const auto page = from.takeLast();
    resultKey = page.resultKey;
    section = page.section;
    checkOnEntry = section == Filter::Updates && page.key.isEmpty() && checkingSources.isEmpty();
    focusResults = false;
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
    focusResults = !resultKey.isEmpty();
    render();
    if (list) list->setFocus();
}

void Window::back() { travel(past,future); }
void Window::forward() { travel(future,past); }

void Window::restoreScroll(QAbstractScrollArea *area) {
    if (area != resultView) Controls::useScrollBar(area);
    scrollArea = area;
    QTimer::singleShot(0,area,[area,value=scrollPosition] {
        area->verticalScrollBar()->setValue(value);
    });
}
