#include "imageupdates.h"
#include "store.h"
#include "i18n.h"
#include "brewsetup.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <future>
#include <QCollator>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace Store {
QString App::key() const {
    // The AppImage UUID identifies the installation even in the headless monitor.
    return QString::number(int(source)) + "|" + scope + "|" + origin + (isRuntime ? "|runtime/" : "|") + ref + "|" + id + "|" + arch + "|" +
           (source == Source::AppImage ? QString() : desktop) +
           (source == Source::Apt && desktop.isEmpty() && listing ? "|" + listing->component : QString());
}

// A component is a presentation identity only. Never infer it from a display
// name or substitute it for the full package key during a transaction.
QString App::componentId() const {
    if (!graphical) return {};
    QString component;
    if (source == Source::Flatpak) component = id;
    else if (source == Source::Apt) {
        if (listing && !listing->component.isEmpty()) component = listing->component;
        else if (!desktop.isEmpty()) component = desktop.section('/',-1);
    }
    if (component.endsWith(".desktop")) component.chop(8);
    return component;
}

QString App::channel() const {
    if (source == Source::Flatpak) return scope + "/" + origin;
    return source == Source::Apt ? "apt" : QString();
}

// Build read-only lookup tables before a catalog snapshot crosses to the UI.
void Catalog::prepareIndex() {
    indexedSize = -1;
    byKey.clear();
    components.clear();
    extensions.clear();
    inventories.clear();
    byKey.reserve(apps.size());
    for (int i = 0; i < apps.size(); ++i) {
        const auto &app = apps.at(i);
        if (app.lastKnownOnly) continue;
        byKey.insert(app.key(),i);
        const auto id = app.componentId();
        if (!id.isEmpty()) components[id].append(i);
        for (QString parent : app.extends) {
            if (parent.endsWith(".desktop")) parent.chop(8);
            auto &items = extensions[parent];
            if (items.isEmpty() || items.last() != i) items.append(i);
        }
    }
    for (auto filter : {Filter::Installed,Filter::System,Filter::Packages,Filter::Updates})
        inventories.insert(filter,search(filter,{}));
    indexSearch();
    indexedSize = apps.size();
}

QList<int> Catalog::alternatives(const App &app) const {
    const QString id = app.componentId();
    QList<int> result;
    if (id.isEmpty()) return result;
    if (indexedSize == apps.size()) return components.value(id);
    for (int i = 0; i < apps.size(); ++i)
        if (apps[i].graphical && apps[i].componentId() == id) result << i;
    return result;
}

QList<int> Catalog::addons(const App &parent) const {
    QList<int> items;
    const auto component = parent.componentId();
    if (component.isEmpty()) return items;
    const bool indexed = indexedSize == apps.size();
    const auto candidates = extensions.value(component);
    for (int n = 0; n < (indexed ? candidates.size() : apps.size()); ++n) {
        const int i = indexed ? candidates.at(n) : n;
        const auto &addon = apps.at(i);
        if (addon.source != parent.source || addon.extends.isEmpty() || addon.id == parent.id ||
            (!addon.extends.contains(component) && !addon.extends.contains(component + ".desktop"))) continue;
        if (addon.source == Source::Flatpak && (addon.scope != parent.scope || addon.origin != parent.origin ||
            addon.arch != parent.arch || addon.ref.section('/',2) != parent.ref.section('/',2))) continue;
        items << i;
    }
    return items;
}

int Catalog::rank(const App &app, const QString &requested) const {
    return (!requested.isEmpty() && !app.id.compare(requested,Qt::CaseInsensitive) ? 32 : 0)
        + (app.installed ? 16 : 0)
        + (app.source != Source::Flatpak || app.ref.endsWith("/stable") ? 8 : 0)
        + (!preferredChannel.isEmpty() && preferredChannel == app.channel() ? 4 : 0)
        + (app.source == Source::Flatpak ? 2 : 0) + (app.scope == "user" ? 1 : 0);
}

int Catalog::preferred(int index, const QString &requested) const {
    for (int other : alternatives(apps.at(index)))
        if (rank(apps.at(other),requested) > rank(apps.at(index),requested)) index = other;
    return index;
}

