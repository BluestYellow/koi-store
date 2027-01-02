#include "i18n.h"
#include "controls.h"
#include "design.h"
#include "surface.h"
#include <QApplication>
#include <QClipboard>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QStandardPaths>
#include <QStyle>

#ifdef STORE_CUTEFISH_CONTROLS
#include <ui/color_provider.h>
#include <ui/icon.h>
#include <ui/image_view.h>
#include <ui/label.h>
#include <ui/layout.h>
#include <ui/keys.h>
#include <ui/text_area.h>
#include <ui/list_view.h>
#include <ui/painter.h>
#endif

namespace Controls {
#ifdef STORE_CUTEFISH_CONTROLS
namespace {
using Id = ui::ColorId;

void pixels(ui::ImageView *view, const QPixmap &picture) {
    const auto image = picture.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) return;
    view->setPixels(image.width(),image.height(),reinterpret_cast<const uint32_t *>(image.constBits()),
                    image.bytesPerLine(),true,picture.devicePixelRatio());
}

// The embedded toolkit has no Wayland clipboard of its own. Let Qt publish
// only the text explicitly copied by the user.
class Document final : public Surface {
    ui::TextArea *text;
    bool scrollable;
public:
    Document(QWidget *host, std::unique_ptr<ui::TextArea> area, bool scroll = true)
        : Surface(host,std::move(area),0,false), text(static_cast<ui::TextArea *>(control())), scrollable(scroll) {
        host->setFocusPolicy(Qt::StrongFocus);
        host->setCursor(Qt::IBeamCursor);
        host->setMouseTracking(true);
    }
    bool eventFilter(QObject *object, QEvent *event) override {
        switch (event->type()) {
        case QEvent::Enter: {
            const auto at = static_cast<QEnterEvent *>(event)->position();
            window.pointerEnter({at.x(),at.y()});
            break;
        }
        case QEvent::MouseMove:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseButtonRelease: {
            forwardPointer(window,*static_cast<QMouseEvent *>(event));
            return true;
        }
        case QEvent::Wheel: {
            if (!scrollable) return false;
            window.scroll(scrollEvent(*static_cast<QWheelEvent *>(event)));
            return true;
        }
        case QEvent::KeyPress: {
            auto key = static_cast<QKeyEvent *>(event);
            if (key->matches(QKeySequence::SelectAll)) { text->selectAll(); return true; }
            if (key->matches(QKeySequence::Copy)) {
                if (text->hasSelection()) QApplication::clipboard()->setText(QString::fromStdString(text->selectedText()));
                return true;
            }
            ui::KeyEvent input;
            switch (key->key()) {
            case Qt::Key_Left: input.key = ui::key::Left; break;
            case Qt::Key_Right: input.key = ui::key::Right; break;
            case Qt::Key_Up: input.key = ui::key::Up; break;
            case Qt::Key_Down: input.key = ui::key::Down; break;
            case Qt::Key_Home: input.key = ui::key::Home; break;
            case Qt::Key_End: input.key = ui::key::End; break;
            case Qt::Key_PageUp: input.key = ui::key::PageUp; break;
            case Qt::Key_PageDown: input.key = ui::key::PageDown; break;
            default: return false;
            }
            if (key->modifiers() & Qt::ShiftModifier) input.modifiers |= ui::ShiftModifier;
            if (key->modifiers() & Qt::ControlModifier) input.modifiers |= ui::ControlModifier;
            window.key(input,true);
            window.key(input,false);
            return true;
        }
        default: break;
        }
        return Surface::eventFilter(object,event);
    }
};

class Panel final : public ui::View {
    void paint(ui::Painter &p) override {
        const auto &t = ui::Theme::current();
        p.fillRoundedRect(localRect(),t.bigRadius,ui::color(t.darkMode ? Id::SecondBackground : Id::Background));
    }
};

// Cutefish supplies the list, layout and child views. The application supplies
// the data and the same row states for sidebar, catalog and Discover entries.
class Entry : public ui::Row {
    bool selected = false, hovered = false, focused = false;
public:
    Entry() { setSpacing(ui::Theme::current().mediumSpacing); }
    void state(bool active, bool hover, bool focus) {
        if (selected == active && hovered == hover && focused == focus) return;
        selected = active;
        hovered = hover;
        focused = focus;
        requestPaint();
    }
protected:
    void paint(ui::Painter &p) override {
        const auto &theme = ui::Theme::current();
        if (selected || hovered)
            p.fillRoundedRect(localRect(),theme.mediumRadius,ui::color(selected ? Id::ItemPressed : Id::RowComboBoxHovered));
        if (focused)
            p.strokeRoundedRect(localRect(),theme.mediumRadius,ui::color(Id::ButtonFocusRing),p.borderWidth(2));
    }
};

void attachEntry(QPushButton *host, std::unique_ptr<Entry> entry, bool highlightChecked = true, ui::Label *caption = nullptr) {
    auto row = entry.get();
    auto surface = new Surface(host,std::move(entry),0,false);
    surface->bind(host,row);
    surface->prepare = [host,row,highlightChecked,caption,current=host->text()]() mutable {
        if (caption && current != host->text()) {
            current = host->text();
            caption->setText(current.toStdString());
            host->setAccessibleName(current);
        }
        row->state((highlightChecked && host->isChecked()) || host->isDown(),host->underMouse(),host->hasFocus());
    };
    host->setAttribute(Qt::WA_Hover);
    host->setMouseTracking(true);
}

class SidebarIcon final : public ui::View {
    ui::Color tile;
    std::string artwork;
public:
    SidebarIcon(ui::Color background, const QString &asset, const std::string &fallback)
        : tile(background) {
        if (!asset.isEmpty()) {
            artwork = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
                "cutefish-settings/images/sidebar/dark/" + asset + ".svg").toStdString();
        }
        if (fallback == "utilities-terminal")
            artwork = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
                "icons/Cutefish/actions/22/utilities-terminal.svg").toStdString();
        if (!artwork.empty()) return;
        if (fallback == "folder" || fallback == "grid" || fallback == "refresh" || fallback == "search") {
            auto icon = addChild<ui::Icon>(fallback,16);
            icon->setColor(ui::Color::rgb(0xffffff));
        } else {
            auto icon = addChild<ui::ThemeIcon>(fallback,16);
            icon->setThemeSize(22);
            icon->setColor(ui::Color::rgb(0xffffff));
        }
    }
    ui::SizeF sizeHint() const override { return {24,24}; }
    void layout() override {
        for (const auto &child : children()) child->setGeometry({4,4,16,16});
    }
    void paint(ui::Painter &p) override {
        p.fillRoundedRect(localRect(),ui::Theme::current().smallSpacing,tile);
        if (!artwork.empty()) p.drawSvg(artwork,{4,4,16,16},ui::Color::rgb(0xffffff));
    }
};

