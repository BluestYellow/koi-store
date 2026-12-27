#include "flathub.h"
#include "store.h"
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace Store {
namespace {
QImage readIcon(QByteArray data) {
    if (!data.startsWith("\x89PNG\r\n\x1a\n")) return {};
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer,"png");
    reader.setAutoDetectImageFormat(false);
    const auto size = reader.size();
    if (size.isEmpty() || size.width() > 512 || size.height() > 512) return {};
    return reader.read();
}

bool matches(const QJsonObject &data, const QString &id) {
    const auto remote = data.value("id").toString();
    return remote == id || remote == id + ".desktop";
}
}

FlathubListing loadFlathubListing(const QString &id, bool offline) {
    if (!validId(id)) return {};
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/flathub");
    QFile file(dir.filePath(id + ".json"));
    FlathubListing result;
    if (file.open(QIODevice::ReadOnly)) {
        const auto cached = QJsonDocument::fromJson(file.read(2 * 1024 * 1024)).object();
        if (matches(cached,id)) {
            result.summary = cached.value("summary").toString().simplified().left(512);
            result.icon = readIcon(QByteArray::fromBase64(cached.value("png").toString().toLatin1()));
            if (!result.icon.isNull() && file.fileTime(QFile::FileModificationTime).addDays(7) > QDateTime::currentDateTimeUtc())
                return result;
        }
    }
    if (offline) return result;

    const auto json = fetchCatalogData(QUrl("https://flathub.org/api/v2/appstream/" + id));
    const auto data = QJsonDocument::fromJson(json).object();
    if (!matches(data,id)) return result;
    const auto summary = data.value("summary").toString().simplified().left(512);
    if (!summary.isEmpty()) result.summary = summary;
    const QUrl url(data.value("icon").toString(),QUrl::StrictMode);
    if (url.host() != "dl.flathub.org" || !url.path().endsWith(".png")) return result;
    const auto png = fetchCatalogData(url);
    if (png.size() > 1024 * 1024) return result;
    const auto icon = readIcon(png);
    if (icon.isNull()) return result;
    result.icon = icon;

    const QJsonObject record{{"id",id},{"summary",result.summary},{"png",QString::fromLatin1(png.toBase64())}};
    const auto bytes = QJsonDocument(record).toJson(QJsonDocument::Compact);
    QSaveFile output(file.fileName());
    if (dir.mkpath(".") && output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size())
        output.commit();
    return result;
}
}