QString App::provider() const {
    switch (source) {
    case Source::Flatpak:
        if (!extends.isEmpty()) return "Flatpak Add-on";
        return isRuntime ? "Flatpak Runtime" : "Flatpak";
    case Source::Apt: return "Debian / APT";
    case Source::Brew: return "Homebrew";
    case Source::File: return "Local Debian package";
    case Source::AppImage: return "AppImage";
    case Source::Desktop: return system ? "System" : "Local launcher";
    }
    return {};
}

QString App::technology() const {
    switch (toolkit) {
    case Toolkit::Qt6: return "Qt 6";
    case Toolkit::Qt5: return "Qt 5";
    case Toolkit::Gtk4: return "GTK 4";
    case Toolkit::Gtk3: return "GTK 3";
    default: return {};
    }
}

QString App::toolkitEstimate() const {
    const auto name = technology();
    return name.isEmpty() ? QString() : Koi::tr("Likely %1").arg(name);
}

bool validId(const QString &id) {
    static const QRegularExpression re(R"(\A[A-Za-z0-9][A-Za-z0-9_.+@-]{0,254}\z)");
    return re.match(id).hasMatch();
}

Toolkit runtimeToolkit(const QString &runtime) {
    const QString branch = runtime.section('/', -1);
    if (runtime.startsWith("org.kde.Platform/")) {
        if (branch.startsWith("6.")) return Toolkit::Qt6;
        if (branch.startsWith("5.")) return Toolkit::Qt5;
    }
    if (runtime.startsWith("org.gnome.Platform/")) {
        if (branch.startsWith("3.")) return Toolkit::Gtk3;
        if (branch.toInt() >= 40) return Toolkit::Gtk4;
    }
    return Toolkit::Other;
}

Toolkit dependencyToolkit(const QString &s) {
    if (s.startsWith("libqt6") || s == "qt6-base") return Toolkit::Qt6;
    if (s.startsWith("libqt5") || s == "qt5-base") return Toolkit::Qt5;
    if (s.startsWith("libgtk-4-") || s.startsWith("libadwaita-1-")) return Toolkit::Gtk4;
    if (s.startsWith("libgtk-3-")) return Toolkit::Gtk3;
    return Toolkit::Other;
}

Catalog::Matches Catalog::groupResults(const QList<int> &results) const {
    Matches groups;
    for (int index : results) {
        const auto &app = apps.at(index);
        if (app.graphical) groups.applications << index;
        else if (app.library || app.summary.contains("shared library",Qt::CaseInsensitive) ||
                 app.summary.startsWith("Library for ",Qt::CaseInsensitive)) groups.libraries << index;
        else groups.tools << index;
    }
    return groups;
}

