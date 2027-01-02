#include "i18n.h"
#include "store.h"
#include "appimage.h"
#include "packagepolicy.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <appstream.h>
#include <apt-pkg/cachefile.h>
#include <apt-pkg/error.h>
#include <apt-pkg/init.h>
#include <apt-pkg/policy.h>
#include <apt-pkg/pkgrecords.h>
#include <algorithm>
#include <apt-pkg/pkgsystem.h>
#include <apt-pkg/version.h>

namespace Store {
int Catalog::addComponent(int package, const QString &component) {
    if (apps.at(package).listing && !apps.at(package).listing->component.isEmpty()) {
        auto extra = apps.at(package);
        extra.desktop.clear();
        extra.name = extra.id;
        extra.summary.clear();
        extra.icon.clear();
        package = apps.size();
        apps.append(std::move(extra));
    }
    auto &item = apps[package];
    item.listing = std::make_shared<Listing>();
    item.listing->component = component;
    item.graphical = true;
    return package;
}

namespace {
using Index = QHash<QString, int>;

QStringList strings(GPtrArray *values) {
    QStringList out;
    if (values) for (uint i = 0; i < values->len; ++i)
        out << QString::fromUtf8(static_cast<const char *>(g_ptr_array_index(values,i)));
    return out;
}

void describe(Listing &listing, AsComponent *component) {
    listing.categories = strings(as_component_get_categories(component));
    listing.keywords = strings(as_component_get_keywords(component)).join(' ');
    auto releases = as_component_get_releases_plain(component);
    if (!releases) return;
    for (uint i = 0; i < as_release_list_len(releases); ++i) {
        auto release = as_release_list_index(releases,i);
        if (as_release_get_kind(release) == AS_RELEASE_KIND_DEVELOPMENT) continue;
        const qint64 timestamp = as_release_get_timestamp(release);
        if (timestamp > listing.latest) {
            listing.previous = listing.latest;
            listing.latest = timestamp;
        } else if (timestamp < listing.latest) listing.previous = qMax(timestamp,listing.previous);
    }
}

void metadata(Catalog &catalog, const Index &packages, Index &launchers) {
    g_autoptr(AsPool) pool = as_pool_new();
    // The scoped Flatpak reader already loads each remote. Loading it again
    // here duplicates its XML tree and cannot provide APT package identities.
    as_pool_remove_flags(pool,AS_POOL_FLAG_LOAD_FLATPAK);
    as_pool_set_locale(pool, "en_US");
    g_autoptr(GError) error = nullptr;
    if (!as_pool_load(pool, nullptr, &error)) {
        catalog.warnings << "AppStream — " + QString::fromUtf8(error->message);
        return;
    }
    g_autoptr(AsComponentBox) box = as_pool_get_components_by_kind(pool, AS_COMPONENT_KIND_DESKTOP_APP);
    QSet<QString> seen;
    for (uint i = 0; i < as_component_box_len(box); ++i) {
        auto component = as_component_box_index(box, i);
        const QString package = QString::fromUtf8(as_component_get_pkgname(component));
        QString id = QString::fromUtf8(as_component_get_id(component));
        if (id.endsWith(".desktop")) id.chop(8);
        const int index = packages.value(package, -1);
        const auto key = package + "/" + id;
        if (index < 0 || id.isEmpty() || seen.contains(key)) continue;
        seen.insert(key);
        const auto slot = catalog.addComponent(index,QString::fromUtf8(as_component_get_id(component)));
        App &app = catalog.apps[slot];
        describe(*app.listing,component);
        if (auto desktop = as_component_get_launchable(component,AS_LAUNCHABLE_KIND_DESKTOP_ID)) {
            for (const auto &file : strings(as_launchable_get_entries(desktop)))
                if (file.endsWith(".desktop") && !file.contains('/'))
                    launchers.insert(package + "/" + file.chopped(8),slot);
        }
        const auto name = QString::fromUtf8(as_component_get_name(component));
        if (!name.isEmpty()) app.name = name;
        app.summary = QString::fromUtf8(as_component_get_summary(component));
        if (auto icon = as_component_get_icon_by_size(component, 64, 64))
            app.icon = QString::fromUtf8(as_icon_get_filename(icon));
        if (app.icon.isEmpty()) app.icon = id;
    }
    g_autoptr(AsComponentBox) addons = as_pool_get_components_by_kind(pool,AS_COMPONENT_KIND_ADDON);
    for (uint i = 0; i < as_component_box_len(addons); ++i) {
        auto component = as_component_box_index(addons,i);
        const auto package = QString::fromUtf8(as_component_get_pkgname(component));
        const int index = packages.value(package,-1);
        if (index < 0) continue;
        auto &addon = catalog.apps[index];
        addon.extends.append(strings(as_component_get_extends(component)));
        if (!addon.graphical) {
            const auto name = QString::fromUtf8(as_component_get_name(component));
            if (!name.isEmpty()) addon.name = name;
        }
    }

}

void desktops(Catalog &catalog, const Index &packages, Index &launchers) {
    QStringList files;
    QSet<QString> seen;
    for (const auto &root : QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation)) {
        if (root.contains("/flatpak/exports/")) continue;
        QDir dir(root);
        for (const auto &file : dir.entryList({"*.desktop"}, QDir::Files)) {
            if (seen.contains(file)) continue;
            seen << file;
            files << dir.absoluteFilePath(file);
        }
    }
    QHash<QString, QString> owners;
    if (!files.isEmpty()) {
        // dpkg-query may return partial results and a nonzero status for user launchers.
        QStringList owned;
        for (auto path : files) if (path.startsWith("/usr/share/")) owned << path;
        if (!owned.isEmpty()) {
            auto result = run("dpkg-query", QStringList{"-S"} + owned);
            for (const auto &line : result.text.split('\n')) {
                if (!line.contains(": /")) continue;
                owners[line.section(": ", 1)] = line.section(':', 0, 0);
            }
        }
    }
    for (int i = 0; i < catalog.apps.size(); ++i) {
        const auto &app = catalog.apps.at(i);
        if (app.installed && app.graphical) {
            const auto key = app.id + "/" + app.componentId();
            if (!launchers.contains(key)) launchers.insert(key,i);
        }
    }
    for (const auto &path : files) {
        g_autoptr(GKeyFile) file = g_key_file_new();
        if (!g_key_file_load_from_file(file, QFile::encodeName(path), G_KEY_FILE_NONE, nullptr)) continue;
        auto value = [&](const char *key) {
            g_autofree char *v = g_key_file_get_locale_string(file, "Desktop Entry", key, "en_US", nullptr);
            return QString::fromUtf8(v);
        };
        if (value("Type") != "Application" || value("Name").isEmpty() ||
            !value("X-Flatpak").isEmpty() || value("Hidden") == "true" || value("NoDisplay") == "true") continue;
        const auto owner = owners.value(path);
        const auto component = QFileInfo(path).completeBaseName();
        int idx = launchers.value(owner + "/" + component,packages.value(owner,-1));
        if (idx < 0 || !catalog.apps[idx].installed) {
            App app;
            app.source = Source::Desktop;
            app.id = QFileInfo(path).completeBaseName();
            app.installed = true;
            idx = catalog.apps.size();
            catalog.apps << app;
        }
        if (!catalog.apps.at(idx).desktop.isEmpty() ||
            (catalog.apps.at(idx).listing && !catalog.apps.at(idx).listing->component.isEmpty() &&
             !launchers.contains(owner + "/" + component))) {
            // One package can ship multiple independently launchable applications.
            App extra = catalog.apps.at(idx);
            extra.listing.reset();
            extra.summary.clear();
            extra.icon.clear();
            catalog.apps.append(extra);
            idx = catalog.apps.size() - 1;
        }
        auto &app = catalog.apps[idx];
        app.graphical = true;
        app.desktop = path;
        app.listing = app.listing ? std::make_shared<Listing>(*app.listing) : std::make_shared<Listing>();
        app.listing->categories.append(value("Categories").split(';',Qt::SkipEmptyParts));
        app.listing->keywords += " " + value("Keywords");
        app.system = Policy::desktopPackage(app.id) || (app.source == Source::Desktop && path.startsWith("/usr/")) || app.protectedPackage;
        app.name = value("Name");
        if (!value("Icon").isEmpty()) app.icon = value("Icon");
        if (!value("Comment").isEmpty()) app.summary = value("Comment");
    }
}
}

