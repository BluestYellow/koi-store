#include "i18n.h"
#include "removal.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>
#include <QUrl>
#include <algorithm>
#include <limits>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace Store {
namespace {
// Never walk through a symlink or mount point, including same-device bind
// mounts. A kernel without openat2 support can still uninstall normally.
struct Directory {
    int fd = -1;
    Directory(int parent, const QByteArray &name, bool home = false) {
        open_how how{};
        how.flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
        how.resolve = RESOLVE_NO_SYMLINKS;
        if (!home) how.resolve |= RESOLVE_BENEATH | RESOLVE_NO_XDEV;
        fd = syscall(SYS_openat2,parent,name.constData(),&how,sizeof(how));
        struct stat s{};
        if (fd >= 0 && (fstat(fd,&s) || s.st_uid != geteuid() || (s.st_mode & 0022))) {
            close(fd);
            fd = -1;
        }
    }
    ~Directory() { if (fd >= 0) close(fd); }
    Directory(const Directory &) = delete;
    Directory &operator=(const Directory &) = delete;
    bool valid() const { return fd >= 0; }
};

using Entries = std::unique_ptr<DIR,int(*)(DIR*)>;
Entries entriesOf(const Directory &dir) {
    const int copy = fcntl(dir.fd,F_DUPFD_CLOEXEC,0);
    DIR *entries = copy < 0 ? nullptr : fdopendir(copy);
    if (!entries && copy >= 0) close(copy);
    return {entries,closedir};
}

struct Inspection {
    QCryptographicHash hash{QCryptographicHash::Sha256};
    bool allowLoaderLink = true;
    int remaining = 100000;
    qint64 allocated = 0;
    QString problem;

    bool reject(const QString &reason) {
        problem = reason;
        return false;
    }

    // O_PATH and O_NOFOLLOW pin the entry itself. Never dereference a link,
    // read file contents, open a device, or cross a mount point.
    enum class Entry { Folder, File, CachePointer, CacheTarget };

    bool record(int parent, const char *name, Entry kind) {
        open_how how{};
        how.flags = O_PATH | O_CLOEXEC | O_NOFOLLOW;
        how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_XDEV;
        int fd = syscall(SYS_openat2,parent,name,&how,sizeof(how));
        if (fd < 0) return reject(errno == EXDEV ? Koi::tr("The app folder contains a mount point.") :
                                  Koi::tr("An entry in the app folder could not be checked."));
        struct stat s{};
        const bool known = !fstat(fd,&s);
        // Flatpak keeps a relative pointer to a generated loader cache. Read
        // the pinned link text, allowing one extra byte to detect truncation.
        char target[65]{};
        const bool link = known && S_ISLNK(s.st_mode);
        const auto length = link && kind == Entry::CachePointer ? readlinkat(fd,"",target,sizeof(target)) : -1;
        close(fd);
        if (!known) return reject(Koi::tr("An entry in the app folder could not be checked."));
        if (s.st_uid != geteuid()) return reject(Koi::tr("Another account owns part of this app folder."));
        if (kind == Entry::Folder && !S_ISDIR(s.st_mode)) return reject(Koi::tr("The app folder changed during the check."));
        if (kind != Entry::Folder) {
            if (link && kind != Entry::CachePointer) return reject(Koi::tr("The app folder contains an unverified symbolic link."));
            if (!link && !S_ISREG(s.st_mode)) return reject(Koi::tr("The app folder contains a special file or socket."));
            if (kind == Entry::CacheTarget && (s.st_mode & 0022))
                return reject(Koi::tr("Other accounts can modify the loader cache."));
            if (s.st_nlink != 1) return reject(Koi::tr("A file in the app folder has multiple hard links."));
        }
        // Count allocated file blocks once. Directories and links do not contribute.
        if (kind == Entry::File && allocated >= 0) {
            if (s.st_blocks < 0 || s.st_blocks > (std::numeric_limits<qint64>::max()-allocated)/512)
                allocated = -1;
            else allocated += s.st_blocks*512;
        }
        hash.addData(QByteArrayView(name,strlen(name)+1));
        const quint64 attributes[]{s.st_dev,s.st_ino,s.st_mode,quint64(s.st_ctim.tv_sec),quint64(s.st_ctim.tv_nsec),quint64(s.st_size)};
        hash.addData(QByteArrayView(reinterpret_cast<const char *>(attributes),sizeof(attributes)));
        if (!link) return true;

        // Only a single lowercase hexadecimal basename is valid. Check it
        // independently under this same directory with no link exception.
        if (length != 64 || !std::all_of(target,target+64,[](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            }) || !record(parent,target,Entry::CacheTarget))
            return reject(Koi::tr("Flatpak’s .ld.so/active link could not be verified inside the app’s cache."));
        return true;
    }