QList<int> Catalog::search(Filter filter, QString query) const {
    query = query.simplified();
    if (query.isEmpty() && indexedSize == apps.size() && inventories.contains(filter))
        return inventories.value(filter);
    if (filter == Filter::Discover && !query.isEmpty()) return groupComponents(discoverMatches(query),query);
    if (!query.isEmpty() && (filter == Filter::AllApps || filter == Filter::Installed)) {
        auto matches = discoverMatches(query);
        matches.removeIf([&](int i) {
            const auto &app = apps.at(i);
            return !app.graphical || (filter == Filter::Installed && !app.installed);
        });
        // Installed displays every installation, never a preferred uninstalled variant.
        if (filter == Filter::Installed) return matches;
        return groupComponents(matches,query);
    }
    const auto words = query.toLower().split(' ', Qt::SkipEmptyParts);
    QList<int> exact, matches;
    QSet<QString> seenUpdates;
    for (int i = 0; i < apps.size(); ++i) {
        const auto &a = apps[i];
        if (a.lastKnownOnly && filter != Filter::Updates) continue;
        if (a.isRuntime && filter != Filter::Updates && filter != Filter::Packages) continue;
        if (filter == Filter::Updates && !a.next.isEmpty()) {
            if (seenUpdates.contains(a.updateId())) continue;
            seenUpdates.insert(a.updateId());
        }
        switch (filter) {
        case Filter::Activity: return {}; // Activity displays jobs, not catalog entries.
        case Filter::Discover: if (!a.graphical && query.isEmpty()) continue; break;
        case Filter::AllApps: if (!a.graphical) continue; break;
        case Filter::Installed: if (!a.installed || !a.graphical) continue; break;
        case Filter::Updates: if (!a.installed || a.next.isEmpty()) continue; break;
        case Filter::Flatpak: if (a.source != Source::Flatpak) continue; break;
        case Filter::Debian: if (a.source != Source::Apt) continue; break;
        case Filter::Brew: if (a.source != Source::Brew) continue; break;
        case Filter::System: if (!a.installed || !a.system) continue; break;
        case Filter::Packages: if (!a.installed) continue; break;
        }
        if (!std::all_of(words.begin(), words.end(), [&](const QString &w) {
            if (!a.graphical && a.source == Source::Apt)
                return a.id.contains(w) || a.summary.contains(w,Qt::CaseInsensitive);
            return a.id.contains(w, Qt::CaseInsensitive) || (a.id != a.name && a.name.contains(w, Qt::CaseInsensitive))
                || a.summary.contains(w, Qt::CaseInsensitive)
                || (a.graphical && a.listing && (a.listing->keywords.contains(w,Qt::CaseInsensitive)
                    || a.componentId().contains(w,Qt::CaseInsensitive)));
        })) continue;
        if (!query.isEmpty() && (a.name.compare(query, Qt::CaseInsensitive) == 0 ||
                                 (a.id != a.name && a.id.compare(query, Qt::CaseInsensitive) == 0)))
            exact << i;
        else matches << i;
    }
    if (filter == Filter::Installed || filter == Filter::System || filter == Filter::Packages) {
        QCollator names(QLocale(QLocale::English,QLocale::UnitedStates));
        names.setNumericMode(true);
        names.setCaseSensitivity(Qt::CaseInsensitive);
        std::stable_sort(matches.begin(),matches.end(),[&](int i,int j) {
            return names.compare(apps.at(i).name,apps.at(j).name) < 0;
        });
    }
    if (filter == Filter::Updates) {
        std::stable_sort(matches.begin(),matches.end(),[&](int i,int j) {
            return apps.at(i).updatePriority() < apps.at(j).updatePriority();
        });
    }
    exact.append(matches);
    if (filter != Filter::Discover && filter != Filter::AllApps) return exact;

    return groupComponents(exact,query);
}

QList<int> Catalog::groupComponents(const QList<int> &matches, const QString &requested) const {
    // A query matching only one package should still offer all variants on
    // the detail page. Compute the default once per component in a single pass.
    QHash<QString,int> positions;
    QList<int> grouped;
    for (int index : matches) {
        const auto id = apps[index].componentId();
        if (!id.isEmpty()) {
            if (positions.contains(id)) continue;
            positions.insert(id,grouped.size());
        }
        grouped << index;
    }
    if (indexedSize == apps.size()) {
        for (int &index : grouped)
            if (apps.at(index).graphical) index = preferred(index,requested);
        return grouped;
    }
    for (int i = 0; i < apps.size(); ++i) {
        if (!apps[i].graphical) continue;
        auto pos = positions.constFind(apps[i].componentId());
        if (pos != positions.cend() && rank(apps[i],requested) > rank(apps[grouped[*pos]],requested)) grouped[*pos] = i;
    }
    return grouped;
}

int Catalog::find(const QString &key) const {
    if (indexedSize == apps.size()) return byKey.value(key,-1);
    for (int i = 0; i < apps.size(); ++i)
        if (!apps[i].lastKnownOnly && apps[i].key() == key) return i;
    return -1;
}

