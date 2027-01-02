#pragma once

#ifdef STORE_CUTEFISH_CONTROLS
#include <QFocusEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QTimer>
#include <ui/embedded_window.h>
#include <ui/scroll_bar.h>
#include <ui/view.h>

namespace Controls {
namespace ui = cutefish::ui;

// The embedded API owns this buffer until its next render. Paint synchronously.
inline void drawBuffer(QPainter &painter, const QRect &target, const auto &pixels) {
    if (!pixels.pixels || pixels.width <= 0 || pixels.height <= 0) return;
    const QImage image(pixels.pixels,pixels.width,pixels.height,pixels.stride,QImage::Format_RGBA8888_Premultiplied);
    painter.drawImage(target,image);
}

inline ui::ScrollEvent scrollEvent(const QWheelEvent &event) {
    ui::ScrollEvent motion;
    motion.precise = !event.pixelDelta().isNull() || event.phase() != Qt::NoScrollPhase;
    motion.deltaY = motion.precise ? -event.pixelDelta().y() : -event.angleDelta().y()/3.0;
    motion.value120Y = motion.precise ? 0 : -event.angleDelta().y();
    motion.stop = event.phase() == Qt::ScrollEnd;
    motion.time = event.timestamp();
    return motion;
}

inline void forwardPointer(ui::EmbeddedWindow &window,const QMouseEvent &event) {
    window.pointerMove({event.position().x(),event.position().y()});
    if (event.button() == Qt::LeftButton)
        window.pointerButton(ui::MouseButton::Left,event.type() != QEvent::MouseButtonRelease);
}

// Qt owns input, focus, accessibility and the application event loop. The same
// views as the desktop paint into a transparent buffer at the output scale.
class Surface : public QObject {
    QWidget *host;
    ui::View *view;
    int inset;
    QTimer frame;
    ui::ScrollBar *scroll = nullptr;
protected:
    ui::EmbeddedWindow window;
    ui::View *control() const { return view; }
public:
    std::function<void()> prepare;
    Surface(QWidget *widget, std::unique_ptr<ui::View> control, int margin, bool useHint = true)
        : QObject(widget), host(widget), view(control.get()), inset(margin) {
        auto root = std::make_unique<ui::View>();
        root->addChild(std::move(control));
        window.setHintedTextLayout(true);
        // Qt composites a single alpha channel for transparent child surfaces.
        window.setTranslucentSubpixelText(false);
        window.setBackgroundColor(ui::Color{0,0,0,0});
        window.setContentView(std::move(root));
        frame.setSingleShot(true);
        connect(&frame,&QTimer::timeout,host,qOverload<>(&QWidget::update));
        window.onRenderRequested = [this] { if (!frame.isActive()) frame.start(16); };
        host->installEventFilter(this);
        if (!useHint) return;
        const auto hint = view->sizeHint();
        host->setMinimumWidth(qCeil(hint.width) + 2*margin);
        host->setFixedHeight(qCeil(hint.height) + 2*margin);
    }
    ~Surface() override { window.onRenderRequested = {}; }

    void follow(QScrollBar *bar, ui::ScrollBar *native) {
        scroll = native;
        bar->setFixedWidth(ui::ScrollBar::thickness);
        bar->setMaximumHeight(QWIDGETSIZE_MAX);
        bar->setMinimumHeight(0);
        bar->setMouseTracking(true);
        scroll->onPositionRequested = [bar](double value) { bar->setValue(qRound(value)); };
        auto idle = new QTimer(this);
        idle->setSingleShot(true);
        connect(idle,&QTimer::timeout,this,[this] { scroll->setMoving(false); });
        connect(bar,&QScrollBar::valueChanged,this,[this,idle] {
            scroll->setMoving(true);
            idle->start(120);
        });
    }

    void bind(QAbstractButton *button, ui::View *target) {
        button->setFocusPolicy(Qt::TabFocus);
        if (button != host) button->installEventFilter(this);
        if (target) target->setEnabled(button->isEnabled());
        connect(button,&QPushButton::pressed,this,[this,button] {
            const auto center = button->mapTo(host,button->rect().center());
            window.pointerEnter({double(center.x()),double(center.y())});
            window.pointerButton(ui::MouseButton::Left,true);
        });
        connect(button,&QPushButton::released,this,[this,button] {
            window.pointerButton(ui::MouseButton::Left,false);
            if (!button->underMouse()) window.pointerLeave();
        });
    }

    void layoutControl() {
        window.setActive(host->isActiveWindow());
        window.setScale(host->devicePixelRatioF());
        window.setSize({double(host->width()),double(host->height())});
        view->setGeometry({double(inset),double(inset),double(host->width()-2*inset),
                           double(host->height()-2*inset)});
        if (prepare) {
            window.updateLayout();
            prepare();
        }
    }

    bool eventFilter(QObject *object, QEvent *event) override {
        auto widget = static_cast<QWidget *>(object);
        if (object == host && event->type() == QEvent::Paint) {
            if (auto label = qobject_cast<QLabel *>(host); label && label->hasSelectedText()) return false;
            if (scroll) {
                auto bar = static_cast<QScrollBar *>(host);
                scroll->setRange(bar->pageStep(),bar->maximum()+bar->pageStep(),bar->value());
            }
            layoutControl();
            QPainter painter(host);
            drawBuffer(painter,host->rect(),window.render());
            return true;
        }
        if (scroll && (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress ||
                       event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick)) {
            forwardPointer(window,*static_cast<QMouseEvent *>(event));
            return true;
        }
        switch (event->type()) {
        case QEvent::MouseButtonPress:
            if (object == host && view->acceptsFocus() && host->focusProxy())
                host->focusProxy()->setFocus(Qt::MouseFocusReason);
            break;
        case QEvent::ActivationChange: host->update(); break;
        case QEvent::EnabledChange:
            if (widget == host) view->setEnabled(widget->isEnabled());
            break;
        case QEvent::Enter: {
            if (widget == host && !scroll && !qobject_cast<QPushButton *>(host)) break;
            auto center = widget->mapTo(host,widget->rect().center());
            window.pointerEnter({double(center.x()),double(center.y())});
            break;
        }
        case QEvent::Leave: window.pointerLeave(); break;
        case QEvent::FocusIn:
            window.setKeyboardFocus(true);
            if (view->acceptsFocus()) {
                const auto reason = static_cast<QFocusEvent *>(event)->reason();
                const bool keyboard = reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason ||
                                      reason == Qt::ShortcutFocusReason;
                view->setFocus(keyboard ? ui::FocusReason::Keyboard : ui::FocusReason::Other);
            }
            break;
        case QEvent::FocusOut:
            // Each embedded window remembers its own focus ring after losing the keyboard.
            if (auto focused = window.focusView()) focused->setFocus(ui::FocusReason::Other);
            window.setKeyboardFocus(false);
            break;
        default: break;
        }
        return false;
    }
};

}
#endif