    bool inspect(const Directory &dir, int depth = 0, bool loaderCache = false) {
        if (depth > 64) return reject(Koi::tr("The app folder exceeds the 64-level inspection limit."));
        if (!dir.valid() || !record(dir.fd,".",Entry::Folder)) return false;
        auto entries = entriesOf(dir);
        if (!entries) return reject(Koi::tr("A directory in the app folder could not be read."));
        while (true) {
            errno = 0;
            const auto entry = readdir(entries.get());
            if (!entry) return errno == 0 || reject(Koi::tr("A directory in the app folder could not be read."));
            const auto name = entry->d_name;
            if (!strcmp(name,".") || !strcmp(name,"..")) continue;
            if (--remaining < 0) return reject(Koi::tr("The app folder exceeds the 100,000-entry inspection limit."));
            if (entry->d_type == DT_DIR || entry->d_type == DT_UNKNOWN) {
                Directory child(dir.fd,name);
                if (child.valid()) {
                    if (!record(dir.fd,name,Entry::Folder) || !inspect(child,depth+1,depth == 0 && !strcmp(name,".ld.so")))
                        return false;
                    continue;
                }
                if (entry->d_type == DT_DIR)
                    return reject(Koi::tr("A subfolder could not be verified as private and accessible."));
            }
            const auto kind = allowLoaderLink && loaderCache && !strcmp(name,"active") ? Entry::CachePointer : Entry::File;
            if (!record(dir.fd,name,kind)) return false;
        }
    }
};

// A previous Flatpak ID can be a symlink to the current ID. Do not
// resolve aliases or guess which of the two apps owns the shared profile.
bool independentRoot(const Directory &apps) {
    auto entries = entriesOf(apps);
    if (!entries) return false;
    while (true) {
        errno = 0;
        const auto entry = readdir(entries.get());
        if (!entry) return errno == 0;
        struct stat s{};
        if (fstatat(apps.fd,entry->d_name,&s,AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT) || S_ISLNK(s.st_mode))
            return false;
    }
}

struct PrivateData {
    Directory home{AT_FDCWD,QFile::encodeName(QDir::homePath()),true};
    Directory base{home.fd,".var"};
    Directory apps{base.fd,"app"};
    QByteArray name;
    Directory folder;

    explicit PrivateData(const App &app) : name(app.id.toUtf8()), folder(apps.fd,name) {}

    QByteArray fingerprint(const App &app, QString *problem = nullptr) const {
        Inspection check;
        check.hash.addData(app.key().toUtf8());
        if (!independentRoot(apps)) {
            if (problem) *problem = Koi::tr("The Flatpak profiles directory contains a link or an unreadable entry.");
            return {};
        }
        if (!check.record(apps.fd,name.constData(),Inspection::Entry::Folder) || !check.inspect(folder)) {
            if (problem) *problem = check.problem;
            return {};
        }
        return check.hash.result();
    }
};

bool eligible(const App &app) {
    static const QRegularExpression id(R"(\A[A-Za-z_][A-Za-z0-9_]*(?:\.[A-Za-z_][A-Za-z0-9_]*)+\.[A-Za-z_][A-Za-z0-9_-]*\z)");
    return app.installed && !app.protectedPackage && app.source == Source::Flatpak &&
        validId(app.origin) && id.match(app.id).hasMatch() && !flatpakArgs(app,Action::Remove).isEmpty();
}

// Query all installations, including custom system installations. A second
// architecture, branch or scope can use the same per-user data directory.
QString conflicts(const App &app, bool removed) {
    const auto list = run("flatpak",{"list","--app","--all","--columns=ref,origin,installation"},5000);
    const auto running = run("flatpak",{"ps","--columns=application"},5000);
    if (!list.ok || !running.ok) return Koi::tr("Could not verify installed or running copies.");
    for (const auto &line : running.text.split('\n',Qt::SkipEmptyParts)) {
        if (line.trimmed() == app.id) return Koi::tr("Close the app before requesting data cleanup.");
        if (!validId(line.trimmed())) return Koi::tr("Could not identify a running Flatpak.");
    }
    int matches = 0;
    for (const auto &line : list.text.split('\n',Qt::SkipEmptyParts)) {
        const auto fields = line.split('\t');
        auto ref = fields.first();
        if (ref.startsWith("app/")) ref.remove(0,4);
        if (fields.size() != 3 || ref.count('/') != 2) return Koi::tr("Could not verify all Flatpak installations.");
        if (ref.section('/',0,0) != app.id) continue;
        ++matches;
        if (removed || matches > 1 || ref != app.ref || fields[1] != app.origin || fields[2] != app.scope)
            return Koi::tr("Another installation or branch may use this folder.");
    }
    if (!removed && matches != 1) return Koi::tr("The selected installation could not be verified.");
    return {};
}

QString dataPath(const App &app) { return QDir::homePath() + "/.var/app/" + app.id; }

bool standardTrash() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) == QDir::homePath() + "/.local/share";
}