class AppEntry final : public Entry {
    ui::ImageView *icon;
    ui::Label *name, *summary, *metaTitle, *metaDetail;
public:
    AppEntry() {
        auto &t = ui::Theme::current();
        setMargins({t.largeSpacing,0,t.largeSpacing,0});
        icon = addChild<ui::ImageView>();
        icon->setFillMode(ui::ImageView::FillMode::PreserveAspectFit);
        icon->setSmooth(true);
        icon->setLayoutHints({.preferredWidth=36,.preferredHeight=36,.margins={}});
        auto copy = addChild<ui::Column>();
        copy->setLayoutHints({.fillWidth=true,.margins={}});
        copy->setSpacing(t.smallSpacing/2);
        name = copy->addChild<ui::Label>();
        name->setWeight(500);
        name->setSubpixelAntialiasing(false);
        summary = copy->addChild<ui::Label>();
        summary->setColor(Id::DisabledText);
        summary->setSubpixelAntialiasing(false);
        for (auto line : {name,summary}) line->setLayoutHints({.fillWidth=true,.margins={}});
        auto meta = addChild<ui::Column>();
        meta->setSpacing(t.smallSpacing/2);
        metaTitle = meta->addChild<ui::Label>();
        metaDetail = meta->addChild<ui::Label>();
        for (auto line : {metaTitle,metaDetail}) {
            line->setLayoutHints({.alignment=ui::Alignment::End,.margins={}});
            line->setColor(Id::DisabledText);
            line->setSubpixelAntialiasing(false);
        }
        addChild<ui::Icon>("chevron-right",16)->setColor(Id::DisabledText);
    }
    void bind(const Store::App &app, qreal scale, const QString &score = {}, const QString &votes = {},
              const QPixmap &picture = {}) {
        pixels(icon,picture.isNull() ? Design::artwork(app,36,scale) : picture);
        name->setText(app.name.toStdString());
        auto sub = Design::summary(app);
        if (sub.isEmpty()) sub = !score.isEmpty() ? app.provider() : app.runtime.isEmpty() ? app.version : app.id;
        summary->setText(sub.toStdString());
        if (!app.next.isEmpty() && score.isEmpty()) {
            metaTitle->setColor(Id::DisabledText);
            metaDetail->setColor(Id::Highlight);
            metaTitle->setText(app.updateCategory().toStdString());
            metaDetail->setText((app.provider() + " · " + Koi::tr("Update")).toStdString());
        } else if (app.source == Store::Source::Brew) {
            metaTitle->setText(app.provider().toStdString());
            const auto status = app.installed ? Koi::tr("Installed %1").arg(app.version) : Koi::tr("Available");
            metaDetail->setText((app.next.isEmpty() ? status : app.version + " → " + app.next).toStdString());
            metaDetail->setColor(app.next.isEmpty() ? Id::DisabledText : Id::Highlight);
        } else if (!score.isEmpty()) {
            metaTitle->setText(score.toStdString());
            metaTitle->setColor(Id::Text);
            metaDetail->setText(votes.toStdString());
        } else {
            metaTitle->setText(app.provider().toStdString());
            metaDetail->setText((!app.next.isEmpty() ? Koi::tr("Update") : app.installed ? Koi::tr("Installed") : app.toolkitEstimate()).toStdString());
            metaDetail->setColor(app.next.isEmpty() ? Id::DisabledText : Id::Highlight);
        }
    }
};
}
#endif

