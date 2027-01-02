#pragma once
#include "appimage.h"
#include "store.h"
#include <QUrl>

namespace Store::Image {
struct Transfer {
    QUrl url;
    bool head = false;
    QIODevice *file = nullptr;
    qint64 limit = 2 << 20;
    ProgressCallback progress = {};
    std::stop_token stop = {};
};
struct Response {
    QByteArray data;
    qint64 size = -1;
    QString etag = {}, error = {};
};
using Fetch = std::function<Response(const Transfer &)>;
bool publicAddress(const QString &address);
bool allowedRedirect(const QUrl &from,const QUrl &to);
Response fetchHttps(const Transfer &request);
struct Check {
    Update offer;
    QString error;
};
Check resolve(const Entry &entry,const Fetch &fetch = fetchHttps,std::stop_token stop = {});
bool rejectedUpdate(const Entry &entry,const Update &offer);
void clearRejectedUpdate(const QString &id);
Result installUpdate(const App &app,const ProgressCallback &progress,std::stop_token stop,const Fetch &fetch = fetchHttps);
void checkUpdates(Catalog &catalog,const QString &only = {},const Fetch &fetch = fetchHttps);
}