bool sameDirectory(int parent, const QByteArray &name, const Directory &expected) {
    struct stat current{}, pinned{};
    return !fstatat(parent,name.constData(),&current,AT_SYMLINK_NOFOLLOW) && !fstat(expected.fd,&pinned)
        && current.st_dev == pinned.st_dev && current.st_ino == pinned.st_ino;
}

// One no-replace rename into the user's freedesktop Trash. No recursive
// deletion, copying across devices, replacement, or permanent-delete fallback.
bool trash(const App &app, const RemovalReview &review) {
    if (!standardTrash() || review.folder != dataPath(app)) return false;
    PrivateData data(app);
    if (!data.folder.valid() || data.fingerprint(app) != review.fingerprint || !conflicts(app,true).isEmpty())
        return false;
    Directory local(data.home.fd,".local");
    Directory share(local.fd,"share");
    if (!share.valid()) return false;
    auto ensure = [](int parent, const char *name) {
        return mkdirat(parent,name,0700) == 0 || errno == EEXIST;
    };
    if (!ensure(share.fd,"Trash")) return false;
    Directory bin(share.fd,"Trash");
    struct stat permissions{};
    if (!bin.valid() || fstat(bin.fd,&permissions) || (permissions.st_mode & 0077)) return false;
    if (!ensure(bin.fd,"files") || !ensure(bin.fd,"info")) return false;
    Directory files(bin.fd,"files"), info(bin.fd,"info");
    if (!files.valid() || !info.valid()) return false;
    const auto token = QUuid::createUuid().toString(QUuid::Id128).toLatin1();
    const QByteArray target = data.name.left(190) + "-" + token;
    const QByteArray meta = target + ".trashinfo";
    const QByteArray contents = "[Trash Info]\nPath=" + QUrl::toPercentEncoding(dataPath(app),"/") +
        "\nDeletionDate=" + QDateTime::currentDateTime().toString("yyyy-MM-ddTHH:mm:ss").toLatin1() + "\n";
    int fd = openat(info.fd,meta.constData(),O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,0600);
    if (fd < 0) return false;
    const bool saved = write(fd,contents.constData(),contents.size()) == contents.size() && !fsync(fd);
    struct stat created{}, current{};
    const auto ownMetadata = [&] {
        return !fstatat(info.fd,meta.constData(),&current,AT_SYMLINK_NOFOLLOW) &&
               created.st_dev == current.st_dev && created.st_ino == current.st_ino;
    };
    const bool identified = !fstat(fd,&created);
    const bool closed = close(fd) == 0;
    if (saved && closed && identified && ownMetadata() && sameDirectory(data.apps.fd,data.name,data.folder) &&
        !renameat2(data.apps.fd,data.name.constData(),files.fd,target.constData(),RENAME_NOREPLACE)) {
        if (sameDirectory(files.fd,target,data.folder)) return true;
        // The source changed during the rename. Never overwrite a replacement.
        if (renameat2(files.fd,target.constData(),data.apps.fd,data.name.constData(),RENAME_NOREPLACE))
            return false;
    }
    if (identified && ownMetadata()) unlinkat(info.fd,meta.constData(),0);
    return false;
}
}

