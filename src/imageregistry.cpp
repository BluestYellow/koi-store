#include "appimage.h"
#include "imageupdates.h"
#include "store.h"
#include "i18n.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Store::Image {
namespace {
QString data() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation); }
QString menu() { return data()+"/applications"; }
QString folder(const QString &id) { return root()+"/"+id; }
QString manifest(const QString &id) { return folder(id)+"/record.json"; }
QString executable(const QString &id,const Revision &image) {
    return folder(id)+"/"+image.digest+".AppImage";
}

QString iconPath(const QString &id,const Revision &image) {
    return folder(id)+"/"+image.digest+".png";
}

QString menuIcon(const Entry &entry) {
    const auto path = iconPath(entry.id,entry.current);
    if (entry.current.iconDigest.isEmpty() || path.contains('\\')) return "application-x-executable";
    for (auto c : path) if (!c.isPrint()) return "application-x-executable";
    return path;
}

void retireIcon(const QString &id,const Revision &image) {
    if (image.iconDigest.isEmpty()) return;
    const auto path = iconPath(id,image);
    if (copyDigest(path) == image.iconDigest) QFile::remove(path);
}

bool directory(const QString &path) {
    QFileInfo info(path);
    return info.isDir() && info.ownerId() == getuid() && info.canonicalFilePath() == path;
}

bool validId(const QString &id) {
    return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
}

bool valid(const Revision &image) {
    static const QRegularExpression digest("\\A[a-f0-9]{64}\\z");
    if (!image.iconDigest.isEmpty() && !digest.match(image.iconDigest).hasMatch()) return false;
    if (!digest.match(image.digest).hasMatch() || image.name.isEmpty() ||
        image.bytes <= 0 || (image.withoutFuse && !image.extract)) return false;
    for (const auto &text : {image.name,image.version}) {
        if (text.size() > 160 || text.contains('\\')) return false;
        for (auto c : text) if (!c.isPrint() || c.category() == QChar::Other_Format) return false;
    }
    return true;
}

QJsonObject encode(const Revision &image) {
    return {{"name",image.name},{"version",image.version},{"sha256",image.digest},
            {"legacy",image.legacy},{"extract",image.extract},{"withoutFuse",image.withoutFuse},
            {"bytes",image.bytes},{"icon",image.iconDigest}};
}
Revision decode(const QJsonObject &obj) {
    return {obj["name"].toString(),obj["version"].toString(),obj["sha256"].toString(),
            obj["legacy"].toBool(),obj["extract"].toBool(),obj["withoutFuse"].toBool(),
            obj["bytes"].toInteger(),obj["icon"].toString()};
}

QByteArray launcher(const Entry &entry,const QByteArray &command = "koi-store") {
    return "[Desktop Entry]\nType=Application\nName="+entry.current.name.toUtf8()+
           "\nIcon="+menuIcon(entry).toUtf8()+"\nExec="+command+" --launch-appimage "+entry.id.toLatin1()+
           "\nTerminal=false\nCategories=Utility;\n";
}

bool previewLauncher(const Entry &entry,const QByteArray &bytes) {
    const auto home = QDir::homePath().toUtf8();
    return bytes == launcher(entry,home+"/.local/lib/koi-store-appimage-test/koi-store") ||
           bytes == launcher(entry,home+"/.local/bin/koi-store-appimage-test");
}

