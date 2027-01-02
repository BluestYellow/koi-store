#include "i18n.h"
#include "widgets.h"
#include "controls.h"
#include "chrome.h"
#include "design.h"
#include <QApplication>
#include <QMainWindow>
#include <QDialog>
#include <QLabel>
#include <QScreen>
#include <QScrollArea>
#ifdef STORE_CUTEFISH_CONTROLS
#include <QPainter>
#include <ui/color_provider.h>
#endif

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
#ifdef STORE_CUTEFISH_CONTROLS
    class Separator final : public QFrame {
        void paintEvent(QPaintEvent *) override {
            namespace ui = cutefish::ui;
            QPainter painter(this);
            painter.setPen(QPen(QColor::fromRgba(ui::color(ui::ColorId::Separator).argb()),0));
            painter.drawLine(0,0,width(),0);
        }
    };
    auto line = new Separator;
#else
    auto line = new QFrame;
#endif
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
    stack->setContentsMargins(16,12,16,12);
    stack->setSpacing(9);
    body->addWidget(box);
    return stack;
}

QVBoxLayout *cardSection(QVBoxLayout *body, QLabel *title) {
    auto section = new QVBoxLayout;
    section->setSpacing(8);
    body->addLayout(section);
    auto heading = row(section,0);
    heading->setContentsMargins(16,0,16,0);
    heading->addWidget(title);
    heading->addStretch();
    auto cards = new QVBoxLayout;
    cards->setSpacing(12);
    section->addLayout(cards);
    return cards;
}

int dialogWidth(const QWidget &parent, int base) {
    const int preferred = qMax(base,qRound(base*Design::font(13).pixelSize()/13.0));
    return qMin(preferred,parent.screen()->availableGeometry().width()-40);
}

QVBoxLayout *dialogBody(QDialog &dialog, const QString &title, bool edgeToEdge) {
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
        header->setObjectName("dialogHeader");
        header->setFixedHeight(42);
        auto row = new QHBoxLayout(header);
        row->setContentsMargins(5,0,5,0);
        row->setSpacing(0);
        auto close = Controls::closeButton();
        QObject::connect(close,&QPushButton::clicked,&dialog,&QDialog::reject);
        row->addWidget(close);
        auto caption = label(title,12,QFont::DemiBold);
        caption->setAlignment(Qt::AlignCenter);
        caption->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        row->addWidget(caption,1);
        row->addSpacing(close->width());
        outer->addWidget(header);
    }
    auto body = new QVBoxLayout;
    const int inset = edgeToEdge ? 0 : 16;
    body->setContentsMargins(inset,integrated ? 0 : 16,inset,16);
    body->setSpacing(16);
    outer->addLayout(body,1);
    return body;
}

// In a scrolling dialog the viewport reaches the window edge. Its content
// and fixed sections share the same inset as a regular dialog.
QVBoxLayout *dialogBlock(QVBoxLayout *body) {
    auto block = new QVBoxLayout;
    block->setContentsMargins(16,0,16,0);
    block->setSpacing(16);
    body->addLayout(block);
    return block;
}

QVBoxLayout *dialogScroll(QVBoxLayout *body, QScrollArea *area) {
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setStyleSheet("QScrollArea { background: transparent; border: none; }");
    Controls::useScrollBar(area);
    auto sheet = new QWidget;
    auto content = new QVBoxLayout(sheet);
    content->setContentsMargins(16,0,16,0);
    content->setSpacing(12);
    area->setWidget(sheet);
    sheet->setAutoFillBackground(false);
    body->addWidget(area,1);
    return content;
}

QHBoxLayout *dialogActions(QVBoxLayout *body) {
#ifdef STORE_CUTEFISH_CONTROLS
    constexpr int focusInset = 2;
#else
    constexpr int focusInset = 0;
#endif
    auto actions = row(body,8 - 2*focusInset);
    if (!body->contentsMargins().left())
        actions->setContentsMargins(16-focusInset,0,16-focusInset,0);
    return actions;
}

bool messageDialog(QWidget *parent, const QString &title, const QString &message, const QString &action, bool destructive) {
    QDialog dialog(parent->window());
    auto body = dialogBody(dialog,action.isEmpty() ? title : QApplication::applicationDisplayName());
    if (!action.isEmpty() && Controls::alert(dialog,body,title,message,action,destructive)) {
        if (auto header = dialog.findChild<QWidget *>("dialogHeader")) header->hide();
        dialog.setWindowTitle(title);
        return dialog.exec() == QDialog::Accepted;
    }
    dialog.setFixedWidth(dialogWidth(*parent,440));
    if (!action.isEmpty()) {
        auto heading = label(title,15,QFont::DemiBold);
        heading->setWordWrap(true);
        body->addWidget(heading);
    }
    body->addWidget(Controls::document(message));
    auto buttons = dialogActions(body);
    auto dismiss = button(action.isEmpty() ? Koi::tr("Done") : Koi::tr("Cancel"),"cancel");
    dismiss->setDefault(true);
    dismiss->setFocus();
    QObject::connect(dismiss,&QPushButton::clicked,&dialog,&QDialog::reject);
    buttons->addWidget(dismiss,1);
    if (!action.isEmpty()) {
        auto accept = button(action,destructive ? "remove" : "action");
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