void readFlatpakMetadata(Catalog &catalog, const QString &path, const QString &scope, const QString &origin) {
    if (!QFileInfo::exists(path)) return;
    g_autoptr(AsMetadata) data = as_metadata_new();
    as_metadata_set_format_style(data,AS_FORMAT_STYLE_CATALOG);
    as_metadata_set_locale(data,"en_US");
    g_autoptr(GFile) file = g_file_new_for_path(QFile::encodeName(path));
    if (!as_metadata_parse_file(data,file,AS_FORMAT_KIND_XML,nullptr)) {
        catalog.warnings << Koi::tr("Unable to read the AppStream catalog for %1").arg(origin);
        return;
    }
    Index refs;
    for (int i = 0; i < catalog.apps.size(); ++i) {
        const auto &app = catalog.apps.at(i);
        if (app.source == Source::Flatpak && app.scope == scope && app.origin == origin)
            refs.insert(app.flatpakRef(),i);
    }
    auto box = as_metadata_get_components(data);
    for (uint i = 0; i < as_component_box_len(box); ++i) {
        auto component = as_component_box_index(box,i);
        auto bundle = as_component_get_bundle(component,AS_BUNDLE_KIND_FLATPAK);
        if (!bundle) continue;
        const auto full = QString::fromUtf8(as_bundle_get_id(bundle));
        int index = refs.value(full,-1);
        if (full.startsWith("runtime/") && as_component_get_kind(component) == AS_COMPONENT_KIND_ADDON) {
            const auto parents = strings(as_component_get_extends(component));
            const auto id = full.section('/',1,1);
            const auto arch = full.section('/',2,2);
            const auto branch = full.section('/',3);
            if (parents.isEmpty() || !validId(id) || !validId(arch) || !validId(branch)) continue;
            // Only explicitly declared extensions may be changed here. Never
            // offer a generic runtime, platform or SDK as an optional plug-in.
            bool related = false;
            for (auto parent : parents) {
                if (parent.endsWith(".desktop")) parent.chop(8);
                if (id.startsWith(parent + ".") && refs.contains("app/" + parent + "/" + arch + "/" + branch))
                    related = true;
            }
            if (!related || id.endsWith(".Debug") || id.endsWith(".Sources")) continue;
            if (index < 0) {
                App extra;
                extra.source = Source::Flatpak;
                extra.isRuntime = true;
                extra.id = id;
                extra.origin = origin;
                extra.scope = scope;
                extra.ref = full.mid(8);
                extra.arch = arch;
                index = catalog.apps.size();
                catalog.apps.append(extra);
                refs.insert(full,index);
            }
            auto &addon = catalog.apps[index];
            addon.protectedPackage = false;
            addon.extends = parents;
            addon.name = QString::fromUtf8(as_component_get_name(component));
            if (addon.name.isEmpty()) addon.name = id;
            addon.summary = QString::fromUtf8(as_component_get_summary(component));
        }
        if (index < 0) continue;
        auto &app = catalog.apps[index];
        if (!app.listing) app.listing = std::make_shared<Listing>();
        describe(*app.listing,component);
        if (!app.installed && !app.isRuntime) {
            const auto name = QString::fromUtf8(as_component_get_name(component));
            if (!name.isEmpty()) app.name = name;
            app.summary = QString::fromUtf8(as_component_get_summary(component));
            auto releases = as_component_get_releases_plain(component);
            for (uint i = 0; releases && i < as_release_list_len(releases); ++i) {
                auto release = as_release_list_index(releases,i);
                if (as_release_get_kind(release) == AS_RELEASE_KIND_DEVELOPMENT) continue;
                app.version = QString::fromUtf8(as_release_get_version(release));
                break;
            }
        }
    }
}