QByteArray readSmall(const QString &path) {
    QFile input(path);
    int fd = open(QFile::encodeName(path),O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if (fd < 0) return {};
    struct stat info{};
    if (fstat(fd,&info) != 0 || !S_ISREG(info.st_mode) || info.st_uid != getuid() ||
        info.st_size > 16384 || !input.open(fd,QIODevice::ReadOnly,QFileDevice::AutoCloseHandle)) {
        close(fd);
        return {};
    }
    return input.read(16384);
}

bool writeFile(const QString &path, const QByteArray &bytes) {
    QSaveFile output(path);
    return output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size() && output.commit();
}

bool present(const QString &path) {
    QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

bool matches(const QString &id, const Revision &image) {
    auto path = executable(id,image);
    return valid(image) && QFileInfo(path).ownerId() == getuid() && copyDigest(path) == image.digest;
}

struct DirectoryLock {
    int fd;
    explicit DirectoryLock(const QString &path)
        : fd(open(QFile::encodeName(path),O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW)) {}
    bool lock() const { return fd >= 0 && flock(fd,LOCK_EX|LOCK_NB) == 0; }
    ~DirectoryLock() { if (fd >= 0) close(fd); }
};

// Adopt only exact shortcuts from the preview. Busy installations can retry
// on the next full inventory without showing a duplicate local launcher.
bool reconcileLauncher(const Entry &entry) {
    if (!directory(menu())) return false;
    const auto path = entry.desktop();
    const auto bytes = readSmall(path);
    if (bytes == launcher(entry)) return true;
    if (!previewLauncher(entry,bytes)) return false;
    DirectoryLock registry(root());
    if (!registry.lock()) return true;
    DirectoryLock lease(folder(entry.id));
    if (!lease.lock()) return true;
    if (lookup(entry.id).current != entry.current || !matches(entry.id,entry.current) ||
        readSmall(path) != bytes) return false;
    return writeFile(path,launcher(entry));
}
}

QString root() { return data()+"/koi-store/appimages"; }
QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
QString Entry::path() const { return executable(id,current); }
QString Entry::desktop() const { return menu()+"/org.koi.AppImage."+id+".desktop"; }

Entry lookup(const QString &id) {
    if (!validId(id) || !directory(folder(id))) return {};
    auto obj = QJsonDocument::fromJson(readSmall(manifest(id))).object();
    if (obj["schema"].toInt() != 1 || obj["id"].toString() != id) return {};
    Entry result{id,decode(obj["current"].toObject()),{}};
    if (obj.contains("updateSource")) result.source = obj["updateSource"].toString();
    if (!valid(result.current)) return {};
    result.currentMissing = !present(result.path());
    if (obj.contains("previous")) {
        result.previous = decode(obj["previous"].toObject());
        if (!valid(result.previous) || result.current.digest == result.previous.digest) return {};
        result.previousMissing = !present(executable(id,result.previous));
    }
    return result;
}

QList<Entry> installed() {
    QList<Entry> entries;
    if (!directory(root())) return entries;
    for (const auto &id : QDir(root()).entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
        auto entry = lookup(id);
        if (!entry.id.isEmpty()) entries.append(entry);
    }
    return entries;
}

// Serialize writers across running store instances. A launcher holds a shared
// lock on the installation directory for the lifetime of the child.
QString apply(const Request &request) {
    const auto &old = request.target;
    const auto &id = old.id;
    const QString changed = Koi::tr("The AppImage or its shortcut changed. Review it again.");
    const QString failed = Koi::tr("Could not save the AppImage. Check the destination and available space.");
    const QString busy = Koi::tr("This installation is busy. Close the app and try again.");
    if (!validId(id)) return changed;
    const bool installing = request.change == Change::Install;
    if (installing) {
        if (!QDir().mkpath(data()) || !directory(data()) ||
            !QDir().mkpath(data()+"/koi-store") || !directory(data()+"/koi-store") ||
            !QDir().mkpath(root()) || !QDir().mkpath(menu())) return failed;
    }
    if (!directory(root()) || !directory(menu())) return failed;
    DirectoryLock registry(root());
    if (!registry.lock()) return busy;
    if (installing) {
        if (present(old.desktop()) || present(folder(id)) ||
            !QDir().mkdir(folder(id),QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner)) return failed;
    }
    if (!directory(folder(id))) return changed;
    DirectoryLock lease(folder(id));
    if (!lease.lock()) return busy;
    auto entry = lookup(id);
    const auto originalMenu = readSmall(old.desktop());
    if (installing) entry.id = id;
    else if (entry.id != id || entry.current != old.current || entry.previous != old.previous || entry.source != old.source ||
             (!entry.currentMissing && !matches(id,entry.current)) ||
             (!entry.previousMissing && !entry.previous.digest.isEmpty() && !matches(id,entry.previous)) ||
             (present(old.desktop()) && originalMenu != launcher(old) && !previewLauncher(old,originalMenu))) return changed;

    if (request.change == Change::Remove) {
        if (present(old.desktop()) && !QFile::remove(old.desktop())) return failed;
        // Never recursively remove this directory. Portable data can live here.
        if ((!entry.currentMissing && !QFile::remove(old.path())) ||
            (!entry.previousMissing && !old.previous.digest.isEmpty() && !QFile::remove(executable(id,old.previous))) ||
            !QFile::remove(manifest(id))) return Koi::tr("Removal was incomplete. Check the AppImage folder.");
        retireIcon(id,old.current);
        retireIcon(id,old.previous);
        QDir().rmdir(folder(id));
        clearRejectedUpdate(id);
        return {};
    }
    if (installing || request.change == Change::Configure) {
        if (request.source && !request.source->isEmpty() && !validSource(*request.source))
            return Koi::tr("Choose a valid HTTPS update source.");
        entry.source = request.source;
    }
    if (entry.previousMissing) entry.previous = {};
    const bool updating = request.change == Change::Update;
    const bool restore = updating && !entry.previous.digest.isEmpty() && entry.previous.digest == request.review.image.digest;
    const bool copying = installing || request.change == Change::Replace || (updating && !restore);
    bool wroteIcon = false;
    if (copying) {
        const auto &review = request.review;
        if (!review.error.isEmpty() || !valid(review.image)) return changed;
        if (!entry.currentMissing && review.image.digest == old.current.digest) return Koi::tr("This version is already installed.");
        if (!entry.currentMissing) entry.previous = entry.current;
        entry.current = review.image;
        entry.current.withoutFuse = request.withoutFuse;
        if (!valid(entry.current)) return changed;
        if (installing) {
            for (const auto &other : installed())
                if (other.current.digest == entry.current.digest) {
                    QDir().rmdir(folder(id));
                    return Koi::tr("This AppImage is already installed.");
                }
        }
        if (!entry.previousMissing && entry.current.digest == old.previous.digest)
            return Koi::tr("Use Roll Back to restore this version.");
        QSaveFile output(entry.path());
        if (present(entry.path()) || !output.open(QIODevice::WriteOnly)) return failed;
        if (copyDigest(review.path,&output) != entry.current.digest) {
            output.cancelWriting();
            if (installing) QDir().rmdir(folder(id));
            return changed;
        }
        if (!output.setPermissions(QFile::ReadOwner|QFile::ExeOwner) || !output.commit()) return failed;
        if (!entry.current.iconDigest.isEmpty()) {
            auto icon = iconPath(id,entry.current);
            const bool reuse = present(icon);
            const bool recorded = (entry.currentMissing && entry.current.digest == old.current.digest) ||
                                  (entry.previousMissing && entry.current.digest == old.previous.digest);
            if (QCryptographicHash::hash(review.icon,QCryptographicHash::Sha256).toHex() != entry.current.iconDigest ||
                (reuse ? !recorded || copyDigest(icon) != entry.current.iconDigest : !writeFile(icon,review.icon))) {
                QFile::remove(entry.path());
                return failed;
            }
            wroteIcon = !reuse;
        }
    } else if (request.change == Change::Rollback || restore) {
        if (entry.previous.digest.isEmpty()) return changed;
        std::swap(entry.current,entry.previous);
        if (entry.currentMissing) entry.previous = {};
        if (restore) entry.current.withoutFuse = old.current.withoutFuse;
        if (!valid(entry.current)) return changed;
    } else if (request.change == Change::Preference) {
        entry.current.withoutFuse = request.withoutFuse;
        if (!valid(entry.current)) return changed;
    }

    QJsonObject obj{{"schema",1},{"id",id},{"current",encode(entry.current)}};
    if (entry.source) obj["updateSource"] = *entry.source;
    if (!entry.previous.digest.isEmpty()) obj["previous"] = encode(entry.previous);
    const bool hadMenu = present(entry.desktop());
    if (!writeFile(entry.desktop(),launcher(entry)) ||
        !writeFile(manifest(id),QJsonDocument(obj).toJson(QJsonDocument::Compact))) {
        if (readSmall(entry.desktop()) == launcher(entry)) {
            if (hadMenu) writeFile(old.desktop(),originalMenu);
            else QFile::remove(entry.desktop());
        }
        if (copying) {
            QFile::remove(entry.path());
            if (wroteIcon) retireIcon(id,entry.current);
        }
        if (installing) QDir().rmdir(folder(id));
        return failed;
    }
    if (request.change == Change::Configure) clearRejectedUpdate(id);
    if (entry.currentMissing && old.current.digest != entry.current.digest)
        retireIcon(id,old.current);
    if (!old.previous.digest.isEmpty() && old.previous.digest != entry.previous.digest &&
        old.previous.digest != entry.current.digest) {
        if (!entry.previousMissing && matches(id,old.previous)) QFile::remove(executable(id,old.previous));
        retireIcon(id,old.previous);
    }
    return {};
}

void addInstalled(Catalog &catalog, bool includeDisabled) {
    auto entries = installed();
    if (entries.isEmpty()) return;
    const auto host = catalog.monitorOnly ? Host{} : probe();
    QSet<QString> owned;
    for (auto &entry : entries) {
        if (catalog.monitorOnly && !includeDisabled && (!entry.source || entry.source->isEmpty())) continue;
        App app;
        app.source = Source::AppImage;
        app.id = entry.id;
        app.name = entry.current.name;
        app.version = entry.current.version;
        app.arch = "amd64";
        app.scope = "user";
        app.graphical = app.installed = true;
        if (!catalog.monitorOnly) {
            app.desktop = entry.desktop();
            app.icon = menuIcon(entry);
            app.summary = Koi::tr("Local AppImage");
            if (reconcileLauncher(entry)) owned.insert(app.desktop);
        }
        entry.host = host;
        if ((!entry.source || entry.source->isEmpty()) && !catalog.monitorOnly) entry.suggestion = updateHint(entry.path());
        app.image = std::make_shared<Entry>(entry);
        catalog.apps.append(app);
    }
    catalog.apps.removeIf([&](const App &app) {
        return app.source == Source::Desktop && owned.contains(app.desktop);
    });
}
}
