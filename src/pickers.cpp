#include "controls.h"
#include "glass.h"
#include "i18n.h"
#include "surface.h"
#include "design.h"
#include <QComboBox>

#ifdef STORE_CUTEFISH_CONTROLS
#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <ui/menu.h>
#include <QPointer>
#include <QScreen>
#include <ui/color_provider.h>
#include <ui/embedded_host.h>
#include <ui/keys.h>
#include <ui/row_combo_box.h>
#include <ui/theme.h>

namespace Controls {
namespace {

// Cutefish owns the menu, including layout, check marks, scrolling and input.
// Qt supplies the popup window and pointer grab for the embedded application.
class MenuWindow final : public QWidget {
    ui::EmbeddedWindow *popup;
    QTimer frame;
    bool placing = false;
    QSize glassSize;
    double glassRadius = 0;
    bool glassDark = false;
public:
    MenuWindow(QWidget *anchor, ui::EmbeddedWindow *menu)
        : QWidget(anchor,Qt::Popup | Qt::FramelessWindowHint), popup(menu) {
        setObjectName("cutefishMenu");
        setAccessibleName(anchor->accessibleName());
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_NoMouseReplay);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        frame.setSingleShot(true);
        connect(&frame,&QTimer::timeout,this,qOverload<>(&QWidget::update));
        popup->onRenderRequested = [this] { if (!frame.isActive()) frame.start(16); };
        popup->setScale(anchor->devicePixelRatioF());
        popup->setTranslucentSubpixelText(false);
    }

    void place() {
        if (!popup || placing) return;
        placing = true;
        const auto &where = popup->popupPlacement();
        auto anchor = parentWidget();
        const auto origin = anchor->mapToGlobal(QPoint());
        const auto room = anchor->screen()->availableGeometry();
        const int w = qMin(room.width(),qCeil(popup->size().width));
        const int h = qMin(room.height(),qCeil(popup->size().height));
        int x = origin.x() + qRound(where.anchorRect.x + where.offset.x);
        int y = origin.y() + qRound(where.anchorRect.bottom() + where.offset.y);
        if (where.flipY && y + h > room.bottom()+1 && origin.y()-room.top() > room.bottom()-y)
            y = origin.y() + qRound(where.anchorRect.y - where.offset.y) - h;
        x = qBound(room.left(),x,room.right()+1-w);
        y = qBound(room.top(),y,room.bottom()+1-h);
        setGeometry(x,y,w,h);
        popup->setPopupGeometry({double(x-origin.x()),double(y-origin.y()),double(w),double(h)});
        placing = false;
    }

    void detach() {
        popup->onRenderRequested = {};
        popup = nullptr;
        hide();
        deleteLater();
    }

protected:
    void hideEvent(QHideEvent *) override {
        // Qt dismisses a popup on an outside click. A native close has
        // already detached its surface before hiding the widget.
        glassSize = {};
        if (popup) popup->requestClose();
    }
    void paintEvent(QPaintEvent *) override {
        if (!popup) return;
        popup->setScale(devicePixelRatioF());
        const auto &pixels = popup->render();
        const auto body = popup->blurRect();
        const auto radius = popup->blurRadius();
        QPainter painter(this);
        // Pointer motion redraws the menu without changing its glass surface.
        const bool dark = ui::Theme::current().darkMode;
        if (glassSize != size() || glassRadius != radius || glassDark != dark) {
            glassSize = applyPopupGlass(windowHandle(),radius) ? size() : QSize{};
            glassDark = dark;
            glassRadius = radius;
        }
        if (glassSize.isEmpty()) {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor::fromRgba(ui::color(ui::ColorId::SecondBackground).argb()));
            painter.drawRoundedRect(QRectF(body.x,body.y,body.width,body.height),radius,radius);
        }
        QImage image(pixels.pixels,pixels.width,pixels.height,pixels.stride,QImage::Format_RGBA8888_Premultiplied);
        painter.drawImage(rect(),image);
    }
    void enterEvent(QEnterEvent *event) override {
        if (popup) popup->pointerEnter({event->position().x(),event->position().y()});
    }
    void leaveEvent(QEvent *) override { if (popup) popup->pointerLeave(); }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (popup) popup->pointerMove({event->position().x(),event->position().y()});
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (!rect().contains(event->pos())) { close(); return; }
        mouseMoveEvent(event);
        if (popup && event->button() == Qt::LeftButton) popup->pointerButton(ui::MouseButton::Left,true);
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        mouseMoveEvent(event);
        if (popup && event->button() == Qt::LeftButton) popup->pointerButton(ui::MouseButton::Left,false);
    }
    void wheelEvent(QWheelEvent *event) override {
        if (!popup) return;
        ui::ScrollEvent motion;
        motion.precise = !event->pixelDelta().isNull() || event->phase() != Qt::NoScrollPhase;
        motion.deltaY = motion.precise ? -event->pixelDelta().y() : -event->angleDelta().y()/3.0;
        motion.value120Y = motion.precise ? 0 : -event->angleDelta().y();
        motion.stop = event->phase() == Qt::ScrollEnd;
        motion.time = event->timestamp();
        popup->scroll(motion);
    }
    bool event(QEvent *event) override {
        if (popup && event->type() == QEvent::ShortcutOverride) {
            event->accept();
            return true;
        }
        return QWidget::event(event);
    }
    void keyPressEvent(QKeyEvent *event) override {
        if (!popup) return;
        ui::KeyEvent key;
        switch (event->key()) {
        case Qt::Key_Escape: close(); return;
        case Qt::Key_Up: key.key = ui::key::Up; break;
        case Qt::Key_Down: key.key = ui::key::Down; break;
        case Qt::Key_Home: key.key = ui::key::Home; break;
        case Qt::Key_End: key.key = ui::key::End; break;
        case Qt::Key_PageUp: key.key = ui::key::PageUp; break;
        case Qt::Key_PageDown: key.key = ui::key::PageDown; break;
        case Qt::Key_Return: case Qt::Key_Enter: key.key = ui::key::Return; break;
        case Qt::Key_Space: key.key = ui::key::Space; break;
        default:
            if (event->text().isEmpty()) return;
            key.key = event->text().front().toLower().unicode();
            key.text = event->text().toStdString();
        }
        key.repeat = event->isAutoRepeat();
        auto root = popup->popupParent();
        root->key(key,true);
        if (popup) root->key(key,false);
    }
};

