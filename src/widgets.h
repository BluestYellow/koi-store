#pragma once

#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

class QScrollArea;
namespace Store { struct App; struct Preview; struct PackageReview; struct RemovalReview; }

namespace Widgets {
enum class RemovalChoice { Cancel, Remove, RemoveAndTrash };
RemovalChoice removalDialog(QWidget *parent, const Store::App &app, const Store::RemovalReview &review);
bool cacheDialog(QWidget *parent, const Store::App &app, const QStringList &folders, qint64 bytes);
void packageSummary(QVBoxLayout *body, const Store::App &app, const Store::Preview &preview,
                    const Store::PackageReview &review);
QWidget *technicalDetails(const Store::PackageReview &review, const Store::Preview &preview);
QWidget *fileLocation(const QString &value, const QString &path);
void requireAccessConsent(QVBoxLayout *layout, QPushButton *confirm);
bool installDialog(QWidget *parent, const Store::App &app, const Store::Preview &preview);
int dialogWidth(const QWidget &parent, int base);
QVBoxLayout *dialogBody(QDialog &dialog, const QString &title, bool edgeToEdge = false);
QVBoxLayout *dialogBlock(QVBoxLayout *body);
QVBoxLayout *dialogScroll(QVBoxLayout *body, QScrollArea *area);
QHBoxLayout *dialogActions(QVBoxLayout *body);
bool messageDialog(QWidget *parent, const QString &title, const QString &message, const QString &action = {}, bool destructive = false);
QLabel *label(const QString &text, int pixels, int weight = QFont::Normal, bool muted = false);
QPushButton *button(const QString &text, const QString &kind = {});
QFrame *rule();
QHBoxLayout *row(QVBoxLayout *layout, int gap = 10);
QVBoxLayout *panel(QVBoxLayout *body);
QVBoxLayout *cardSection(QVBoxLayout *body, QLabel *title);
QLabel *paragraph(const QString &text, bool muted = true);
}