QPushButton *disclosure(const QString &title) {
    auto host = new QPushButton(title);
    host->setCheckable(true);
    host->setAutoDefault(false);
    host->setFont(Design::font(13,QFont::DemiBold));
    host->setMinimumHeight(qMax(32,host->fontMetrics().height()+12));
#ifdef STORE_CUTEFISH_CONTROLS
    auto entry = std::make_unique<Entry>();
    const auto inset = ui::Theme::current().smallSpacing;
    entry->setMargins({inset,0,inset,0});
    auto text = entry->addChild<ui::Label>(title.toStdString());
    text->setFontSize(host->font().pixelSize());
    text->setWeight(host->font().weight());
    text->setSubpixelAntialiasing(false);
    text->setLayoutHints({.fillWidth=true,.margins={}});
    auto arrow = entry->addChild<ui::Icon>("chevron-right",16);
    attachEntry(host,std::move(entry),false);
    QObject::connect(host,&QPushButton::toggled,host,[arrow](bool open) {
        arrow->setIconName(open ? "chevron-down" : "chevron-right");
    });
#else
    auto updateIcon = [host](bool open) {
        host->setIcon(host->style()->standardIcon(open ? QStyle::SP_ArrowDown : QStyle::SP_ArrowRight));
    };
    updateIcon(false);
    QObject::connect(host,&QPushButton::toggled,host,updateIcon);
#endif
    return host;
}

QWidget *permissionIcon(const QString &icon) {
    auto image = new QLabel;
    image->setFixedSize(20,20);
#ifdef STORE_CUTEFISH_CONTROLS
    auto artwork = std::make_unique<ui::ThemeIcon>(icon.toStdString(),20);
    // Use full-color device and folder artwork on either dialog background.
    artwork->setThemeSize(32);
    new Surface(image,std::move(artwork),0,false);
#else
    image->setPixmap(QIcon::fromTheme(icon,image->style()->standardIcon(QStyle::SP_MessageBoxInformation)).pixmap(20,20));
#endif
    return image;
}