namespace {
// Open a fresh stream because the inspection advanced the directory offset.
bool emptyCache(const Directory &root, int depth = 0) {
    Directory current(root.fd,".");
    if (depth > 64 || !current.valid()) return false;
    auto entries = entriesOf(current);
    if (!entries) return false;
    Inspection check;
    while (true) {
        errno = 0;
        const auto entry = readdir(entries.get());
        if (!entry) return !errno;
        const auto name = entry->d_name;
        if (!strcmp(name,".") || !strcmp(name,"..")) continue;
        Directory child(current.fd,name);
        if (child.valid()) {
            if (!emptyCache(child,depth+1) || !sameDirectory(current.fd,name,child) ||
                unlinkat(current.fd,name,AT_REMOVEDIR)) return false;
        } else if (!check.record(current.fd,name,Inspection::Entry::File) ||
                   unlinkat(current.fd,name,0)) return false;
    }
}

QByteArray inspectCache(const App &app, const QString &path, const QByteArray &approved = {}, qint64 *bytes = nullptr) {
    if (!eligible(app) || !conflicts(app,false).isEmpty()) return {};
    PrivateData data(app);
    if (!data.folder.valid() || !independentRoot(data.apps)) return {};
    const auto name = path.section('/',-1).toUtf8();
    if ((name != "cache" && name != "tmp") || path != dataPath(app) + "/" + name) return {};
    Directory root(data.folder.fd,name);
    Inspection review;
    review.allowLoaderLink = false;
    review.hash.addData(app.key().toUtf8());
    review.hash.addData(name);
    if (!review.inspect(root)) return {};
    if (bytes) *bytes = review.allocated;
    const auto fingerprint = review.hash.result();
    if (!approved.isEmpty() && (fingerprint != approved || !sameDirectory(data.folder.fd,name,root) ||
        !emptyCache(root))) return {};
    return fingerprint;
}
} // namespace

QByteArray cacheFingerprint(const App &app,const QString &path,qint64 *bytes) {
    return inspectCache(app,path,{},bytes);
}

Result clearCache(const App &app, const QList<Folder> &approved) {
    bool found = false;
    for (const auto &folder : approved) {
        if (!folder.disposable) continue;
        if (folder.fingerprint.isEmpty() || inspectCache(app,folder.path) != folder.fingerprint)
            return {false,Koi::tr("Cache changed or is in use. Close the app and review its folders again.")};
        found = true;
    }
    if (!found) return {false,Koi::tr("No verified cache folders.")};
    for (const auto &folder : approved) {
        if (folder.disposable && inspectCache(app,folder.path,folder.fingerprint).isEmpty())
            return {false,Koi::tr("Cleanup stopped. Some items may have been cleared. Review the app again.")};
    }
    return {true,Koi::tr("Cache and temporary files cleared.")};
}

RemovalReview reviewRemoval(const App &app) {
    auto unavailable = [](const QString &reason) { return RemovalReview{{},reason,{}}; };
    if (!app.installed || app.protectedPackage || !app.managed())
        return unavailable(Koi::tr("Koi Store cannot remove this app."));
    // Installed local .deb files are cataloged by dpkg as APT packages.
    // Package names and storage hints do not prove ownership of user data.
    if (app.isRuntime)
        return {{},Koi::tr("Only this add-on will be removed. App data stays in place."),{},RemovalReview::Scope::PackageOnly};
    if (app.source == Source::Apt || app.source == Source::Brew) {
        const QString explanation = app.source == Source::Apt
            ? Koi::tr("APT packages can share folders. Koi Store won’t delete personal files or backups.")
            : Koi::tr("Homebrew formulas can share folders. Koi Store won’t delete personal files or shared data.");
        return {{},explanation,{},RemovalReview::Scope::PackageOnly};
    }
    if (app.source == Source::File) return unavailable(Koi::tr("Open the installed package to remove it."));
    if (!eligible(app)) return unavailable(Koi::tr("The Flatpak installation could not be verified."));
    if (!standardTrash()) return unavailable(Koi::tr("The local Trash location could not be verified."));
    const auto problem = conflicts(app,false);
    if (!problem.isEmpty()) return unavailable(problem);
    PrivateData data(app);
    if (!data.folder.valid()) return unavailable(Koi::tr("No private Flatpak folder could be verified."));
    QString reason;
    const auto fingerprint = data.fingerprint(app,&reason);
    if (fingerprint.isEmpty()) return unavailable(reason);
    return {dataPath(app),{},fingerprint};
}

Result removeApp(const App &app, const QString &brew, const std::optional<RemovalReview> &cleanup) {
    if (!app.installed || app.protectedPackage) return {false,Koi::tr("This app cannot be removed here.")};
    if (cleanup && (!cleanup->available() || reviewRemoval(app) != *cleanup))
        return {false,Koi::tr("The app or its data changed. Nothing was removed. Review the app again.")};
    const auto removed = transact(app,Action::Remove,brew);
    if (!removed.ok) return removed;
    if (!cleanup) return {true,Koi::tr("%1 removed.").arg(app.name),removed.restart};
    if (!trash(app,*cleanup))
        return {true,Koi::tr("%1 removed. Data cleanup skipped. Check the app folder and Trash.").arg(app.name),removed.restart,false,Cleanup::Skipped};
    return {true,Koi::tr("%1 removed. Private data moved to Trash.").arg(app.name),removed.restart,false,Cleanup::Trashed};
}
}