Result run(const QString &program, const QStringList &args, int timeoutMs, const TextCallback &onLine) {
    if (program.isEmpty()) return {false, Koi::tr("This provider is unavailable.")};
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C.UTF-8");
    env.insert("LANGUAGE", "en_US");
    env.insert("HOMEBREW_NO_AUTO_UPDATE", "1");
    if (args.value(0) == "uninstall" && args.value(1) == "--formula") {
        env.insert("HOMEBREW_NO_AUTOREMOVE", "1");
        env.insert("HOMEBREW_NO_INSTALL_CLEANUP", "1");
    }
    env.insert("HOMEBREW_NO_ANALYTICS", "1");
    env.insert("HOMEBREW_NO_ENV_HINTS", "1");
    process.setProcessEnvironment(env);
    process.setStandardInputFile(QProcess::nullDevice());
    QByteArray outputBytes;
    if (onLine) {
        QObject::connect(&process,&QProcess::readyReadStandardOutput,&process,[&] {
            while (process.canReadLine()) {
                const auto line = process.readLine();
                outputBytes += line;
                onLine(QString::fromUtf8(line).trimmed());
            }
        });
    }
    // Give writes a grace period to unwind and stop their subprocesses together.
    const bool write = timeoutMs < 0;
    if (write) {
        timeoutMs = 31 * 60 * 1000;
        process.start("/usr/bin/timeout",QStringList{"--kill-after=15s","30m",program} + args,QIODevice::ReadOnly);
    } else process.start(program, args, QIODevice::ReadOnly);
    if (!process.waitForStarted()) return {false, program + " — " + process.errorString()};
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished();
        return {false, Koi::tr("%1 timed out.").arg(program),false,false,Cleanup::None,{},-1,true};
    }
    if (write && (process.exitCode() == 124 || process.exitCode() == 137 || process.exitStatus() == QProcess::CrashExit))
        return {false,Koi::tr("%1 timed out or was interrupted. Refresh and check the installed version before retrying.").arg(program),
                false,false,Cleanup::None,{},process.exitCode(),process.exitCode() == 124};
    outputBytes += process.readAllStandardOutput();
    const auto output = QString::fromUtf8(outputBytes);
    if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0)
        return {true, output};
    if (program == "dpkg-query" && args.value(0) == "-S" && !output.isEmpty()) return {true, output};
    QString error = QString::fromUtf8(process.readAllStandardError()).trimmed();
    if (error.isEmpty()) error = output.trimmed();
    Result failure{false,error.isEmpty() ? Koi::tr("%1 failed.").arg(program) : error.right(1600)};
    if (process.exitStatus() == QProcess::NormalExit) failure.exitCode = process.exitCode();
    return failure;
}

QSet<QString> flathubRemotes(const QString &output) {
    QSet<QString> names;
    for (const auto &line : output.split('\n', Qt::SkipEmptyParts)) {
        if (line.section('\t',2,2).contains("disabled")) continue;
        const auto url = QUrl(line.section('\t',1,1)).adjusted(QUrl::StripTrailingSlash);
        if (url == QUrl("https://dl.flathub.org/repo") || url == QUrl("https://flathub.org/repo"))
            names.insert(line.section('\t',0,0));
    }
    return names;
}

static bool mergeFlatpak(Catalog &catalog, QSet<QString> &refs, const QString &scope,
                         const QString &output, bool installed, const QSet<QString> &flathub, bool runtime = false) {
    QSet<QString> installations;
    static const QRegularExpression invalid(R"([\x00-\x08\x0b-\x1f\x7f\x{fffd}])");
    for (const auto &line : output.split('\n', Qt::SkipEmptyParts)) {
        const auto f = line.split('\t');
        if (installed && (f.size() != 6 || !validId(f[5]) || invalid.match(line).hasMatch())) return false;
        if (f.size() != 6) continue;
        App app;
        app.source = Source::Flatpak;
        app.scope = scope;
        app.isRuntime = runtime;
        app.protectedPackage = runtime;
        const QString prefix = runtime ? "runtime/" : "app/";
        app.ref = f[0].startsWith(prefix) ? f[0].mid(prefix.size()) : f[0];
        app.id = app.ref.section('/', 0, 0);
        app.arch = app.ref.section('/', 1, 1);
        if (app.ref.count('/') != 2 || !validId(app.id) || !validId(app.arch) ||
            !validId(app.ref.section('/', 2))) {
            if (installed) return false;
            continue;
        }
        // Within a scope an installed ref has exactly one origin and version.
        if (installed) {
            if (installations.contains(app.ref)) return false;
            installations.insert(app.ref);
        }
        app.name = !installed || f[1].isEmpty() ? app.id.section('.', -1) : f[1];
        if (app.name.isEmpty()) app.name = app.id;
        app.name[0] = app.name[0].toUpper();
        if (installed) {
            app.summary = f[2];
            app.version = f[3];
        }
        app.runtime = f[installed ? 4 : 1];
        app.origin = f[installed ? 5 : 2];
        app.flathub = !runtime && flathub.contains(app.origin) && app.ref.endsWith("/stable");
        app.toolkit = runtimeToolkit(app.runtime);
        app.icon = app.id;
        app.graphical = !runtime;
        app.installed = installed;
        if (refs.contains(app.key())) continue;
        if (!installed) {
            app.listing = std::make_shared<Listing>();
            app.listing->installedSize = f[3].simplified();
            app.listing->downloadSize = f[4].simplified();
            app.catalogCommit = f[5].trimmed();
        }
        refs.insert(app.key());
        catalog.apps.append(app);
        if (!runtime) ++catalog.flatpaks;
    }
    return true;
}