namespace {
// Long identifiers must wrap without inserting characters into copied text.
#ifdef STORE_CUTEFISH_CONTROLS
class DetailValue final : public QWidget {
    ui::TextArea *text;
public:
    explicit DetailValue(const QString &value) {
        auto area = std::make_unique<ui::TextArea>(value.toStdString());
        text = area.get();
        text->setFontSize(Design::font(12).pixelSize());
        text->setReadOnly(true);
        text->setPadding({});
        text->setFrameVisible(false);
        text->setWrapMode(ui::TextArea::WrapMode::Wrap);
        text->setCursorPosition(0);
        new Document(this,std::move(area),false);
        QSizePolicy policy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }
    int heightForWidth(int width) const override { return qCeil(text->heightForWidth(qMax(1,width))); }
};
#else
class DetailValue final : public QTextEdit {
public:
    explicit DetailValue(const QString &value) {
        setFont(Design::font(12));
        setReadOnly(true);
        setTabChangesFocus(true);
        setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFrameStyle(QFrame::NoFrame);
        document()->setDocumentMargin(0);
        setPlainText(value);
        QSizePolicy policy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }
    QSize minimumSizeHint() const override { return {0,fontMetrics().height()+2}; }
    QSize sizeHint() const override { return minimumSizeHint(); }
    int heightForWidth(int width) const override {
        document()->setTextWidth(qMax(1,width-2));
        return qCeil(document()->size().height())+2;
    }
};

#endif
}

QWidget *detailValue(const QString &value) {
    auto text = new DetailValue(value);
    text->setAccessibleName(value);
    text->setObjectName("detailValue");
    return text;
}

QWidget *document(const QString &message) {
#ifdef STORE_CUTEFISH_CONTROLS
    auto host = new QWidget;
    auto area = std::make_unique<ui::TextArea>(message.toStdString());
    area->setReadOnly(true);
    area->setFrameVisible(false);
    area->setWrapMode(ui::TextArea::WrapMode::Wrap);
    area->setCursorPosition(0);
    host->setFixedSize(408,qBound(60,qCeil(area->heightForWidth(408))+8,320));
    host->setAccessibleName(message);
    new Document(host,std::move(area));
#else
    auto host = new QPlainTextEdit;
    host->setReadOnly(true);
    host->setPlainText(message);
    host->setFixedSize(408,320);
#endif
    host->setObjectName("document");
    return host;
}

void usePanel(QWidget *panel) {
#ifdef STORE_CUTEFISH_CONTROLS
    new Surface(panel,std::make_unique<Panel>(),0,false);
#else
    Q_UNUSED(panel);
#endif
}

void useLabel(QLabel *host, bool muted) {
#ifdef STORE_CUTEFISH_CONTROLS
    auto native = std::make_unique<ui::Label>(host->text().toStdString());
    if (muted) native->setColor(Id::DisabledText);
    auto label = native.get();
    label->setSubpixelAntialiasing(false);
    auto surface = new Surface(host,std::move(native),0,false);
    surface->prepare = [host,label,muted,current=host->text()]() mutable {
        if (host->text() != current) {
            current = host->text();
            label->setText(current.toStdString());
        }
        if (muted && host->window()->windowType() == Qt::Dialog) {
            static const auto secondary = ui::withAlpha(Id::Text,0.72);
            label->setColor(secondary);
        }
        label->setFontSize(host->font().pixelSize());
        label->setWeight(host->font().weight());
        label->setWrap(host->wordWrap());
        const auto alignment = host->alignment();
        using Align = ui::Label::TextAlignment;
        label->setTextAlignment(alignment & Qt::AlignRight ? Align::Right :
                                alignment & Qt::AlignHCenter ? Align::Center : Align::Left);
        label->setVerticallyCentered(alignment & Qt::AlignVCenter);
    };
#else
    Q_UNUSED(host);
    Q_UNUSED(muted);
#endif
}

