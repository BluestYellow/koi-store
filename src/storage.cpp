#include "store.h"
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Store {
namespace {
constexpr int directoryFlags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;

// Resolve every component relative to an open directory. Never follow a link,
// including one substituted between the preview and the cleanup.
int openOwned(const QString &path) {
    const auto home = QDir::homePath();
    if (!path.startsWith(home + "/") || path != QDir::cleanPath(path)) return -1;
    int fd = open(QFile::encodeName(home), directoryFlags);
    if (fd < 0) return -1;
    for (const auto &part : path.mid(home.size() + 1).split('/')) {
        int next = openat(fd, QFile::encodeName(part), directoryFlags);
        close(fd);
        if (next < 0) return -1;
        struct stat s{};
        if (fstat(next, &s) || s.st_uid != geteuid()) {
            close(next);
            return -1;
        }
        fd = next;
    }
    return fd;
}

bool emptyDirectory(int fd, int depth = 0) {
    struct stat parent{};
    if (depth > 64 || fstat(fd, &parent) || parent.st_uid != geteuid()) {
        close(fd);
        return false;
    }
    DIR *dir = fdopendir(fd);
    if (!dir) {
        close(fd);
        return false;
    }
    bool ok = true;
    while (true) {
        errno = 0;
        const dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) ok = false;
            break;
        }
        const char *name = entry->d_name;
        if (!qstrcmp(name, ".") || !qstrcmp(name, "..")) continue;
        struct stat s{};
        if (fstatat(fd, name, &s, AT_SYMLINK_NOFOLLOW) || s.st_uid != geteuid() ||
            s.st_dev != parent.st_dev || S_ISLNK(s.st_mode)) {
            ok = false;
            continue;
        }
        if (S_ISDIR(s.st_mode)) {
            int child = openat(fd, name, directoryFlags);
            if (child < 0 || !emptyDirectory(child, depth + 1) || unlinkat(fd, name, AT_REMOVEDIR)) ok = false;
        } else if (!S_ISREG(s.st_mode) || unlinkat(fd, name, 0)) ok = false;
    }
    closedir(dir);
    return ok;
}

QList<Folder> userFolders(const App &app) {
    QList<Folder> paths;
    if (!app.installed || !validId(app.id)) return paths;
    auto add = [&](const QString &label, const QString &path, bool clean = false) {
        if (!QFileInfo(path).isDir()) return;
        if (clean) {
            const int fd = openOwned(path);
            clean = fd != -1;
            if (clean) close(fd);
        }
        paths << Folder{label, path, clean};
    };
    if (app.source == Source::Flatpak) {
        const auto base = QDir::homePath() + "/.var/app/" + app.id;
        add("App data", base + "/data");
        add("Settings", base + "/config");
        add("State", base + "/.local/state");
        add("Cache and temp", base + "/cache", true);
        add("Temporary files", base + "/tmp", true);
        if (paths.isEmpty()) add("App storage", base);
        return paths;
    }
    const auto config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const auto data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const auto cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    static const QHash<QString,QString> profiles {
        {"google-chrome-stable","google-chrome"}, {"google-chrome-beta","google-chrome-beta"},
        {"bitwarden","Bitwarden"}, {"antigravity-app","Antigravity"}, {"firefox-esr","mozilla/firefox"}
    };
    const auto profile = profiles.value(app.id, app.id);
    add("App data", data + "/" + app.id);
    if (profile != app.id) {
        add("Settings and profiles", config + "/" + profile);
        add("App data", data + "/" + profile);
    }
    if (app.id == "firefox" || app.id == "firefox-esr")
        add("Browser profiles", QDir::homePath() + "/.mozilla/firefox");
    add("Settings", config + "/" + app.id);
    if (QFileInfo(config + "/" + app.id + ".conf").isFile()) add("Settings folder", config);
    if (app.id.startsWith("cutefish-")) {
        const auto shortName = app.id.mid(9);
        if (QFileInfo(config + "/cutefish/" + shortName + ".conf").isFile()) add("Shared settings", config + "/cutefish");
        add("App data", data + "/cutefish/" + shortName);
    }
    static const QSet<QString> shared{"flatpak", "fontconfig", "mesa", "thumbnails", "cutefish", "pip", "homebrew"};
    const bool privateCache = app.source == Source::Apt && app.graphical && cache != config && cache != data &&
        cache.startsWith(QDir::homePath() + "/") &&
        !shared.contains(app.id.toLower()) && !profile.contains('/');
    add("Cache and temp", cache + "/" + profile, privateCache);
    if (app.source == Source::Apt && app.graphical &&
        QSet<QString>{"discord","bitwarden","antigravity-app"}.contains(app.id)) {
        for (const auto &dir : {"Cache","Code Cache","GPUCache"})
            add("App cache", config + "/" + profile + "/" + dir, true);
    }
    add("Local state", QDir::homePath() + "/.local/state/" + app.id);
    return paths;
}
}

QList<Folder> folders(const App &app, const QString &brew) {
    auto result = userFolders(app);
    if (!validId(app.id) || !app.installed) return result;
    if (!app.desktop.isEmpty()) result << Folder{"Launcher", QFileInfo(app.desktop).absolutePath()};
    if (app.source == Source::Flatpak) {
        const auto flag = "--" + app.scope;
        auto location = run("flatpak", {"info", flag, "--show-location", app.ref});
        if (location.ok) result << Folder{"Installation", location.text.trimmed()};
        auto permissions = run("flatpak", {"info", flag, "--show-permissions", app.ref});
        if (permissions.ok) {
            for (const auto &line : permissions.text.split('\n'))
                if (line.startsWith("filesystems="))
                    result << Folder{"Declared file access", line.mid(12).split(';', Qt::SkipEmptyParts).join(", ")};
        }
    } else if (app.source == Source::Brew) {
        auto prefix = run(brew, {"--prefix", app.id});
        if (prefix.ok) result << Folder{"Installation", prefix.text.trimmed()};
    } else if (app.source == Source::Apt) {
        auto files = run("dpkg-query", {"-L", app.arch == "all" ? app.id : app.id + ":" + app.arch});
        QSet<QString> included;
        for (const auto &line : files.text.split('\n')) {
            if (!line.startsWith('/') || !QFileInfo(line).isFile()) continue;
            const auto dir = QFileInfo(line).absolutePath();
            if (included.contains(dir) || dir.contains("/locale/") || dir.contains("/icons/") ||
                dir.contains("/man/") || dir.contains("/doc/") || dir.endsWith("/applications")) continue;
            included << dir;
            result << Folder{"Package files", dir};
            if (included.size() >= 12) break;
        }
    }
    return result;
}

Result clearCache(const App &app, const QStringList &approved) {
    bool found = false, ok = true;
    for (const auto &folder : userFolders(app)) {
        if (!folder.disposable || !approved.contains(folder.path)) continue;
        found = true;
        const int fd = openOwned(folder.path);
        if (fd < 0 || !emptyDirectory(fd)) ok = false;
    }
    if (!found) return {false, "No private cache or temporary folder is available."};
    if (!ok) return {false, "Some items were skipped. Links, shared files, and inaccessible items are left in place."};
    return {true, "Cache and temporary files cleared."};
}
}