class MenuHost final : public ui::EmbeddedHost {
    QHash<ui::EmbeddedWindow *,QPointer<MenuWindow>> menus;
public:
    QHash<ui::EmbeddedWindow *,QWidget *> anchors;
    void popupShown(ui::EmbeddedWindow *popup) override {
        auto anchor = anchors.value(popup->popupParent());
        if (!anchor) return;
        auto menu = new MenuWindow(anchor,popup);
        menus.insert(popup,menu);
        menu->place();
        menu->show();
        menu->setFocus(Qt::PopupFocusReason);
    }
    void popupRepositioned(ui::EmbeddedWindow *popup) override {
        if (auto menu = menus.value(popup)) menu->place();
    }
    void popupHidden(ui::EmbeddedWindow *popup) override {
        if (auto menu = menus.take(popup)) menu->detach();
    }
};
MenuHost menuHost;

// Keep Qt's input method, undo stack and clipboard actions. The Cutefish
// menu hosts the actions without ever showing the platform editor menu.
class TextMenu final : public QObject {
    ui::EmbeddedWindow surface;
    ui::Menu menu;
    std::unique_ptr<QMenu> actions;
public:
    TextMenu(QWidget *owner,QPoint point) : QObject(owner) {
        menuHost.anchors.insert(&surface,owner);
        surface.setScale(owner->devicePixelRatioF());
        surface.setSize({double(owner->width()),double(owner->height())});
        surface.setActive(true);
        surface.setKeyboardFocus(true);
        if (auto edit = qobject_cast<QLineEdit *>(owner)) {
            actions.reset(edit->createStandardContextMenu());
            for (auto action : actions->actions()) {
                if (action->isSeparator()) { menu.addSeparator(); continue; }
                if (!action->isVisible() || action->menu()) continue;
                const auto text = action->text().split('\t');
                const auto label = text.value(0).remove('&');
                const auto index = menu.addItem(label.toStdString(),[action] { action->trigger(); },
                                                text.value(1).toStdString());
                menu.setItemEnabled(index,action->isEnabled());
            }
        } else if (auto label = qobject_cast<QLabel *>(owner)) {
            const auto selection = label->selectedText();
            auto copy = menu.addItem(Koi::tr("Copy").toStdString(),[selection] {
                QApplication::clipboard()->setText(selection);
            },"Ctrl+C");
            menu.setItemEnabled(copy,!selection.isEmpty());
            menu.addItem(Koi::tr("Select All").toStdString(),[label] { label->setSelection(0,label->text().size()); });
        }
        menu.onClosed = [this] { deleteLater(); };
        menu.popup(&surface,{double(point.x()),double(point.y())});
    }
    ~TextMenu() override {
        menu.onClosed = {};
        menu.close();
        menuHost.anchors.remove(&surface);
    }
};