// Validate the whole reply for a scope before publishing any revision.
static bool applyFlatpakUpdates(Catalog &catalog, const QString &scope, const QString &reply) {
    static const QRegularExpression commit(R"(\A(?:[0-9a-f]{12}|[0-9a-f]{64})\z)");
    QHash<QString,int> installed;
    for (int i = 0; i < catalog.apps.size(); ++i) {
        const auto &app = catalog.apps.at(i);
        if (app.installed && app.scope == scope) installed.insert(app.flatpakRef(),i);
    }
    QHash<int,QStringList> rows;
    for (const auto &line : reply.split('\n',Qt::SkipEmptyParts)) {
        const auto fields = line.split('\t');
        const int index = installed.value(fields.first(),-1);
        if (fields.size() != 5 || index < 0 || rows.contains(index) || !validId(fields[1]) ||
            catalog.apps.at(index).origin != fields[1] || !commit.match(fields[4]).hasMatch() ||
            line.contains(QChar::Null) || line.contains(QChar::ReplacementCharacter)) return false;
        rows.insert(index,fields);
    }
    for (const auto &[index,fields] : std::as_const(rows).asKeyValueRange()) {
        auto &app = catalog.apps[index];
        app.catalogCommit = fields[4];
        app.next = fields[2].trimmed();
        if (app.next.isEmpty() || app.next == app.version) app.next = "Revision " + app.catalogCommit;
        app.updateBytes = downloadBytes(fields[3]);
    }
    return true;
}

