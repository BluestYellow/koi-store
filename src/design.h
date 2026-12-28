#pragma once

#include "store.h"
#include "flathub.h"
#include <QCache>
#include <QThreadPool>
#include <QAbstractListModel>
#include <QColor>
#include <QFont>
#include <QPixmap>

namespace Design {
// Presentation data is shared across views, independent of the package identity.
class Listings final : public QObject {
    Q_OBJECT
    QCache<QString,Store::FlathubListing> entries{128};
public:
    QCache<QString,QImage> icons{192};
    QSet<QString> pending;
    QThreadPool iconWorkers;
    Listings() { iconWorkers.setMaxThreadCount(2); }
    void requestIcon(const QString &name, const QString &key, bool cutefish);
    void clear() { entries.clear(); icons.clear(); }
    bool contains(const QString &id) const { return entries.contains(id); }
    void insert(const QString &id, Store::FlathubListing data);
    const Store::FlathubListing *get(const Store::App &app) const {
        return app.flathub ? entries.object(app.id) : nullptr;
    }
Q_SIGNALS:
    void changed(const QString &id);
    void iconReady(const QString &name);
};
Listings &listings();
QString summary(const Store::App &app);

struct Theme {
    QColor background, rail, panel, ink, muted, line, accent, tint, danger;
    bool dark = false, coloredControls = true;
};
double contrast(const QColor &first, const QColor &second);
Theme appearance(bool forceDark = false, bool ignoreSession = false, const QVariantMap &properties = {});
QString style(const Theme &t);
QFont font(int size, int weight = QFont::Normal);
QPixmap artwork(const Store::App &app, int size, qreal dpr = 1.0);

class Model final : public QAbstractListModel {
public:
    explicit Model(QObject *parent) : QAbstractListModel(parent) {}
    int rowCount(const QModelIndex & = {}) const override { return rows.size(); }
    QVariant data(const QModelIndex &index, int role) const override;
    void reset(const Store::Catalog *catalog, QList<int> indices);
    const Store::App &app(int row) const { return catalog->apps.at(rows.at(row)); }
private:
    const Store::Catalog *catalog = nullptr;
    QList<int> rows;
};

int rowHeight();
}