void addDebian(Catalog &catalog) {
    static const bool initialized = pkgInitConfig(*_config) && pkgInitSystem(*_config, _system);
    pkgCacheFile file;
    Index packages;
    if (initialized && file.BuildCaches(nullptr, false) && file.BuildPolicy()) {
        const auto cache = file.GetPkgCache();
        const auto policy = file.GetPolicy();
        using Description = std::pair<pkgCache::DescFileIterator,qsizetype>;
        std::vector<Description> descriptions;
        if (!catalog.monitorOnly) catalog.apps.reserve(catalog.apps.size() + cache->Head().PackageCount);
        for (auto pkg = cache->PkgBegin(); !pkg.end(); ++pkg) {
            auto current = pkg.CurrentVer();
            auto candidate = policy->GetCandidateVer(pkg);
            const bool installed = !current.end();
            if (catalog.monitorOnly && !installed) continue;
            if (!installed && (candidate.end() || qstrcmp(pkg.Arch(), cache->NativeArch()))) continue;
            const auto ver = installed ? current : candidate;
            App a;
            a.id = a.name = QString::fromUtf8(pkg.Name());
            a.arch = QString::fromUtf8(ver.Arch());
            a.installed = installed;
            a.version = QString::fromUtf8(ver.VerStr());
            const auto section = QString::fromUtf8(ver.Section()).section('/',-1);
            a.library = section == "libs" || section == "libdevel" || section == "oldlibs";
            if (installed && !candidate.end() && cache->VS->CmpVersion(candidate.VerStr(), current.VerStr()) > 0)
            {
                a.next = QString::fromUtf8(candidate.VerStr());
                for (auto f = candidate.FileList(); !f.end(); ++f) {
                    const auto file = f.File();
                    if (QString::fromUtf8(file.Origin()) == "Debian" &&
                        QString::fromUtf8(file.Label()) == "Debian-Security" &&
                        QString::fromUtf8(file.Archive()).endsWith("-security"))
                        a.securityArchive = true;
                }
                if (candidate->Size > 0) a.updateBytes = candidate->Size;
            }
            if (catalog.monitorOnly) {
                catalog.apps.append(std::move(a));
                continue;
            }
            a.protectedPackage = Policy::protectRemoval(a.id,
                pkg->Flags & (pkgCache::Flag::Essential | pkgCache::Flag::Important),
                ver->Priority == pkgCache::State::Required || ver->Priority == pkgCache::State::Important);
            for (auto dep = ver.DependsList(); !dep.end(); ++dep) {
                if (!dep.IsCritical() || dep.IsNegative()) continue;
                a.toolkit = std::min(a.toolkit, dependencyToolkit(QString::fromLatin1(dep.TargetPkg().Name())));
                if (a.toolkit == Toolkit::Qt6) break;
            }
            if (!packages.contains(a.id) || !qstrcmp(pkg.Arch(), cache->NativeArch()))
                packages[a.id] = catalog.apps.size();
            auto desc = ver.TranslatedDescriptionForLanguage("en");
            if (desc.end()) desc = ver.TranslatedDescriptionForLanguage("");
            if (!desc.end() && !desc.FileList().end())
                descriptions.emplace_back(desc.FileList(),catalog.apps.size());
            catalog.apps << a;
        }
        // Read compressed APT indexes in file order instead of seeking for each package.
        std::sort(descriptions.begin(),descriptions.end(),[](const Description &a,const Description &b) {
            return std::pair(a.first.File().Index(),a.first->Offset) < std::pair(b.first.File().Index(),b.first->Offset);
        });
        pkgRecords records(*cache);
        for (const auto &[location,index] : descriptions)
            catalog.apps[index].summary = QString::fromStdString(records.Lookup(location).ShortDesc("en"));
    } else {
        std::string message;
        _error->PopMessage(message);
        catalog.warnings << Koi::tr("APT catalog unavailable. %1").arg(QString::fromStdString(message));
    }
    file.Close();
    if (!catalog.monitorOnly) {
        Index launchers;
        metadata(catalog,packages,launchers);
        desktops(catalog,packages,launchers);
        Image::addInstalled(catalog);
    }
    // APT also counts virtual packages and foreign architectures in its reserve.
    catalog.apps.squeeze();
    // The APT policy pass always compares installed and candidate versions.
    if (catalog.warnings.isEmpty()) catalog.confirmedUpdates.insert(Source::Apt);
}