void addFlatpaks(Catalog &catalog, bool refresh, bool checkUpdates, const QStringList &scopes) {
    if (QStandardPaths::findExecutable("flatpak").isEmpty()) {
        catalog.flatpakState = FlatpakState::Missing;
        catalog.warnings << Koi::tr("Flatpak was not found. Open Software Sources for setup instructions.");
        return;
    }
    // Only overlap read-only startup queries. Keep refresh and update checks serialized.
    if (!refresh && !checkUpdates && !catalog.monitorOnly && scopes.size() == 2) {
        auto read = [](QString scope) {
            Catalog data;
            addFlatpaks(data,false,false,{scope});
            return data;
        };
        auto second = std::async(std::launch::async,read,scopes.last());
        auto first = read(scopes.first());
        auto other = second.get();
        catalog.apps += std::move(first.apps);
        catalog.apps += std::move(other.apps);
        catalog.flatpaks += first.flatpaks + other.flatpaks;
        catalog.warnings += first.warnings + other.warnings;
        for (auto state : {FlatpakState::Configured, FlatpakState::Unavailable,
                           FlatpakState::Disabled, FlatpakState::NoSources, FlatpakState::Missing}) {
            if (first.flatpakState == state || other.flatpakState == state) {
                catalog.flatpakState = state;
                break;
            }
        }
        return;
    }
    bool failed = false, configured = false, disabled = false;
    const QString columns = "--columns=ref,name,description,version,runtime,origin";
    for (const QString &scope : scopes) {
        const QString flag = "--" + scope;
        auto local = run("flatpak", {"list", flag, "--app", columns});
        if (!local.ok) {
            failed = true;
            catalog.warnings << "Flatpak (" + scope + ") — " + local.text;
            continue;
        }
        const auto remotes = run("flatpak", {"remotes", flag, "--show-disabled", "--columns=name,url,options"}, 2000);
        bool enabled = false;
        if (!remotes.ok) {
            failed = true;
            catalog.warnings << Koi::tr("Flatpak sources (%1) — %2").arg(scope,remotes.text);
        } else for (const auto &line : remotes.text.split('\n',Qt::SkipEmptyParts)) {
            if (line.section('\t',2,2).contains("disabled")) disabled = true;
            else enabled = true;
        }
        configured |= enabled;
        const auto flathub = flathubRemotes(remotes.ok ? remotes.text : QString());
        const auto platforms = run("flatpak", {"list",flag,"--runtime","--all",columns});
        // Stage both lists together. A partial scope cannot establish a removal
        // or safely distinguish an installed app from a remote-only listing.
        Catalog inventory;
        QSet<QString> refs;
        if (!platforms.ok || !mergeFlatpak(inventory,refs,scope,local.text,true,flathub) ||
            !mergeFlatpak(inventory,refs,scope,platforms.text,true,flathub,true)) {
            failed = true;
            catalog.warnings << (platforms.ok ? Koi::tr("Flatpak returned an incomplete inventory for %1.").arg(scope)
                                              : "Flatpak runtimes — " + platforms.text);
            continue;
        }
        catalog.apps += std::move(inventory.apps);
        catalog.flatpaks += inventory.flatpaks;
        if (!catalog.monitorOnly) {
            // Avoid making the CLI parse AppStream again for display fields.
            QStringList args{"remote-ls", flag, "--app",
                             "--columns=ref,runtime,origin,installed-size,download-size,commit"};
            if (!refresh) args << "--cached";
            auto remote = run("flatpak", args, 45000);
            if (!remote.ok) {
                if (refresh) {
                    catalog.warnings << "Flatpak catalog — " + remote.text;
                    remote = run("flatpak", args << "--cached");
                } else catalog.warnings << "Flatpak cache — " + remote.text;
            }
            if (!refresh && remote.ok && remote.text.isEmpty()) {
                if (enabled)
                    catalog.warnings << Koi::tr("Flatpak has no cached catalog for %1. Refresh to load it.").arg(scope);
            }
            if (remote.ok) mergeFlatpak(catalog, refs, scope, remote.text, false, flathub);
            const auto base = scope == "user" ? qEnvironmentVariable("FLATPAK_USER_DIR",
                QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/flatpak")
                : qEnvironmentVariable("FLATPAK_SYSTEM_DIR","/var/lib/flatpak");
            QSet<QString> catalogs;
            for (const auto &app : std::as_const(catalog.apps))
                if (app.scope == scope && validId(app.origin) && validId(app.arch))
                    catalogs.insert(app.origin + "/" + app.arch);
            if (refresh && !catalogs.isEmpty()) {
                const auto result = run("flatpak",{"update",flag,"--appstream","--noninteractive"},60000);
                if (!result.ok) catalog.warnings << "AppStream — " + result.text;
            }
            for (const auto &key : catalogs)
                readFlatpakMetadata(catalog,base + "/appstream/" + key + "/active/appstream.xml.gz",scope,key.section('/',0,0));
        }
        if (!checkUpdates) continue;
        auto updates = run("flatpak", {"remote-ls", flag, "--updates","--all",
                                      "--columns=ref,origin,version,download-size,commit"}, 60000);
        if (!updates.ok) catalog.warnings << "Flatpak updates — " + updates.text;
        else if (!applyFlatpakUpdates(catalog,scope,updates.text))
            catalog.warnings << Koi::tr("Flatpak returned an incomplete update list.");
    }
    if (checkUpdates && !scopes.isEmpty() && catalog.warnings.isEmpty())
        catalog.confirmedUpdates.insert(Source::Flatpak);
    catalog.flatpakState = configured ? FlatpakState::Configured :
                           failed ? FlatpakState::Unavailable :
                           disabled ? FlatpakState::Disabled : FlatpakState::NoSources;
}

QString brewPath() {
    QStringList paths{"/home/linuxbrew/.linuxbrew/bin", QDir::homePath() + "/.linuxbrew/bin"};
    const auto prefix = brewPrefix(QDir::home().canonicalPath());
    if (!prefix.isEmpty()) paths << prefix + "/bin";
    paths << "/usr/local/bin";
    auto path = QStandardPaths::findExecutable("brew",paths);
    return path.isEmpty() ? QStandardPaths::findExecutable("brew") : path;
}

void addBrew(Catalog &catalog, bool checkUpdates, const QString &executable) {
    catalog.brew = executable;
    if (catalog.brew.isEmpty()) return;
    auto installed = run(catalog.brew, {"list", "--formula", "--versions"});
    QHash<QString, QString> versions, descriptions;
    QSet<QString> ids; QHash<QString,QString> outdated;
    if (!installed.ok) {
        catalog.warnings << "Homebrew — " + installed.text;
        return;
    }
    static const QRegularExpression invalid(R"([\s\x00-\x1f\x7f\x{fffd}])");
    for (const auto &line : installed.text.split('\n', Qt::SkipEmptyParts)) {
        auto fields = line.split(' ');
        const auto id = fields.takeFirst();
        if (!validId(id) || versions.contains(id) || fields.isEmpty() || fields.removeDuplicates() ||
            std::any_of(fields.cbegin(),fields.cend(),[](const QString &version) {
                return version.isEmpty() || invalid.match(version).hasMatch();
            })) {
            catalog.warnings << Koi::tr("Homebrew returned an incomplete inventory.");
            return;
        }
        ids << id;
        versions.insert(id,fields.join(' '));
    }
    if (!catalog.monitorOnly) {
        auto available = run(catalog.brew, {"formulae"}, 60000);
        if (available.ok) {
            for (const auto &id : available.text.split('\n', Qt::SkipEmptyParts)) ids << id.trimmed();
        } else catalog.warnings << "Homebrew — " + available.text;
    }
    if (checkUpdates) {
        auto updates = run(catalog.brew, {"outdated", "--formula", "--json=v2"}, 60000);
        if (!updates.ok) catalog.warnings << "Homebrew — " + updates.text;
        else {
            const auto entries = QJsonDocument::fromJson(updates.text.toUtf8()).object().value("formulae");
            if (!entries.isArray()) catalog.warnings << Koi::tr("Homebrew returned an invalid update list.");
            for (const auto &entry : entries.toArray()) {
                const auto item = entry.toObject();
                const auto name = item["name"].toString();
                const auto version = item["current_version"].toString();
                auto local = versions.value(name).split(' ',Qt::SkipEmptyParts);
                const auto reported = item.value("installed_versions");
                QStringList expected;
                for (const auto &value : reported.toArray()) expected.append(value.toString());
                local.sort();
                expected.sort();
                if (!validId(name) || version.isEmpty() || invalid.match(version).hasMatch() ||
                    outdated.contains(name) || local.isEmpty() || local.contains(version) ||
                    (!reported.isUndefined() && expected != local)) {
                    catalog.warnings << Koi::tr("Homebrew returned an invalid update list.");
                    outdated.clear();
                    break;
                }
                outdated.insert(name,version);
            }
        }
    }
    if (checkUpdates && catalog.warnings.isEmpty()) catalog.confirmedUpdates.insert(Source::Brew);
    // One bulk lookup for search and list rows. Only the inventory above
    // decides which names can become transaction targets.
    if (!catalog.monitorOnly && !ids.isEmpty()) {
        const auto result = run(catalog.brew,{"desc","--formula","--name","/.*/"},8000);
        if (result.ok) for (const auto &line : result.text.split('\n',Qt::SkipEmptyParts)) {
            const auto separator = line.indexOf(": ");
            if (separator < 1) continue;
            const auto name = line.left(separator);
            const auto summary = line.mid(separator+2).simplified();
            if (ids.contains(name) && !summary.isEmpty()) descriptions.insert(name,summary);
        }
    }
    for (const auto &id : ids) {
        if (!validId(id)) continue;
        App a;
        a.source = Source::Brew;
        a.id = a.name = id;
        a.installed = versions.contains(id);
        a.version = versions.value(id);
        a.next = outdated.value(id);
        a.summary = descriptions.value(id,Koi::tr("Linux formula"));
        a.icon = "utilities-terminal";
        catalog.apps << a;
    }
}

static void prepareBrowseCatalog(Catalog &catalog) {
    QHash<QString,int> ids;
    for (int i = 0; i < catalog.apps.size(); ++i) {
        const auto &app = catalog.apps.at(i);
        if (app.source != Source::Apt || !app.listing || app.listing->component.isEmpty()) continue;
        auto id = app.listing->component.toLower();
        if (id.endsWith(".desktop")) id.chop(8);
        ids.insert(id,i);
    }
    // AppStream can fill in names and artwork missing from a cached Flatpak summary.
    for (auto &app : catalog.apps) {
        if (app.source != Source::Flatpak || app.isRuntime) continue;
        auto index = ids.value(app.id.toLower(), -1);
        if (index < 0) continue;
        const auto &meta = catalog.apps.at(index);
        app.listing = app.listing ? std::make_shared<Listing>(*app.listing) : std::make_shared<Listing>();
        if (app.listing->categories.isEmpty()) app.listing->categories = meta.listing->categories;
        if (app.listing->keywords.isEmpty()) app.listing->keywords = meta.listing->keywords;
        if (app.summary.isEmpty()) app.summary = meta.summary;
        if (!app.installed) {
            app.name = meta.name;
            app.icon = meta.icon;
        }
    }
    sortCatalog(catalog);
    catalog.prepareIndex();
}

Catalog readSources(const Reader &flatpak, const Reader &debian, const Reader &homebrew, CatalogReady progress, bool monitorOnly) {
    using namespace std::chrono_literals;
    auto start = [monitorOnly](Reader reader) {
        return std::async(std::launch::async,[reader,monitorOnly] {
            Catalog result;
            result.monitorOnly = monitorOnly;
            reader(result);
            return result;
        });
    };
    auto fp = start(flatpak), apt = start(debian), brew = start(homebrew);
    Catalog catalog;
    catalog.monitorOnly = monitorOnly;
    for (int pending = 3; pending;) {
        for (auto job : {&fp,&apt,&brew}) {
            if (!job->valid() || job->wait_for(10ms) != std::future_status::ready) continue;
            auto result = job->get();
            if (job == &fp) {
                catalog.flatpaks = result.flatpaks;
                catalog.flatpakState = result.flatpakState;
            } else if (job == &brew) catalog.brew = result.brew;
            const auto source = job == &fp ? Source::Flatpak : job == &apt ? Source::Apt : Source::Brew;
            if (!result.warnings.isEmpty()) catalog.incomplete.insert(source);
            else if (result.checkedSource(source)) catalog.confirmedUpdates.insert(source);
            catalog.warnings += result.warnings;
            const bool publish = --pending && !monitorOnly && progress && !result.apps.isEmpty();
            catalog.apps += std::move(result.apps);
            if (publish) {
                Catalog partial = catalog;
                sortCatalog(partial);
                partial.prepareIndex();
                progress(std::move(partial));
            }
        }
    }
    if (!monitorOnly) prepareBrowseCatalog(catalog);
#if defined(__GLIBC__)
    // The parsing workers have released their temporary metadata by now.
    // Return unused arena pages once per snapshot, away from the GUI thread.
    malloc_trim(0);
#endif
    return catalog;
}

Catalog load(bool refresh, bool checkUpdates, std::optional<Source> only, bool background, CatalogReady progress, const QString &imageId) {
    const auto includes = [&](Source source) { return !only || source == *only; };
    auto catalog = readSources([&](Catalog &data) {
        addFlatpaks(data, refresh && includes(Source::Flatpak), checkUpdates && includes(Source::Flatpak));
    },[&](Catalog &data) {
        if (refresh && !background && checkUpdates && includes(Source::Apt)) {
            auto result = refreshApt();
            if (!result.ok) data.warnings << "APT refresh — " + result.text;
        }
        addDebian(data);
        Image::addInstalled(data);
    },[&](Catalog &data) {
        addBrew(data, checkUpdates && includes(Source::Brew), brewPath());
    },std::move(progress),background);
    if (checkUpdates && includes(Source::AppImage)) Image::checkUpdates(catalog,imageId);
    return catalog;
}

void sortCatalog(Catalog &catalog) {
    std::sort(catalog.apps.begin(), catalog.apps.end(), [](const App &a, const App &b) {
        if (a.graphical != b.graphical) return a.graphical;
        if (a.toolkit != b.toolkit) return a.toolkit < b.toolkit;
        if (a.source != b.source) return a.source < b.source;
        int cmp = a.name.compare(b.name, Qt::CaseInsensitive);
        return cmp ? cmp < 0 : a.key() < b.key();
    });
}
}
