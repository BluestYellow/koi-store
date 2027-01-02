#include <QTemporaryFile>
#include <QCryptographicHash>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QDir>
#include "imageupdates.h"
#include "i18n.h"
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVersionNumber>
#include <QHostAddress>
#include <QRegularExpression>
#include <QUrl>

namespace Store::Image {
namespace {
const QRegularExpression github(R"(\Ahttps://github\.com/([A-Za-z0-9_-]+)/([A-Za-z0-9_][A-Za-z0-9_.-]*)(?:/releases(?:/latest(?:/download/([A-Za-z0-9._+*-]+\.AppImage))?)?)?/?\z)",
                                QRegularExpression::CaseInsensitiveOption);
}

bool validSource(const QString &source) {
    if (source.isEmpty() || source.size() > 1024 || !source.startsWith("https://") ||
        source.contains('@') || source.contains('\\') || source.contains("/../") || source.contains("/./")) return false;
    for (auto c : source) if (c.unicode() < 33 || c.unicode() > 126) return false;
    const QUrl url(source,QUrl::StrictMode);
    const auto host = url.host();
    if (!url.isValid() || url.port() != -1 || url.hasFragment() || url.hasQuery() || !host.contains('.') ||
        !QHostAddress(host).isNull() || host.endsWith(".local") || host.endsWith(".localhost")) return false;
    if (github.match(source).hasMatch()) return source.count('*') <= 3;
    return !source.contains('*') && (url.path().endsWith(".AppImage",Qt::CaseInsensitive) ||
                                    url.path().endsWith(".zsync",Qt::CaseInsensitive));
}

namespace {
constexpr qint64 maxBytes = 8LL << 30;
bool sizeOk(qint64 bytes) { return bytes > 0 && bytes <= maxBytes; }

QString version(QString name) {
    if (name.startsWith('v',Qt::CaseInsensitive) && name.size() > 1 && name.at(1).isDigit()) name.remove(0,1);
    return name;
}

// Compare the numeric core and prerelease identifiers. Build metadata has
// no precedence. A missing or unrecognized ordering is not proof of an upgrade.
std::optional<int> compareVersions(const QString &candidate,const QString &current) {
    const auto a = version(candidate), b = version(current);
    if (a.isEmpty() || b.isEmpty()) return {};
    if (a == b) return 0;
    static const QRegularExpression pattern(
        R"(\A([0-9]+(?:\.[0-9]+)*)(?:-([0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?\z)");
    const auto left = pattern.match(a), right = pattern.match(b);
    if (!left.hasMatch() || !right.hasMatch()) return {};
    qsizetype i = 0, j = 0;
    const auto x = QVersionNumber::fromString(left.capturedView(1),&i);
    const auto y = QVersionNumber::fromString(right.capturedView(1),&j);
    if (i != left.capturedLength(1) || j != right.capturedLength(1)) return {};
    if (const int core = QVersionNumber::compare(x.normalized(),y.normalized())) return core;
    if (!left.hasCaptured(2) || !right.hasCaptured(2))
        return int(right.hasCaptured(2)) - int(left.hasCaptured(2));
    const auto pre = left.captured(2).split('.'), other = right.captured(2).split('.');
    static const QRegularExpression number(R"(\A[0-9]+\z)");
    for (qsizetype k = 0; k < qMin(pre.size(),other.size()); ++k) {
        const auto &p = pre.at(k), &q = other.at(k);
        if (p == q) continue;
        const bool pn = number.match(p).hasMatch(), qn = number.match(q).hasMatch();
        if (pn != qn) return pn ? -1 : 1;
        if (pn && p.size() != q.size()) return p.size() < q.size() ? -1 : 1;
        return QString::compare(p,q);
    }
    return int(pre.size()-other.size());
}

Check release(const Entry &entry,const QRegularExpressionMatch &repo,const QByteArray &data) {
    const auto object = QJsonDocument::fromJson(data).object();
    const auto tag = object["tag_name"].toString();
    static const QRegularExpression safeTag(R"(\A[a-zA-Z0-9_][a-zA-Z0-9+_.-]{0,127}\z)");
    static const QRegularExpression safeFile(R"(\A[a-zA-Z0-9_][a-zA-Z0-9+_.-]{0,228}\.AppImage\z)",QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression otherArch(R"((^|[-_.])(aarch64|arm\w*|i[3-6]86|x86(?![_.-]64)|riscv\w*|ppc\w*|s390\w*)([-_.]|$))",QRegularExpression::CaseInsensitiveOption);
    if (!safeTag.match(tag).hasMatch() || object["draft"].toBool() || object["prerelease"].toBool())
        return {{},Koi::tr("No stable release was found.")};
    const auto pattern = repo.captured(3);
    const auto matcher = QRegularExpression::fromWildcard(pattern.isEmpty() ? "*.AppImage" : pattern,Qt::CaseInsensitive);
    Update offer;
    for (const auto &item : object["assets"].toArray()) {
        const auto asset = item.toObject();
        const auto file = asset["name"].toString();
        if (!safeFile.match(file).hasMatch() || !matcher.match(file).hasMatch() || otherArch.match(file).hasMatch()) continue;
        if (!offer.url.isEmpty()) return {{},Koi::tr("Several AppImages match. Specify a more precise download pattern.")};
        offer.bytes = asset["size"].toInteger();
        const auto digest = asset["digest"].toString();
        if (!digest.isEmpty()) {
            static const QRegularExpression sha(R"(\Asha256:[0-9a-f]{64}\z)");
            if (!sha.match(digest).hasMatch()) return {{},Koi::tr("Invalid release checksum.")};
            offer.sha256 = digest.mid(7);
        }
        offer.url = "https://github.com/"+repo.captured(1)+"/"+repo.captured(2)+"/releases/download/"+tag+"/"+file;
        offer.version = version(tag);
    }
    if (!sizeOk(offer.bytes)) return {{},Koi::tr("No matching x86-64 AppImage was found.")};
    if (offer.sha256 == entry.current.digest ||
        (entry.current.version.isEmpty() && offer.sha256.isEmpty() && offer.bytes == entry.current.bytes)) return {};
    if (!entry.current.version.isEmpty()) {
        auto order = compareVersions(offer.version,entry.current.version);
        if (!order) return {{},Koi::tr("Cannot compare these versions. Use Replace from File to review a different build.")};
        if (*order <= 0) return {};
    }
    return {offer,{}};
}

Check zsync(const Entry &entry,const QUrl &url,QByteArray data) {
    auto invalid = [] { return Check{{},Koi::tr("Invalid zsync update information.")}; };
    data.truncate(32768);
    data.replace("\r\n","\n");
    const auto end = data.indexOf("\n\n");
    if (end < 0 || !data.startsWith("zsync:")) return invalid();
    Update offer;
    QString path;
    for (const auto &line : data.left(end).split('\n')) {
        const auto value = line.mid(line.indexOf(':')+1).trimmed();
        if (line.startsWith("URL:")) {
            if (!path.isEmpty()) return invalid();
            path = QString::fromUtf8(value);
        } else if (line.startsWith("Length:")) offer.bytes = value.toLongLong();
        else if (line.startsWith("SHA-1:")) offer.sha1 = QString::fromLatin1(value.toLower());
    }
    static const QRegularExpression sha(R"(\A[0-9a-f]{40}\z)");
    auto target = url.resolved(QUrl(path,QUrl::StrictMode));
    if (path.isEmpty() || !sha.match(offer.sha1).hasMatch() || !sizeOk(offer.bytes) ||
        target.host() != url.host() || !target.path().endsWith(".AppImage",Qt::CaseInsensitive) ||
        !validSource(target.toString(QUrl::FullyEncoded))) return invalid();
    if (entry.current.bytes == offer.bytes) {
        const auto local = zsyncDigest(entry.path());
        if (local.isEmpty()) return invalid();
        if (local == offer.sha1) return {};
    }
    offer.url = target.toString(QUrl::FullyEncoded);
    offer.version = Koi::tr("Changed file (%1)").arg(target.fileName());
    return {offer,{}};
}

// A direct link has no release number. Remember a rejected rebuild only for
// this installation, revision and exact remote metadata. Never cache the URL.
QString rejectionPath(const QString &id) {
    const auto key = QCryptographicHash::hash(id.toUtf8(),QCryptographicHash::Sha256).toHex();
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
        + "/koi-store/appimage-checks/" + QString::fromLatin1(key);
}

QByteArray fingerprint(const Entry &entry,const Update &offer) {
    const QJsonArray fields{entry.current.digest,entry.source.value_or(QString()),offer.url,
                            offer.bytes,offer.sha1,offer.etag};
    return QCryptographicHash::hash(QJsonDocument(fields).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256);
}

bool rememberRejection(const Entry &entry,const Update &offer) {
    QSaveFile output(rejectionPath(entry.id));
    const auto key = fingerprint(entry,offer);
    return QDir().mkpath(QFileInfo(output.fileName()).absolutePath()) && output.open(QIODevice::WriteOnly) &&
        output.write(key) == key.size() && output.commit();
}
}

bool rejectedUpdate(const Entry &entry,const Update &offer) {
    if (!entry.source || github.match(*entry.source).hasMatch() || offer.url.isEmpty()) return false;
    QFile input(rejectionPath(entry.id));
    QFileInfo info(input);
    return !info.isSymLink() && info.isFile() && input.open(QIODevice::ReadOnly) &&
           input.read(33) == fingerprint(entry,offer);
}

void clearRejectedUpdate(const QString &id) {
    QFile::remove(rejectionPath(id));
}

Check resolve(const Entry &entry,const Fetch &fetch,std::stop_token stop) {
    if (!entry.source || entry.source->isEmpty()) return {};
    if (!validSource(*entry.source)) return {{},Koi::tr("Check the AppImage update source.")};
    const auto repo = github.match(*entry.source);
    QUrl url(*entry.source);
    if (repo.hasMatch()) url = QUrl("https://api.github.com/repos/"+repo.captured(1)+"/"+repo.captured(2)+"/releases/latest");
    const bool control = url.path().endsWith(".zsync",Qt::CaseInsensitive);
    const bool head = !repo.hasMatch() && !control;
    const auto response = fetch({url,head,nullptr,head ? maxBytes : (control ? 16 << 20 : 2 << 20),{},stop});
    if (!response.error.isEmpty()) return {{},response.error};
    if (repo.hasMatch()) return release(entry,repo,response.data);
    Check result;
    if (control) result = zsync(entry,url,response.data);
    else {
        if (!sizeOk(response.size)) return {{},Koi::tr("The server did not report a valid file size.")};
        if (entry.current.bytes == response.size) return {};
        result.offer = {*entry.source,Koi::tr("Changed file"),{},{},response.etag,response.size};
    }
    return rejectedUpdate(entry,result.offer) ? Check{} : result;
}

void checkUpdates(Catalog &catalog,const QString &only,const Fetch &fetch) {
    QElapsedTimer clock;
    clock.start();
    bool failed = false;
    for (auto &app : catalog.apps) {
        if (app.source != Source::AppImage || !app.image || (!only.isEmpty() && app.id != only)) continue;
        if (!app.image->source || app.image->source->isEmpty()) continue;
        auto entry = std::make_shared<Entry>(*app.image);
        auto result = clock.elapsed() < 45000 ? resolve(*entry,fetch)
            : Check{{},Koi::tr("AppImage checks timed out. Check this app individually.")};
        entry->offer = result.offer;
        entry->checkError = result.error;
        entry->checked = true;
        app.image = entry;
        app.next = result.offer.version;
        app.updateBytes = app.next.isEmpty() ? -1 : result.offer.bytes;
        if (!result.error.isEmpty()) {
            failed = true;
            catalog.warnings << app.name+" — "+result.error;
        }
    }
    if (failed) catalog.incomplete.insert(Source::AppImage);
    else if (only.isEmpty()) catalog.confirmedUpdates.insert(Source::AppImage);
    catalog.inventories.remove(Filter::Updates);
}

Result installUpdate(const App &app,const ProgressCallback &progress,std::stop_token stop,const Fetch &fetch) {
    auto canceled = [] { return Result{false,Koi::tr("Canceled."),false,true}; };
    if (stop.stop_requested()) return canceled();
    const auto changed = Koi::tr("The AppImage or its update source changed. Check for updates again.");
    if (app.source != Source::AppImage || !app.installed || app.lastKnownOnly || !app.image ||
        app.image->id != app.id || !app.image->checked || app.next.isEmpty()) return {false,changed};
    const auto &entry = *app.image;
    const auto &offer = entry.offer;
    const auto current = lookup(app.id);
    if (!entry.source || entry.source->isEmpty() || current.id != app.id || current.source != entry.source ||
        current.current != entry.current || current.previous != entry.previous || app.next != offer.version ||
        !entry.checkError.isEmpty() || offer.url.isEmpty() || !sizeOk(offer.bytes)) return {false,changed};
    if (progress) progress({Koi::tr("Checking AppImage release…"),-1,{},true});
    const auto fresh = resolve(current,fetch,stop);
    if (stop.stop_requested()) return canceled();
    if (!fresh.error.isEmpty()) return {false,fresh.error};
    if (fresh.offer != offer) return {false,changed};

    // The inspector creates a second private copy. Never write into the live
    // installation until the complete staged file has passed review.
    QStorageInfo tmp(QDir::tempPath()), destination(root());
    if ((tmp.isValid() && tmp.bytesAvailable() < 2*offer.bytes) ||
        (destination.isValid() && destination.bytesAvailable() < offer.bytes))
        return {false,Koi::tr("Not enough free space to verify and install this AppImage.")};
    QTemporaryFile file;
    if (!file.open()) return {false,Koi::tr("Could not prepare a private AppImage download.")};
    if (progress) progress({Koi::tr("Downloading AppImage…"),0,{},true});
    const auto response = fetch({QUrl(offer.url),false,&file,offer.bytes,progress,stop});
    if (stop.stop_requested()) return canceled();
    if (!response.error.isEmpty()) return {false,response.error};
    if (!file.flush() || file.size() != offer.bytes || (!offer.etag.isEmpty() && offer.etag != response.etag))
        return {false,changed};
    if (progress) progress({Koi::tr("Verifying AppImage…"),-1,{},true});
    if ((!offer.sha256.isEmpty() && copyDigest(file.fileName()) != offer.sha256) ||
        (!offer.sha1.isEmpty() && zsyncDigest(file.fileName()) != offer.sha1))
        return {false,Koi::tr("The AppImage checksum does not match the reviewed release.")};
    const auto review = inspect(file.fileName());
    if (stop.stop_requested()) return canceled();
    if (!review.error.isEmpty()) return {false,review.error};
    const auto &image = review.image;
    const bool fromRelease = github.match(*entry.source).hasMatch();
    if (image.name != entry.current.name || image.digest == entry.current.digest ||
        (!offer.sha256.isEmpty() && image.digest != offer.sha256) ||
        (fromRelease && !image.version.isEmpty() && compareVersions(image.version,offer.version) != 0))
        return {false,Koi::tr("The downloaded file does not match the expected application or version.")};
    if (!image.version.isEmpty() && !entry.current.version.isEmpty() &&
        compareVersions(image.version,entry.current.version).value_or(0) <= 0) {
        if (!fromRelease && rememberRejection(entry,offer))
            return {false,Koi::tr("No newer version was verified. This file will be skipped until it changes or you save the source again.")};
        return {false,Koi::tr("No newer version was verified. Use Replace from File to review a different build.")};
    }
    if ((entry.current.withoutFuse && !image.extract) ||
        (!entry.current.withoutFuse && !check(image,probe()).normal))
        return {false,Koi::tr("This update cannot use the current launch mode. Review Launch options before updating.")};
    if (progress) progress({Koi::tr("Replacing AppImage…")});
    if (stop.stop_requested()) return canceled();
    const auto error = apply({Change::Update,entry,review,entry.current.withoutFuse});
    return {error.isEmpty(),error};
}
}