bool App::matchesArchive() const {
    if (source != Source::File || archiveDigest.isEmpty()) return false;
    const QFileInfo file(ref);
    QFile input(ref);
    QCryptographicHash sha(QCryptographicHash::Sha256);
    return file.isFile() && !file.isSymLink() && input.open(QIODevice::ReadOnly) &&
           sha.addData(&input) && sha.result().toHex() == archiveDigest.toLatin1();
}

Deb inspectDeb(const QString &path) {
    Deb deb;
    QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || info.suffix().compare("deb", Qt::CaseInsensitive)) {
        deb.error = Koi::tr("Choose a regular .deb file.");
        return deb;
    }
    deb.staging = std::make_shared<QTemporaryDir>();
    const auto staged = deb.staging->filePath("package.deb");
    if (!deb.staging->isValid() || !QFile::copy(path, staged)) {
        deb.error = Koi::tr("Could not make a private copy for review. Check permissions and free space.");
        return deb;
    }
    auto result = run("dpkg-deb", {"--field", staged, "Package", "Architecture", "Version", "Description",
                                   "Maintainer", "Homepage", "Installed-Size", "Section", "Depends", "Pre-Depends"});
    const auto fields = controlFields(result.text);
    if (!result.ok || !validId(fields["Package"]) || !validId(fields["Architecture"]) || fields["Version"].isEmpty()) {
        deb.error = result.ok ? Koi::tr("Missing or invalid Debian package metadata.") : result.text;
        return deb;
    }
    QFile input(staged);
    QCryptographicHash sha(QCryptographicHash::Sha256);
    if (!input.open(QIODevice::ReadOnly) || !sha.addData(&input)) {
        deb.error = Koi::tr("Could not read the selected package.");
        return deb;
    }
    deb.digest = sha.result().toHex();
    deb.app.source = Source::File;
    deb.app.archiveDigest = deb.digest;
    deb.app.id = deb.app.name = fields["Package"];
    deb.app.arch = fields["Architecture"];
    deb.app.version = fields["Version"];
    deb.preview = debianPreview(fields);
    deb.preview.downloadSize = QLocale(QLocale::English, QLocale::UnitedStates).formattedDataSize(
        input.size(), 1, QLocale::DataSizeSIFormat);
    deb.app.summary = deb.preview.summary;
    deb.app.ref = staged;
    return deb;
}
}