class Picker final : public QComboBox {
public:
    Picker() {
        connect(this,&QComboBox::currentIndexChanged,this,[this] { updateGeometry(); });
    }
    std::function<void(bool)> openMenu;
    std::function<void()> closeMenu;
    void showPopup() override { openMenu(false); }
    void hidePopup() override { closeMenu(); }
    QSize sizeHint() const override {
        return {qBound(80,fontMetrics().horizontalAdvance(currentText())+46,520),minimumHeight()};
    }
    QSize minimumSizeHint() const override { return {80,minimumHeight()}; }
protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) openMenu(false);
    }
    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Space || event->key() == Qt::Key_Return ||
            event->key() == Qt::Key_Enter || event->key() == Qt::Key_F4 ||
            event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) openMenu(true);
        else QComboBox::keyPressEvent(event);
    }
    void wheelEvent(QWheelEvent *event) override { event->ignore(); }
};

class PickerSurface final : public Surface {
public:
    explicit PickerSurface(Picker *picker)
        : Surface(picker,std::make_unique<ui::RowComboBox>(),2,false) {
        auto native = static_cast<ui::RowComboBox *>(control());
        menuHost.anchors.insert(&window,picker);
        picker->setFont(Design::font(12));
        picker->setFocusPolicy(Qt::StrongFocus);
        picker->setFixedHeight(qCeil(native->sizeHint().height)+4);
        picker->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
        prepare = [picker,native] {
            if (native->currentIndex() != picker->currentIndex())
                native->setCurrentIndex(picker->currentIndex());
        };
        auto sync = [picker,native] {
            std::vector<std::string> items;
            for (int i = 0; i < picker->count(); ++i) items.push_back(picker->itemText(i).toStdString());
            native->setItems(std::move(items));
            picker->updateGeometry();
        };
        connect(picker->model(),&QAbstractItemModel::rowsInserted,this,sync);
        connect(picker->model(),&QAbstractItemModel::rowsRemoved,this,sync);
        connect(picker->model(),&QAbstractItemModel::modelReset,this,sync);
        connect(picker->model(),&QAbstractItemModel::dataChanged,this,sync);
        native->onActivated = [picker](int index) {
            if (index < 0 || index >= picker->count()) return;
            picker->setCurrentIndex(index);
            Q_EMIT picker->activated(index);
        };
        picker->openMenu = [this,picker](bool keyboard) {
            if (!picker->isEnabled() || !picker->count()) return;
            picker->repaint();
            window.setKeyboardFocus(true);
            if (keyboard) {
                control()->setFocus(ui::FocusReason::Keyboard);
                ui::KeyEvent key;
                key.key = ui::key::Space;
                window.key(key,true);
                window.key(key,false);
            } else {
                window.pointerEnter({picker->width()*0.5,picker->height()*0.5});
                window.pointerButton(ui::MouseButton::Left,true);
                window.pointerButton(ui::MouseButton::Left,false);
            }
        };
        picker->closeMenu = [this] { window.closePopups(); };
    }
    ~PickerSurface() override {
        window.closePopups();
        menuHost.anchors.remove(&window);
    }
    bool eventFilter(QObject *object,QEvent *event) override {
        if (event->type() == QEvent::Enter) {
            auto pos = static_cast<QEnterEvent *>(event)->position();
            window.pointerEnter({pos.x(),pos.y()});
        }
        if (event->type() == QEvent::FocusIn) {
            const auto reason = static_cast<QFocusEvent *>(event)->reason();
            if (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason)
                window.pointerEnter({window.size().width/2,window.size().height/2});
        }
        if (event->type() == QEvent::FocusOut && !static_cast<QWidget *>(object)->underMouse())
            window.pointerLeave();
        if (event->type() == QEvent::Hide) window.closePopups();
        return Surface::eventFilter(object,event);
    }
};
}
}
#endif

namespace Controls {
void installMenuHost() {
#ifdef STORE_CUTEFISH_CONTROLS
    ui::EmbeddedWindow::setHost(&menuHost);
    initializePopupGlass();
#endif
}

void useTextMenu(QWidget *widget) {
#ifdef STORE_CUTEFISH_CONTROLS
    widget->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(widget,&QWidget::customContextMenuRequested,widget,[widget](QPoint point) {
        new TextMenu(widget,point);
    });
#else
    Q_UNUSED(widget);
#endif
}

QComboBox *picker() {
#ifdef STORE_CUTEFISH_CONTROLS
    auto picker = new Picker;
    new PickerSurface(picker);
    return picker;
#else
    return new QComboBox;
#endif
}
}
