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

int dialogWidth(const QWidget &parent, int base) {
    const int preferred = qMax(base,qRound(base*Design::font(13).pixelSize()/13.0));
    return qMin(preferred,parent.screen()->availableGeometry().width()-40);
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

bool messageDialog(QWidget *parent, const QString &title, const QString &message, const QString &action, bool destructive) {
    QDialog dialog(parent->window());
    auto body = dialogBody(dialog,action.isEmpty() ? title : QApplication::applicationDisplayName());
    if (!action.isEmpty() && Controls::alert(dialog,body,title,message,action,destructive))
        return dialog.exec() == QDialog::Accepted;
    dialog.setFixedWidth(dialogWidth(*parent,440));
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
