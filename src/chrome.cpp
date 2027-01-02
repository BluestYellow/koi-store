#include "chrome.h"
#include <QAbstractButton>
#include <QApplication>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QWindow>
#ifdef STORE_CUTEFISH_CONTROLS
#include <ui/window_controls.h>
#include <ui/color_provider.h>
#include <ui/sidebar_divider.h>
#endif

namespace Chrome {
namespace {
void toggleMaximized(QWidget *window) {
    if (window->isMaximized() || window->isFullScreen()) window->showNormal();
    else window->showMaximized();
}

// Only the unoccupied parts of the header can initiate a window move.
// Keep double-clicks local until the pointer actually starts a drag.
class TitleRegion final : public QWidget {
    QPoint press;
    bool armed = false;
    void mousePressEvent(QMouseEvent *event) override {
        armed = event->button() == Qt::LeftButton;
        press = event->position().toPoint();
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (!armed || !(event->buttons() & Qt::LeftButton)) return;
        if ((event->position().toPoint() - press).manhattanLength() < QApplication::startDragDistance()) return;
        armed = false;
        if (auto handle = window()->windowHandle()) handle->startSystemMove();
    }
    void mouseReleaseEvent(QMouseEvent *) override { armed = false; }
    void mouseDoubleClickEvent(QMouseEvent *event) override {
        armed = false;
        if (event->button() == Qt::LeftButton && window()->windowType() != Qt::Dialog) toggleMaximized(window());
    }
};

// Use global pointer coordinates because the divider moves with the rail.
class Divider final : public QWidget {
    QWidget *rail;
    std::function<void(int)> finished;
#ifdef STORE_CUTEFISH_CONTROLS
    class Handle final : public cutefish::ui::SidebarDivider {
    public:
        Handle() : SidebarDivider(166,260,188) {}
        using SidebarDivider::pointerPress;
        using SidebarDivider::pointerMove;
        using SidebarDivider::pointerRelease;
    } handle;
#else
    int origin = 0;
#endif
public:
    Divider(QWidget *sidebar, std::function<void(int)> callback)
        : QWidget(sidebar->parentWidget()),rail(sidebar),finished(std::move(callback)) {
#ifdef STORE_CUTEFISH_CONTROLS
        setFixedWidth(Handle::kWidth);
        handle.onResized = [this](double width) { rail->setFixedWidth(qRound(width)); };
        handle.onFinished = [this](double width) {
            rail->setFixedWidth(qRound(width));
            finished(rail->width());
        };
#else
        setFixedWidth(9);
#endif
        setObjectName("sidebarDivider");
        setCursor(Qt::SplitHCursor);
        rail->installEventFilter(this);
    }
private:
    bool eventFilter(QObject *object,QEvent *event) override {
        if (event->type() == QEvent::Resize) {
            setGeometry(rail->width()-width()/2,0,width(),rail->height());
        }
        return QWidget::eventFilter(object,event);
    }
#ifdef STORE_CUTEFISH_CONTROLS
    void paintEvent(QPaintEvent *) override {
        namespace ui = cutefish::ui;
        auto color = QColor::fromRgba(ui::color(ui::ColorId::HeaderSeparator).argb());
        const qreal scale = devicePixelRatioF();
        color.setAlphaF(color.alphaF() * qMin(1.0,scale / 2));
        QPainter painter(this);
        painter.setPen(QPen(color,0));
        const qreal x = width()/2 - 0.5/scale;
        painter.drawLine(QLineF(x,0,x,height()));
    }
    cutefish::ui::PointerEvent pointer(QMouseEvent *event, int clicks = 1) const {
        const auto point = event->globalPosition();
        return {.position={point.x(),point.y()},.clickCount=clicks};
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton) return;
        handle.setSidebarWidth(rail->width());
        handle.pointerPress(pointer(event));
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (event->buttons() & Qt::LeftButton) handle.pointerMove(pointer(event));
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) handle.pointerRelease(pointer(event));
    }
    void mouseDoubleClickEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) handle.pointerPress(pointer(event,2));
    }
#else
    void mousePressEvent(QMouseEvent *event) override {
        origin = qRound(event->globalPosition().x()) - rail->width();
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (event->buttons() & Qt::LeftButton)
            rail->setFixedWidth(qBound(166,qRound(event->globalPosition().x())-origin,260));
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) finished(rail->width());
    }
    void mouseDoubleClickEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) rail->setFixedWidth(188);
    }
#endif
};

class ResizeGrip final : public QWidget {
    Qt::Edges edges;
public:
    ResizeGrip(QWidget *root, Qt::Edges sides, Qt::CursorShape cursor)
        : QWidget(root), edges(sides) {
        setCursor(cursor);
        root->installEventFilter(this);
        root->window()->installEventFilter(this);
        place();
    }

private:
    void place() {
        constexpr int margin = 5;
        const auto r = parentWidget()->rect();
        const bool horizontal = edges & (Qt::LeftEdge | Qt::RightEdge);
        const bool vertical = edges & (Qt::TopEdge | Qt::BottomEdge);
        const int x = edges.testFlag(Qt::LeftEdge) ? 0 :
            edges.testFlag(Qt::RightEdge) ? r.width() - margin : margin;
        const int y = edges.testFlag(Qt::TopEdge) ? 0 :
            edges.testFlag(Qt::BottomEdge) ? r.height() - margin : margin;
        setGeometry(x, y, horizontal ? margin : r.width() - 2*margin,
                    vertical ? margin : r.height() - 2*margin);
        setVisible(!window()->isMaximized() && !window()->isFullScreen());
        raise();
    }
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::Resize || event->type() == QEvent::WindowStateChange) place();
        return QWidget::eventFilter(object,event);
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && window()->windowHandle())
            window()->windowHandle()->startSystemResize(edges);
    }
};

