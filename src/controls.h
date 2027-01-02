#pragma once

#include "store.h"
#include <QLabel>
#include <QProgressBar>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QListView>
#include <QLineEdit>
#include <QAbstractScrollArea>
#include <functional>
#include <QPushButton>
#include <QVBoxLayout>

namespace Controls {
void installMenuHost();
QComboBox *picker();
QLineEdit *textField(QVBoxLayout *layout, const QString &label, const QString &value);
void useTextMenu(QWidget *widget);
bool alert(QDialog &dialog, QVBoxLayout *body, const QString &title, const QString &message, const QString &action, bool destructive);
QCheckBox *checkBox(const QString &title);
QWidget *document(const QString &message);
QWidget *detailValue(const QString &value);
QPushButton *disclosure(const QString &title);
QWidget *permissionIcon(const QString &icon);
void useLabel(QLabel *label, bool muted);
void usePanel(QWidget *panel);
void useList(QListView *list);
QPushButton *sidebar(const QString &title, const QString &icon);
QPushButton *collectionRow(const QString &title, const QString &caption, int index);
QPushButton *ratedAppRow(const Store::App &app, const QString &score, const QString &votes, qreal scale, const QImage &image = {});
void setPicture(QWidget *widget, const QPixmap &pixmap);
QPushButton *picture(const QPixmap &pixmap);

QWidget *arrows(const QString &previous, const QString &next, bool canBack, bool canForward,
                std::function<void()> back, std::function<void()> forward);
struct UpdateButtons {
    QWidget *group;
    QPushButton *check;
    QPushButton *preferences;
};
UpdateButtons updateButtons();
enum class HeaderAction { Refresh, Close };
QPushButton *headerButton(HeaderAction action);
QPushButton *button(const QString &text, const QString &kind);
QLineEdit *search(QVBoxLayout *layout, const QString &query);
QWidget *tabs(const QStringList &labels, std::function<void(int)> select);
void selectTab(QWidget *tabs, int index);
void useScrollBar(QAbstractScrollArea *area);
QProgressBar *progress();
}