QPushButton *sidebar(const QString &title, const QString &icon) {
    auto b = new QPushButton(QString(title).replace("&","&&"));
    b->setAccessibleName(title);
    b->setObjectName("nav");
    b->setFixedHeight(qMax(34,Design::rowHeight()-22));
    b->setFocusPolicy(Qt::TabFocus);
#ifdef STORE_CUTEFISH_CONTROLS
    auto entry = std::make_unique<Entry>();
    entry->setMargins({5,0,5,0});
    using namespace ui::accent;
    if (icon == "discover") entry->addChild<SidebarIcon>(blue,"globe","search");
    else if (icon == "installed") entry->addChild<SidebarIcon>(purple,"icontheme","grid");
    else if (icon == "sources") entry->addChild<SidebarIcon>(purple,"general","grid");
    else if (icon == "about") entry->addChild<SidebarIcon>(grey,"about","dialog-information");
    else if (icon == "activity") entry->addChild<SidebarIcon>(orange,"","document-open-recent");
    else if (icon == "updates") entry->addChild<SidebarIcon>(green,"softwareupdate","refresh");
    else if (icon == "flatpak") entry->addChild<SidebarIcon>(blue,"","package-x-generic-symbolic");
    else if (icon == "debian") entry->addChild<SidebarIcon>(red,"","package-x-generic-symbolic");
    else if (icon == "brew") entry->addChild<SidebarIcon>(orange,"","utilities-terminal");
    else entry->addChild<SidebarIcon>(grey,"","folder");
    auto caption = entry->addChild<ui::Label>(title.toStdString());
    caption->setLayoutHints({.fillWidth=true,.margins={}});
    attachEntry(b,std::move(entry),true,caption);
#else
    b->setIcon(b->style()->standardIcon(icon == "open" ? QStyle::SP_DirOpenIcon :
                                      icon == "about" ? QStyle::SP_MessageBoxInformation : QStyle::SP_FileIcon));
#endif
    return b;
}

QPushButton *collectionRow(const QString &title, const QString &caption, int index) {
    auto host = new QPushButton;
    host->setObjectName("collectionRow");
    host->setAccessibleName(title);
    host->setAccessibleDescription(caption);
    host->setFixedHeight(Design::rowHeight());
    host->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
#ifdef STORE_CUTEFISH_CONTROLS
    static const unsigned colors[] = {0x3478d5,0xde7735,0x318763,0x8753c5};
    static const char *icons[] = {"grid","grid","refresh","folder"};
    auto entry = std::make_unique<Entry>();
    const auto inset = ui::Theme::current().mediumSpacing;
    entry->setMargins({inset,0,inset,0});
    entry->addChild<SidebarIcon>(ui::Color::rgb(colors[index]),index == 1 ? "accounts" : "",icons[index]);
    auto lines = entry->addChild<ui::Column>();
    lines->setLayoutHints({.fillWidth=true,.margins={}});
    lines->setSpacing(2);
    auto name = lines->addChild<ui::Label>(title.toStdString());
    name->setWeight(500);
    auto detail = lines->addChild<ui::Label>(caption.toStdString());
    detail->setColor(Id::DisabledText);
    for (auto line : {name,detail}) {
        line->setLayoutHints({.fillWidth=true,.margins={}});
        line->setSubpixelAntialiasing(false);
    }
    entry->addChild<ui::Icon>("chevron-right",16)->setColor(Id::DisabledText);
    attachEntry(host,std::move(entry));
#else
    Q_UNUSED(index);
    host->setText(title + "\n" + caption);
    host->setIcon(host->style()->standardIcon(QStyle::SP_ArrowRight));
#endif
    return host;
}

QPushButton *ratedAppRow(const Store::App &source, const QString &score, const QString &votes, qreal scale,
                         const QImage &image) {
    // Keep the same artwork across partial catalog renders and late Flathub replies.
    auto app = source;
    app.flathub = false;
    QPixmap picture;
    if (!image.isNull()) {
        const int size = qRound(36 * scale);
        picture = QPixmap::fromImage(image.scaled(size,size,Qt::KeepAspectRatio,Qt::SmoothTransformation));
        picture.setDevicePixelRatio(scale);
    } else if (!app.icon.isEmpty() && !app.icon.startsWith('/')) {
        picture = QIcon::fromTheme(app.icon).pixmap(QSize(36,36),scale);
    }
    auto b = new QPushButton;
    b->setObjectName("appRow");
    b->setFixedHeight(Design::rowHeight());
    b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    const auto subtitle = score + "  ·  " + votes;
    b->setAccessibleName(app.name + " — " + subtitle + ". View details");
#ifdef STORE_CUTEFISH_CONTROLS
    auto entry = std::make_unique<AppEntry>();
    entry->setMargins({16,0,16,0});
    auto row = entry.get();
    const auto update = [=] { row->bind(app,scale,score,votes,picture); };
    attachEntry(b,std::move(entry));
#else
    const auto update = [=] {
        b->setText(app.name + " — " + subtitle + "  " + Design::summary(app));
        b->setIcon(picture.isNull() ? Design::artwork(app,36,scale) : picture);
    };
#endif
    update();
    if (picture.isNull()) QObject::connect(&Design::listings(),&Design::Listings::iconReady,b,[=](const QString &icon) {
        if (app.icon == icon) { update(); b->update(); }
    });
    return b;
}

