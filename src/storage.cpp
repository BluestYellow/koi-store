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
QList<Folder> userFolders(const App &app) {
    QList<Folder> paths;
    if (!app.installed || !validId(app.id)) return paths;
    auto add = [&](const QString &label, const QString &path, bool clean = false) {
        if (!QFileInfo(path).isDir()) return;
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
    // A package or formula name alone cannot establish exclusive ownership.
    add("Cache", cache + "/" + profile);
    add("Local state", QDir::homePath() + "/.local/state/" + app.id);
    return paths;
}
}

QList<Folder> folders(const App &app, const QString &brew) {
    auto result = userFolders(app);
    for (auto &folder : result) {
        if (!folder.disposable) continue;
        folder.fingerprint = cacheFingerprint(app,folder.path);
        folder.disposable = !folder.fingerprint.isEmpty();
    }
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
}