#ifdef STORE_CUTEFISH_CONTROLS
namespace native = cutefish::ui::window_controls;

// Hit areas are independent accessible buttons. Paint the group in one
// pass so the toolkit can draw each plate's shadow outside its hit area.
class CaptionButton final : public QAbstractButton {
public:
    CaptionButton(QWidget *parent, const QString &name) : QAbstractButton(parent) {
        setFixedSize(native::kButton, native::kButton);
        setAccessibleName(name);
        setObjectName("caption" + name);
        setFocusPolicy(Qt::TabFocus);
        connect(this,&QAbstractButton::pressed,parent,[parent] { parent->update(); });
        connect(this,&QAbstractButton::released,parent,[parent] { parent->update(); });
    }
    void paintEvent(QPaintEvent *) override {
        if (!hasFocus()) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor::fromRgba(cutefish::ui::color(cutefish::ui::ColorId::ButtonFocusRing).argb()),2));
        p.drawEllipse(rect().adjusted(1,1,-1,-1));
    }
    void enterEvent(QEnterEvent *) override { parentWidget()->update(); }
    void leaveEvent(QEvent *) override { parentWidget()->update(); }
};

class CaptionGroup final : public QWidget {
    bool dark, colored;
    CaptionButton *buttons[3];
public:
    CaptionGroup(bool darkMode, bool useColor) : dark(darkMode), colored(useColor) {
        const int pitch = native::kButton + (colored ? native::kColoredSpacing : native::kSpacing);
        setFixedSize(2 * pitch + native::kButton + 2 * native::kShadowMargin, 40);
        buttons[0] = new CaptionButton(this,"Close");
        buttons[1] = new CaptionButton(this,"Minimize");
        buttons[2] = new CaptionButton(this,"Maximize");
        for (int i = 0; i < 3; ++i)
            buttons[i]->move(native::kShadowMargin + i*pitch, (height()-native::kButton)/2);
        connect(buttons[0],&QAbstractButton::clicked,this,[this] { window()->close(); });
        connect(buttons[1],&QAbstractButton::clicked,this,[this] { window()->showMinimized(); });
        connect(buttons[2],&QAbstractButton::clicked,this,[this] { toggleMaximized(window()); });
    }

private:
    void showEvent(QShowEvent *) override {
        window()->installEventFilter(this);
        updateState();
    }
    void updateState() {
        buttons[2]->setAccessibleName(window()->isMaximized() || window()->isFullScreen() ? "Restore" : "Maximize");
        update();
    }
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::WindowStateChange || event->type() == QEvent::ActivationChange)
            updateState();
        return QWidget::eventFilter(object,event);
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }
    void paintEvent(QPaintEvent *) override {
        const bool restore = window()->isMaximized() || window()->isFullScreen();
        const char *art[] = {"close","minimize",restore ? "restore" : "maximize"};
        QPainter painter(this);
        for (int i = 0; i < 3; ++i) {
            native::State state;
            state.artwork = art[i];
            state.colored = colored;
            state.dark = dark;
            state.active = isActiveWindow();
            state.hovered = colored ? underMouse() : buttons[i]->underMouse();
            state.pressed = buttons[i]->isDown();
            const auto bitmap = native::render(state,devicePixelRatioF());
            if (bitmap.isNull()) continue;
            QImage image(bitmap.constBits(),bitmap.width(),bitmap.height(),bitmap.stride(),
                         QImage::Format_ARGB32_Premultiplied);
            constexpr int pad = native::kShadowMargin;
            painter.drawImage(buttons[i]->geometry().adjusted(-pad,-pad,pad,pad), image);
        }
    }
};
#endif
}

bool supported(bool preview) {
#ifdef STORE_CUTEFISH_CONTROLS
    return preview || qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':').contains("Cutefish", Qt::CaseInsensitive)
        || qEnvironmentVariable("QT_QPA_PLATFORMTHEME") == "cutefish";
#else
    Q_UNUSED(preview);
    return false;
#endif
}

QWidget *titleRegion(bool integrated) {
    if (integrated) return new TitleRegion;
    return new QWidget;
}

QWidget *controls(bool dark, bool colored) {
    auto region = new TitleRegion;
    region->setObjectName("caption");
    auto row = new QHBoxLayout(region);
    row->setContentsMargins(3,0,0,0);
#ifdef STORE_CUTEFISH_CONTROLS
    row->addWidget(new CaptionGroup(dark,colored));
#else
    Q_UNUSED(dark);
    Q_UNUSED(colored);
#endif
    row->addStretch();
    return region;
}

void addSidebarDivider(QWidget *rail, std::function<void(int)> finished) {
    new Divider(rail,std::move(finished));
}

void addResizeGrips(QWidget *root) {
    new ResizeGrip(root, Qt::LeftEdge, Qt::SizeHorCursor);
    new ResizeGrip(root, Qt::RightEdge, Qt::SizeHorCursor);
    new ResizeGrip(root, Qt::TopEdge, Qt::SizeVerCursor);
    new ResizeGrip(root, Qt::BottomEdge, Qt::SizeVerCursor);
    new ResizeGrip(root, Qt::TopEdge | Qt::LeftEdge, Qt::SizeFDiagCursor);
    new ResizeGrip(root, Qt::TopEdge | Qt::RightEdge, Qt::SizeBDiagCursor);
    new ResizeGrip(root, Qt::BottomEdge | Qt::LeftEdge, Qt::SizeBDiagCursor);
    new ResizeGrip(root, Qt::BottomEdge | Qt::RightEdge, Qt::SizeFDiagCursor);
}
}