void useList(QListView *list) {
#ifdef STORE_CUTEFISH_CONTROLS
    auto model = static_cast<Design::Model *>(list->model());
    auto viewport = list->viewport();
    auto native = std::make_unique<ui::ListView>();
    auto rows = native.get();
    rows->setRowHeight(Design::rowHeight());
    rows->setVerticalBarPolicy(ui::ScrollView::BarPolicy::AlwaysOff);
    rows->setElastic(false);
    rows->createItem = [] { return std::make_unique<AppEntry>(); };
    rows->bindItem = [model,viewport](ui::View *view,size_t i) {
        if (i < size_t(model->rowCount()))
            static_cast<AppEntry *>(view)->bind(model->app(int(i)),viewport->devicePixelRatioF());
    };
    rows->setRowCount(model->rowCount());
    auto surface = new Surface(viewport,std::move(native),0,false);
    QObject::connect(&Design::listings(),&Design::Listings::changed,surface,[rows,viewport] {
        rows->reload();
        viewport->update();
    });
    QObject::connect(&Design::listings(),&Design::Listings::iconReady,surface,[rows,viewport] {
        rows->reload();
        viewport->update();
    });
    QObject::connect(model,&QAbstractItemModel::modelReset,surface,[rows,model,viewport] {
        rows->setRowCount(model->rowCount());
        rows->reload();
        viewport->update();
    });
    // Keep Qt's accessible item model and keyboard selection. The toolkit
    // retains just the visible rows and follows the same pixel scroll offset.
    surface->prepare = [list,viewport,rows] {
        const int y = list->verticalScrollBar()->value();
        rows->setScrollPosition({0,double(y)});
        const int height = Design::rowHeight();
        const int hover = viewport->underMouse() ? list->indexAt(viewport->mapFromGlobal(QCursor::pos())).row() : -1;
        for (int i = y/height; i <= (y+viewport->height())/height && i < int(rows->rowCount()); ++i) {
            if (auto entry = static_cast<AppEntry *>(rows->itemForRow(i)))
                entry->state(list->selectionModel()->isRowSelected(i,{}),hover == i,false);
        }
    };
#else
    list->setIconSize({36,36});
    QObject::connect(&Design::listings(),&Design::Listings::iconReady,list->viewport(),qOverload<>(&QWidget::update));
    QObject::connect(&Design::listings(),&Design::Listings::changed,list->viewport(),qOverload<>(&QWidget::update));
#endif
}

void setPicture(QWidget *widget, const QPixmap &pixmap) {
    if (pixmap.isNull()) return;
#ifdef STORE_CUTEFISH_CONTROLS
    auto image = std::make_unique<ui::ImageView>();
    image->setFillMode(ui::ImageView::FillMode::PreserveAspectFit);
    image->setSmooth(true);
    pixels(image.get(),pixmap);
    if (auto old = widget->findChild<QObject *>("imageSurface",Qt::FindDirectChildrenOnly)) delete old;
    auto surface = new Surface(widget,std::move(image),0,false);
    surface->setObjectName("imageSurface");
#else
    if (auto b = qobject_cast<QPushButton *>(widget)) {
        b->setIcon(pixmap);
        b->setIconSize({320,200});
    } else if (auto label = qobject_cast<QLabel *>(widget)) {
        label->setPixmap(pixmap.scaled(label->size(),Qt::KeepAspectRatio,Qt::SmoothTransformation));
    }
#endif
    widget->update();
}

QPushButton *picture(const QPixmap &pixmap) {
    auto b = new QPushButton;
    b->setAccessibleName(Koi::tr("Enlarge screenshot"));
    b->setToolTip(Koi::tr("Enlarge screenshot"));
    b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    b->setFixedHeight(212);
    setPicture(b,pixmap);
    return b;
}
}
