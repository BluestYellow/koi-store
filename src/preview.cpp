#include "store.h"
#include "appimage.h"
#include "i18n.h"
#include "brewsetup.h"
#include "ratings.h"
#include <QDateTime>
#include <QDir>
#include <QSysInfo>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>
#include <appstream.h>
#include <limits>
#include <atomic>

namespace Store {
QString runtimeName(const QString &id, const QString &branch) {
    return (id == "org.kde.Platform" ? "KDE Platform" :
                       id == "org.gnome.Platform" ? "GNOME Platform" :
                       id == "org.freedesktop.Platform" ? "Freedesktop Platform" : id) + " " + branch;
}

namespace {
const QLocale english(QLocale::English, QLocale::UnitedStates);

QString dataSize(const QString &number, int unit = 1) {
    bool ok;
    const auto bytes = number.toLongLong(&ok);
    if (!ok || bytes < 0 || bytes > std::numeric_limits<qint64>::max() / unit) return {};
    return english.formattedDataSize(bytes * unit, 1, QLocale::DataSizeSIFormat);
}

QString plain(const char *markup) {
    if (!markup || !*markup) return {};
    g_autofree char *text = as_markup_convert(markup, AS_MARKUP_KIND_TEXT, nullptr);
    QStringList lines;
    for (auto line : QString::fromUtf8(text).split('\n', Qt::SkipEmptyParts))
        if (!line.trimmed().isEmpty()) lines << line.simplified();
    return lines.join("\n").left(24000);
}

QUrl website(const QString &value) {
    const QUrl url(value.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() ||
        (url.scheme() != "https" && url.scheme() != "http")) return {};
    return url;
}

bool mediaUrl(const QUrl &url) {
    return url.scheme() == "https" && url.userInfo().isEmpty() && url.port() == -1 &&
           (url.host() == "dl.flathub.org" || url.host() == "appstream.debian.org") &&
           url.path().startsWith("/media/");
}

struct ImageChoice {
    QUrl url;
    int score = std::numeric_limits<int>::max();
    void consider(const QUrl &candidate, int width) {
        if (!mediaUrl(candidate)) return;
        int distance = qAbs(qBound(0, width, 10000) - 900);
        if (distance < score) { score = distance; url = candidate; }
    }
};

// Read rich AppStream data only when a matching graphical package is opened.
void projectDetails(Preview &p, const App &app) {
    if (!app.listing || app.listing->component.isEmpty()) return;
    g_autoptr(AsPool) pool = as_pool_new();
    as_pool_set_locale(pool, "en_US");
    if (!as_pool_load(pool, nullptr, nullptr)) return;
    g_autoptr(AsComponentBox) box = as_pool_get_components_by_id(pool, app.listing->component.toUtf8());
    for (uint i = 0; i < as_component_box_len(box); ++i) {
        auto component = as_component_box_index(box, i);
        if (app.id != QString::fromUtf8(as_component_get_pkgname(component))) continue;
        if (auto dev = as_component_get_developer(component))
            p.developer = QString::fromUtf8(as_developer_get_name(dev));
        p.license = QString::fromUtf8(as_component_get_project_license(component));
        auto rating = as_component_get_content_rating(component,"oars-1.1");
        if (!rating) rating = as_component_get_content_rating(component,"oars-1.0");
        if (rating) {
            const auto age = as_content_rating_get_minimum_age(rating);
            if (age < 100) p.age = QString::number(age) + "+ (OARS)";
        }
        auto releases = as_component_get_releases_plain(component);
        if (releases && as_release_list_len(releases)) {
            auto release = as_release_list_index(releases,0);
            p.release = QString::fromUtf8(as_release_get_version(release));
            p.notes = plain(as_release_get_description(release));
            const auto timestamp = as_release_get_timestamp(release);
            if (timestamp) p.date = english.toString(QDateTime::fromSecsSinceEpoch(timestamp).date(),"MMM d, yyyy");
        }
        if (p.homepage.isEmpty()) p.homepage = website(QString::fromUtf8(as_component_get_url(component, AS_URL_KIND_HOMEPAGE)));
        if (p.about.isEmpty()) p.about = plain(as_component_get_description(component));
        auto shots = as_component_get_screenshots_all(component);
        for (uint j = 0; j < shots->len && p.images.size() < 6; ++j) {
            auto images = as_screenshot_get_images(AS_SCREENSHOT(g_ptr_array_index(shots, j)));
            ImageChoice choice;
            for (uint k = 0; k < images->len; ++k) {
                auto image = AS_IMAGE(g_ptr_array_index(images, k));
                choice.consider(QUrl(QString::fromUtf8(as_image_get_url(image))), as_image_get_width(image));
            }
            if (!choice.url.isEmpty()) p.images << choice.url;
        }
        break;
    }
}

// Flatpak's CLI returns rounded SI sizes in the C locale, not byte counts.
// Only combine recognized values. An unknown download is never zero.
std::optional<qint64> flatpakBytes(const QString &size) {
    static const QRegularExpression pattern(R"(\A([0-9]+(?:\.[0-9]+)?) (bytes?|[kKMGT]?B)\z)");
    auto match = pattern.match(size.simplified());
    if (!match.hasMatch()) return {};
    bool ok = false;
    double bytes = match.captured(1).toDouble(&ok);
    if (!ok) return {};
    const auto unit = match.captured(2).toUpper();
    if (unit.size() == 2)
        for (int i = QStringLiteral("KMGT").indexOf(unit.front()); i >= 0; --i) bytes *= 1000;
    if (bytes >= double(std::numeric_limits<qint64>::max()) / 2) return {};
    return qRound64(bytes);
}

RuntimeInfo runtimeInfo(const App &app) {
    if (app.runtime.count('/') != 2) return {};
    const auto flag = "--" + app.scope;
    const auto id = app.runtime.section('/',0,0);
    const auto name = runtimeName(id,app.runtime.section('/',2));
    RuntimeInfo runtime{name,{},{}};
    auto installed = run("flatpak", {"list",flag,"--runtime","--columns=ref"}, 2000);
    if (!installed.ok) return runtime;
    for (const auto &line : installed.text.split('\n'))
        if (line == app.runtime || line == "runtime/" + app.runtime)
            return {name,{},{},true};
    auto available = run("flatpak", {"remote-ls",flag,"--runtime","--cached",
                                    "--columns=ref,download-size,installed-size",app.origin}, 3000);
    if (!available.ok) return runtime;
    for (const auto &line : available.text.split('\n')) {
        const auto parts = line.split('\t');
        if (parts.size() != 3 || (parts[0] != "runtime/" + app.runtime && parts[0] != app.runtime)) continue;
        runtime.downloadSize = parts[1].simplified();
        runtime.installedSize = parts[2].simplified();
        break;
    }
    return runtime;
}

}

qint64 downloadBytes(const QString &size) { return flatpakBytes(size).value_or(-1); }

QString Preview::estimatedDownload() const {
    if (runtime.name.isEmpty() || runtime.installed) return downloadSize;
    const auto appBytes = flatpakBytes(downloadSize);
    const auto extraBytes = flatpakBytes(runtime.downloadSize);
    if (!appBytes || !extraBytes) return {};
    return english.formattedDataSize(*appBytes + *extraBytes, 1, QLocale::DataSizeSIFormat);
}

static std::atomic_bool extras{true};
bool onlineExtras() { return extras.load(); }
void setOnlineExtras(bool enabled) { extras.store(enabled); }

// Use a worker thread with a total time limit, no redirects and a bounded body.
static QByteArray requestData(const QUrl &url, const QByteArray &post = {}) {
    if (!onlineExtras() && url != brewInstallerUrl) return {};
    const bool api = url.host() == "flathub.org" && url.scheme() == "https" && url.port() == -1 &&
        url.userInfo().isEmpty() && url.path().startsWith("/api/v2/appstream/");
    if (!post.isEmpty()) {
        if (url != QUrl("https://odrs.gnome.org/1.0/reviews/api/fetch")) return {};
    } else if (!api && !mediaUrl(url) && url != QUrl(ratingsUrl) && url != brewInstallerUrl) return {};
    const int limit = url == brewInstallerUrl ? 128 * 1024 : api ? 1024 * 1024 : 4 * 1024 * 1024;
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    if (!post.isEmpty()) request.setHeader(QNetworkRequest::ContentTypeHeader,"application/json");
    auto reply = post.isEmpty() ? manager.get(request) : manager.post(request,post);
    reply->setReadBufferSize(limit + 1);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply, limit] {
        if (reply->bytesAvailable() > limit) reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(url == brewInstallerUrl ? 30000 : 5000, &loop, &QEventLoop::quit);
    if (!reply->isFinished()) loop.exec();
    if (!reply->isFinished() || reply->error() != QNetworkReply::NoError || reply->bytesAvailable() > limit ||
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) return {};
    return reply->readAll();
}

QByteArray fetchCatalogData(const QUrl &url) { return requestData(url); }

QString reviewText(const QByteArray &response,const QString &id) {
    const auto doc = QJsonDocument::fromJson(response);
    if (!doc.isArray()) return Koi::tr("Reviews are unavailable. Try again later.");
    QStringList comments;
    for (const auto value : doc.array()) {
        const auto item = value.toObject();
        const auto target = item["app_id"].toString();
        if (!target.isEmpty() && target != id && target != id + ".desktop") continue;
        const int rating = item["rating"].toInt();
        const auto text = item["description"].toString().trimmed().left(3000);
        if (text.isEmpty() || rating <= 0 || rating > 100) continue;
        auto header = QString("★ %1").arg(rating / 20.0,0,'f',1);
        auto version = item["version"].toString().simplified();
        if (!version.isEmpty()) header += "  ·  Version " + version.left(80);
        const auto date = item["date_created"].toVariant().toLongLong();
        if (date > 0) header += "  ·  " + QDateTime::fromSecsSinceEpoch(date).date().toString(Qt::ISODate);
        comments << header + "\n" + item["summary"].toString().simplified().left(240) + "\n" + text;
        if (comments.size() == 20) break;
    }
    return comments.isEmpty() ? Koi::tr("No written reviews are available.") : comments.join("\n\n");
}

QString fetchReviews(const QString &id) {
    if (!validId(id)) return Koi::tr("This application has no review identifier.");
    // A new random request identifier avoids sending a stable device ID.
    auto nonce = QUuid::createUuid().toString(QUuid::Id128) + QUuid::createUuid().toString(QUuid::Id128).left(8);
    const QJsonObject body{{"app_id",id},{"locale","en_US.UTF-8"},{"distro","Linux"},
                            {"user_hash",nonce},{"version","unknown"},{"limit",20}};
    return reviewText(requestData(QUrl("https://odrs.gnome.org/1.0/reviews/api/fetch"),
                                  QJsonDocument(body).toJson(QJsonDocument::Compact)),id);
}

Fields controlFields(const QString &control) {
    Fields fields;
    QString key;
    for (const auto &line : control.split('\n')) {
        if (line.isEmpty()) break;
        if (line.startsWith(' ') || line.startsWith('\t')) {
            if (!key.isEmpty()) fields[key] += "\n" + line.mid(1);
        } else {
            key = line.section(':',0,0);
            fields[key] = line.section(':',1).trimmed();
        }
    }
    return fields;
}

Preview debianPreview(const Fields &fields) {
    Preview p;
    p.version = fields.value("Version");
    p.maintainer = fields.value("Maintainer");
    p.homepage = website(fields.value("Homepage"));
    p.section = fields.value("Section");
    p.downloadSize = dataSize(fields.value("Size"));
    p.installedSize = dataSize(fields.value("Installed-Size"), 1024);
    QStringList deps;
    for (const auto &name : {"Pre-Depends","Depends"})
        if (fields.contains(name)) deps << fields.value(name).simplified();
    p.dependencies = deps.join(", ");
    const auto text = fields.value("Description-en", fields.value("Description"));
    p.summary = text.section('\n',0,0);
    QStringList paragraphs;
    for (const auto &line : text.section('\n',1).split('\n', Qt::SkipEmptyParts)) {
        if (line == ".") { paragraphs << ""; continue; }
        const auto content = line.simplified();
        if (paragraphs.isEmpty() || line.startsWith(' ')) paragraphs << content;
        else if (paragraphs.last().isEmpty()) paragraphs.last() = content;
        else paragraphs.last() += " " + content;
    }
    p.about = paragraphs.join("\n");
    return p;
}

bool applyFlathub(Preview &p, const QString &id, const QByteArray &json) {
    const auto data = QJsonDocument::fromJson(json).object();
    const auto remoteId = data["id"].toString();
    if (remoteId != id && remoteId != id + ".desktop") return false;
    p.summary = data["summary"].toString();
    p.about = plain(data["description"].toString().toUtf8());
    p.developer = data["developer_name"].toString();
    p.license = data["project_license"].toString();
    p.verified = data["metadata"].toObject()["flathub::verification::verified"].toBool();
    p.homepage = website(data["urls"].toObject()["homepage"].toString());
    const auto age = data["content_rating_details"].toObject()["en_US"].toObject();
    const auto minimum = age["minimumAge"].toInt(-1);
    if (minimum >= 0 && minimum < 100) {
        p.age = QString::number(minimum) + "+";
        const auto system = age["contentRatingSystem"].toString();
        if (!system.isEmpty()) p.age += " (" + system + ")";
    }
    p.section = data["categories"].toArray().at(0).toString();
    if (data["is_eol"].toBool()) p.warning = Koi::tr("Flathub marks this app as end of life. It may no longer receive updates.");
    for (auto entry : data["releases"].toArray()) {
        const auto release = entry.toObject();
        if (release["type"].toString("stable") != "stable" || release["version"].toString().isEmpty()) continue;
        p.release = release["version"].toString();
        const auto timestamp = release["timestamp"].toVariant().toLongLong();
        if (timestamp > 0) p.date = english.toString(QDateTime::fromSecsSinceEpoch(timestamp).toUTC().date(), "MMM d, yyyy");
        p.notes = plain(release["description"].toString().toUtf8());
        break;
    }
    for (auto shot : data["screenshots"].toArray()) {
        ImageChoice choice;
        for (auto item : shot.toObject()["sizes"].toArray()) {
            const auto size = item.toObject();
            choice.consider(QUrl(size["src"].toString()), size["width"].toVariant().toInt());
        }
        if (!choice.url.isEmpty()) p.images << choice.url;
        if (p.images.size() == 6) break;
    }
    return true;
}

namespace {
using AccessFields = QMap<QString,QMap<QString,QStringList>>;

bool normalizeContext(const QString &key, QStringList &values) {
    static const QHash<QString,QSet<QString>> known{
        {"shared",{"network","ipc"}},
        {"sockets",{"x11","wayland","fallback-x11","pulseaudio","session-bus","system-bus",
                    "ssh-auth","pcsc","cups","gpg-agent","inherit-wayland-socket"}},
        {"devices",{"dri","input","usb","kvm","all","shm"}},
        {"features",{"devel","multiarch","bluetooth","canbus","per-app-dev-shm"}}
    };
    if (key == "persistent") return true;
    if (key == "unset-environment")
        return std::none_of(values.cbegin(),values.cend(),[](const QString &value) {
            return value.contains('=');
        });
    static const QRegularExpression path(
        R"(\A(?:host(?:-os|-etc)?|(?:home|~|xdg-(?:desktop|documents|download|music|pictures|public-share|videos|templates|cache|config|data))(?:/[^:]*)?|(?:xdg-run)?/[^:]+)(?::(?:ro|rw|create))?\z)");
    const auto allowed = known.constFind(key);
    if (key != "filesystems" && allowed == known.cend()) return false;
    QSet<QString> seen;
    for (auto &value : values) {
        const bool denied = value.startsWith('!');
        auto target = denied ? value.mid(1) : value;
        if (key == "filesystems") {
            if (value == "!host:reset") continue;
            if (!path.match(target).hasMatch()) return false;
            const auto location = target.section(':',0,0);
            const auto mode = target.mid(location.size());
            if (location.split('/').contains("..")) return false;
            target = QDir::cleanPath(location);
            if (target == "/" || target == "xdg-run") return false;
            // Flatpak applies the last rule for the same location, including aliases.
            if (target == "~") target = "home";
            if (target.startsWith("home/")) target.replace(0,4,"~");
            value = (denied ? "!" + target : target) + mode;
        } else if (!allowed->contains(target)) return false;
        if (seen.contains(target)) return false;
        seen.insert(target);
    }
    return true;
}

bool supportedUsbQuery(const QString &query) {
    if (query == "all") return true;
    static const QRegularExpression component(
        R"(\A(?:(?:vnd|dev):[0-9A-Fa-f]{4}|cls:[0-9A-Fa-f]{2}:(?:[0-9A-Fa-f]{2}|\*))\z)");
    QSet<QString> kinds;
    for (const auto &part : query.split('+')) {
        const auto kind = part.left(3);
        if (!component.match(part).hasMatch() || part == "vnd:0000" || kinds.contains(kind)) return false;
        kinds.insert(kind);
    }
    return !kinds.contains("dev") || kinds.contains("vnd");
}

// Decode each field with its actual key-file type. A syntactically valid
// header alone says nothing about escapes or duplicate permission keys.
std::optional<AccessFields> parseAccess(const QString &id, const QString &text) {
    if (id.isEmpty() || text.contains(QChar::Null) || text.contains(QChar::ReplacementCharacter)) return {};
    g_autoptr(GKeyFile) file = g_key_file_new();
    if (!g_key_file_load_from_data(file,text.toUtf8(),-1,G_KEY_FILE_NONE,nullptr)) return {};
    g_autoptr(GError) error = nullptr;
    g_autofree auto name = g_key_file_get_string(file,"Application","name",&error);
    if (error || QString::fromUtf8(name) != id) return {};
    AccessFields fields;
    g_auto(GStrv) groups = g_key_file_get_groups(file,nullptr);
    for (int g = 0; groups[g]; ++g) {
        const auto group = groups[g];
        const auto section = QString::fromUtf8(group);
        if (section == "Build" || section == "Instance" || section == "Extra Data" ||
            section == "ExtensionOf" || section.startsWith("Extension ")) continue;
        g_auto(GStrv) keys = g_key_file_get_keys(file,group,nullptr,nullptr);
        if (section == "Application") {
            int names = 0;
            for (int k = 0; keys && keys[k]; ++k) names += !qstrcmp(keys[k],"name");
            if (names != 1) return {};
            continue;
        }
        // A new permission section must never silently compare as an empty set.
        if (section != "Context" && section != "Session Bus Policy" && section != "System Bus Policy" &&
            section != "USB Devices" && section != "Environment") return {};
        auto &entries = fields[section];
        for (int i = 0; keys && keys[i]; ++i) {
            const auto key = QString::fromUtf8(keys[i]);
            if (entries.contains(key)) return {};
            auto &values = entries[key];
            if (!qstrcmp(group,"Context") || !qstrcmp(group,"USB Devices")) {
                g_auto(GStrv) list = g_key_file_get_string_list(file,group,keys[i],nullptr,&error);
                if (error || !list) return {};
                for (int j = 0; list[j]; ++j) {
                    const auto item = QString::fromUtf8(list[j]);
                    if (item.trimmed().isEmpty() || item.contains('\n') || item.contains('\r')) return {};
                    values << item;
                }
                if (section == "Context" && !normalizeContext(key,values)) return {};
                if (section == "USB Devices") {
                    if (key != "enumerable-devices" && key != "hidden-devices") return {};
                    if (!std::all_of(values.cbegin(),values.cend(),supportedUsbQuery)) return {};
                }
            } else {
                g_autofree auto raw = g_key_file_get_string(file,group,keys[i],&error);
                if (error || !raw) return {};
                const auto value = QString::fromUtf8(raw);
                if (section != "Environment") {
                    const auto bus = key.endsWith(".*") ? key.chopped(2) : key;
                    if (!g_dbus_is_name(bus.toUtf8().constData()) || bus.startsWith(':')) return {};
                    if (value != "none" && value != "see" && value != "talk" && value != "own") return {};
                }
                values << value;
            }
        }
    }
    return fields;
}
}

void readPermissions(Preview &p, const QString &id, const QString &metadata) {
    // Never retain a previous summary or mark partial metadata as reviewed.
    p.permissions.clear();
    p.files.clear();
    p.access.clear();
    p.systemAccess.clear();
    p.broadAccess = false;
    const auto fields = parseAccess(id,metadata);
    if (!fields) return;
    const auto context = fields->value("Context");
    for (const auto &entry : context.value("filesystems")) {
        if (entry.startsWith('!')) continue;
        const auto path = entry.section(':',0,0);
        if (path == "host" || path == "home" || path == "~") {
            p.broadAccess = true;
            const bool readOnly = entry.endsWith(":ro");
            if (path == "host")
                p.files.prepend(readOnly ? Koi::tr("Read host files") : Koi::tr("Read and change host files"));
            else
                p.files.prepend(readOnly ? Koi::tr("Read your home folder") : Koi::tr("Read and change your home folder"));
        } else {
            static const QHash<QString,QString> folders{
                {"xdg-music",QT_TRANSLATE_NOOP("Koi","Music folder")}, {"xdg-videos",QT_TRANSLATE_NOOP("Koi","Videos folder")},
                {"xdg-pictures",QT_TRANSLATE_NOOP("Koi","Pictures folder")}, {"xdg-documents",QT_TRANSLATE_NOOP("Koi","Documents folder")},
                {"xdg-download",QT_TRANSLATE_NOOP("Koi","Downloads folder")}, {"xdg-desktop",QT_TRANSLATE_NOOP("Koi","Desktop folder")}
            };
            const auto title = folders.contains(path) ? Koi::tr(folders.value(path).toUtf8().constData()) : path;
            p.files << (entry.endsWith(":ro") ? Koi::tr("%1 (read only)") : Koi::tr("%1 (read and write)")).arg(title);
        }
    }
    if (context.value("shared").contains("network")) p.access << QT_TRANSLATE_NOOP("Koi","Network");
    const auto sockets = context.value("sockets");
    if (sockets.contains("pulseaudio")) p.access << QT_TRANSLATE_NOOP("Koi","Audio and microphone");
    if (sockets.contains("cups")) p.access << QT_TRANSLATE_NOOP("Koi","Printing");
    if (sockets.contains("x11")) p.access << QT_TRANSLATE_NOOP("Koi","X11 display");
    if (sockets.contains("system-bus")) p.systemAccess << QT_TRANSLATE_NOOP("Koi","System bus");
    if (sockets.contains("session-bus")) p.systemAccess << QT_TRANSLATE_NOOP("Koi","Session bus");
    const auto devices = context.value("devices");
    if (devices.contains("all")) p.access << QT_TRANSLATE_NOOP("Koi","All devices");
    else if (devices.contains("dri")) p.access << QT_TRANSLATE_NOOP("Koi","Graphics acceleration");
    if (fields->value("Session Bus Policy").value("org.freedesktop.Flatpak").contains("talk"))
        p.systemAccess << QT_TRANSLATE_NOOP("Koi","Run commands outside the sandbox");
    p.broadAccess |= !p.systemAccess.isEmpty() || devices.contains("all");
    p.permissions = metadata.trimmed();
}

QStringList Preview::accessSummary() const {
    return files.mid(0,2) + systemAccess + access;
}

namespace {
bool matchesBrewInstallation(const App &app, const QJsonObject &formula) {
    const auto installed = formula.value("installed");
    const auto pinned = formula.value("pinned");
    const auto outdated = formula.value("outdated");
    if (!installed.isArray() || !pinned.isBool() || pinned.toBool() ||
        !outdated.isBool() || outdated.toBool() != app.installed) return false;
    QStringList versions;
    for (const auto &keg : installed.toArray()) {
        const auto version = keg.toObject().value("version").toString();
        if (version.isEmpty() || versions.contains(version) || version == app.next) return false;
        versions << version;
    }
    if (!app.installed) return versions.isEmpty();
    auto expected = app.version.split(' ',Qt::SkipEmptyParts);
    versions.sort();
    expected.sort();
    return !versions.isEmpty() && versions == expected;
}

bool recordBrewPlan(Preview &p, const App &app, const QJsonObject &formula, const QString &missing) {
    static const QRegularExpression tap(R"(\A[A-Za-z0-9][\w.-]*/[A-Za-z0-9][\w.-]*\z)");
    static const QRegularExpression checksum(R"(\A[0-9a-f]{64}\z)");
    const auto recipe = formula.value("ruby_source_checksum").toObject().value("sha256").toString();
    if (!tap.match(p.section).hasMatch() || p.version.isEmpty() ||
        (app.installed && p.version != app.next) || !checksum.match(recipe).hasMatch() ||
        !matchesBrewInstallation(app,formula)) return false;
    const auto fullName = formula.value("full_name").toString();
    if (!fullName.isEmpty() && fullName != app.id && fullName != p.section + "/" + app.id) return false;
    auto &plan = p.plan;
    plan.additional = missing.trimmed().split('\n',Qt::SkipEmptyParts);
    plan.additional.removeDuplicates();
    auto validDependency = [](const QString &name) {
        const auto parts = name.split('/');
        return (parts.size() == 1 || parts.size() == 3) && std::all_of(parts.cbegin(),parts.cend(),validId);
    };
    for (const auto &name : std::as_const(plan.additional)) {
        if (!validDependency(name)) return false;
        plan.operations << "missing|" + name;
    }
    // Keep requirement classes distinct even when the same package appears
    // in multiple lists. A version alone cannot identify a formula across taps.
    plan.operations << "formula|" + p.section + "/" + app.id + "|" + p.version;
    // The formula script can change independently of its version and download.
    plan.operations << "recipe|" + recipe;
    for (const auto key : {"dependencies","recommended_dependencies","build_dependencies",
                           "optional_dependencies","uses_from_macos"}) {
        const auto list = formula.value(key);
        if (list.isUndefined()) continue;
        if (!list.isArray()) return false;
        for (const auto &dependency : list.toArray()) {
            if (dependency.isObject() && !qstrcmp(key,"uses_from_macos")) {
                plan.operations << QString::fromLatin1(key) + "|" +
                    QString::fromUtf8(QJsonDocument(dependency.toObject()).toJson(QJsonDocument::Compact));
                continue;
            }
            if (!validDependency(dependency.toString())) return false;
            plan.operations << QString::fromLatin1(key) + "|" + dependency.toString();
        }
    }
    QJsonObject requirements;
    for (const auto key : {"requirements","uses_from_macos_bounds","bottle","urls","keg_only","rebuild",
                           "installed","linked_keg","pinned","outdated"})
        if (formula.contains(key)) requirements.insert(key,formula.value(key));
    plan.operations << "requirements|" + QString::fromUtf8(QJsonDocument(requirements).toJson(QJsonDocument::Compact));
    plan.operations.sort();
    plan.formulaReview = Koi::tr("Homebrew tap · %1").arg(p.section);
    if (!p.brew.buildDependencies.isEmpty())
        plan.formulaReview += Koi::tr("\nBuild dependencies · %1").arg(p.brew.buildDependencies);
    return true;
}

Preview brewPreview(const App &app, const QString &brew) {
    Preview p;
    if (app.summary != "Linux formula") p.summary = app.summary;
    const auto info = run(brew,{"info","--json=v2","--formula",app.id},8000);
    const auto items = QJsonDocument::fromJson(info.text.toUtf8()).object()["formulae"].toArray();
    if (!info.ok || items.size() != 1 || items.first().toObject()["name"].toString() != app.id) {
        p.warning = Koi::tr("Homebrew could not verify the formula details. Installation requirements are unknown.");
        return p;
    }
    const auto formula = items.first().toObject();
    auto &data = p.brew;
    p.version = formula["versions"].toObject()["stable"].toString();
    const int revision = formula["revision"].toInt();
    if (!p.version.isEmpty() && revision > 0) p.version += "_" + QString::number(revision);
    p.summary = formula["desc"].toString(p.summary);
    p.about = formula["caveats"].toString().trimmed();
    p.homepage = website(formula["homepage"].toString());
    p.license = formula["license"].toString();
    p.section = formula["tap"].toString();
    auto dependencies = formula["dependencies"].toVariant().toStringList();
    dependencies.append(formula["recommended_dependencies"].toVariant().toStringList());
    dependencies.removeDuplicates();
    p.dependencies = dependencies.join(", ");
    data.buildDependencies = formula["build_dependencies"].toVariant().toStringList().join(", ");
    data.kegOnly = formula["keg_only"].toBool();
    data.disabled = formula["disabled"].toBool();
    if (data.disabled || formula["deprecated"].toBool()) {
        p.warning = data.disabled ? Koi::tr("Homebrew has disabled this formula.") : Koi::tr("Homebrew has deprecated this formula.");
        const auto reason = formula[data.disabled ? "disable_reason" : "deprecation_reason"].toString();
        const auto replacement = formula[data.disabled ? "disable_replacement_formula" : "deprecation_replacement_formula"].toString();
        if (!reason.isEmpty()) p.warning += Koi::tr(" Reason: %1").arg(reason);
        if (!replacement.isEmpty()) p.warning += Koi::tr("\nSuggested alternative: %1").arg(replacement);
    }
    const auto cellar = run(brew,{"--cellar",app.id},3000);
    const auto path = cellar.text.trimmed();
    if (cellar.ok && QDir::isAbsolutePath(path) && !path.contains('\n') && path.endsWith("/"+app.id))
        data.cellar = path;
    if (p.about.contains("$HOMEBREW_PREFIX")) {
        const auto prefix = run(brew,{"--prefix"},3000);
        if (prefix.ok && QDir::isAbsolutePath(prefix.text.trimmed()))
            p.about.replace("$HOMEBREW_PREFIX",prefix.text.trimmed());
    }
    data.architecture = QSysInfo::currentCpuArchitecture();
    const auto files = formula["bottle"].toObject()["stable"].toObject()["files"].toObject();
    const auto file = files[data.architecture + "_linux"].toObject();
    const auto required = file["cellar"].toString();
    if (!file.isEmpty()) {
        const bool portable = required == ":any" || required == ":any_skip_relocation";
        if (portable || (!required.isEmpty() && data.cellar == required + "/" + app.id))
            data.bottle = Koi::tr("Prebuilt package available");
        else data.bottle = Koi::tr("May need a source build at this location");
    } else if (!files.isEmpty() || formula["versions"].toObject()["bottle"].isBool()) {
        data.bottle = Koi::tr("No prebuilt package listed for this system");
    }
    if ((!app.installed || !app.next.isEmpty()) && !data.disabled) {
        const auto missing = run(brew,{"deps","--formula","--missing",app.id},8000);
        p.plan.checked = missing.ok && recordBrewPlan(p,app,formula,missing.text);
    }
    return p;
}
}

// Share reviewed package facts between the product page and confirmation.
InstallImpact Preview::installation(const App &app) const {
    InstallImpact impact;
    const bool local = app.source == Source::File;
    const auto selectedVersion = version.isEmpty() ? app.version : version;
    if (!plan.currentVersion.isEmpty() && !selectedVersion.isEmpty())
        impact.replacement = plan.currentVersion + " → " + selectedVersion;
    if (app.source == Source::Flatpak) {
        const auto remote = app.flathub && app.origin == "flathub" ? "Flathub" : app.origin;
        impact.scope = (app.scope == "system" ? Koi::tr("From %1 for all users") : Koi::tr("From %1 for your account")).arg(remote);
        impact.download = estimatedDownload();
        if (!runtime.name.isEmpty() && !runtime.installed) {
            impact.note = (impact.download.isEmpty() ? Koi::tr("Also installs %1") : Koi::tr("Includes %1")).arg(runtime.name);
            if (!runtime.downloadSize.isEmpty()) impact.note += " (" + runtime.downloadSize + ")";
        }
        if (app.isRuntime) impact.caution = Koi::tr("An add-on runs with its host app’s access. Only install add-ons you trust.");
        else if (permissions.isEmpty()) impact.caution = Koi::tr("The app’s permissions could not be verified.");
        else if (broadAccess) impact.caution = Koi::tr("This app requests broad access. Review its permissions before installing.");
    } else if (app.source == Source::Brew) {
        impact.scope = Koi::tr("With Homebrew");
    } else {
        impact.scope = local ? Koi::tr("From a local file for all users") : Koi::tr("From APT for all users");
        if (local) impact.caution = Koi::tr("This file can run scripts as administrator. Install it only if you trust the publisher.");
        impact.download = plan.downloadTotal;
        if (impact.download.isEmpty() && !local && plan.checked && plan.additional.isEmpty() && plan.upgrades.isEmpty())
            impact.download = downloadSize;
    }
    return impact;
}

PackageReview Preview::review(const App &app, const QString &digest) const {
    PackageReview result;
    const bool local = app.source == Source::File;
    const bool formula = app.source == Source::Brew;
    const bool debian = local || app.source == Source::Apt;
    const bool flatpak = app.source == Source::Flatpak;
    result.summary = summary.isEmpty() || (app.graphical && !app.summary.isEmpty()) ? app.summary : summary;
    result.source = app.provider();
    if (app.source == Source::AppImage && app.image) {
        const auto &image = app.image->current;
        const auto path = app.image->path();
        auto location = path;
        if (location.startsWith(QDir::homePath()+"/")) location.replace(0,QDir::homePath().size(),"~");
        result.source += Koi::tr(" · Current user");
        result.facts = {
            {Koi::tr("Installed"),image.version.isEmpty() ? Koi::tr("Unknown version") : image.version},
            {Koi::tr("On disk"),QLocale().formattedDataSize(image.bytes)},
            {Koi::tr("Architecture"),"x86-64"},
            {Koi::tr("Location"),location,app.installed ? path : QString()}
        };
        return result;
    }
    if (flatpak) {
        result.source += " · " + (app.flathub && app.origin == "flathub" ? "Flathub" : app.origin);
        if (app.installed) result.source += app.scope == "system" ? Koi::tr(" · All users") : Koi::tr(" · Current user");
    } else if (formula && !section.isEmpty()) result.source += " · " + section;
    else if (debian && app.installed) result.source += Koi::tr(" · All users");
    else if (!debian && app.system) result.source += Koi::tr(" · System app");

    auto fact = [&](const QString &name,const QString &value) {
        if (!value.isEmpty()) result.facts.append({name,value});
    };
    auto detail = [&](const QString &name,const QString &value) {
        if (!value.isEmpty()) result.technical.append({name,value});
    };
    const auto selectedVersion = version.isEmpty() ? app.version : version;
    if (app.installed) {
        fact(Koi::tr("Installed"),app.version);
        fact(Koi::tr("Update"),app.next);
        if (formula && version != app.version) fact(Koi::tr("Latest stable"),version);
    } else {
        fact(Koi::tr("Installed"),plan.currentVersion);
        fact(Koi::tr("Version"),selectedVersion);
        if (selectedVersion.isEmpty()) fact(Koi::tr("Latest release"),release);
        if (local) fact(Koi::tr("File size"),downloadSize);
        else if (flatpak && !runtime.name.isEmpty() && !runtime.installed) fact(Koi::tr("App download"),downloadSize);
        else if (debian && (!plan.checked || !plan.additional.isEmpty() || !plan.upgrades.isEmpty()))
            fact(Koi::tr("Package size"),downloadSize);
    }
    fact(flatpak ? Koi::tr("App on disk") : Koi::tr("On disk"),installedSize);
    fact(Koi::tr("Architecture"),app.arch.isEmpty() ? brew.architecture : app.arch);
    fact(Koi::tr("License"),license);
    fact(Koi::tr("Age rating"),age);
    if (!app.installed) fact(Koi::tr("Linux binary"),brew.bottle);
    fact(Koi::tr("Location"),brew.cellar);
    if (formula) detail(Koi::tr("Build dependencies"),brew.buildDependencies);
    if (debian) fact(Koi::tr("Maintainer"),maintainer);
    fact(Koi::tr("Developer"),developer);
    if (verified) fact(Koi::tr("Verification"),Koi::tr("Verified on Flathub"));

    detail(formula ? Koi::tr("Formula") : Koi::tr("Package ID"),app.id);
    if (!formula) detail(Koi::tr("Category"),section);
    detail(Koi::tr("Homepage"),homepage.toDisplayString());
    if (!release.isEmpty() && !selectedVersion.isEmpty())
        detail(Koi::tr("Latest release"),release + (date.isEmpty() ? QString() : " · " + date));
    detail(Koi::tr("Likely toolkit"),app.technology());
    if (flatpak) {
        detail(Koi::tr("Remote"),app.origin);
        detail(Koi::tr("Reviewed commit"),revision);
        detail(Koi::tr("Branch"),app.ref.section('/',2));
        detail(Koi::tr("Runtime"),app.runtime);
        detail(Koi::tr("Runtime on disk"),runtime.installedSize);
    }
    detail(Koi::tr("SHA-256"),digest);
    return result;
}

QString Preview::accessLevel() const {
    if (permissions.isEmpty()) return Koi::tr("Access unknown");
    if (broadAccess) return Koi::tr("Broad access requested");
    if (!files.isEmpty() || access.contains("X11 display") || access.contains("Audio and microphone"))
        return Koi::tr("Review device or file access");
    return Koi::tr("Sandboxed application");
}

// Keep raw grants as comparison keys and translate only their presentation.
static QString grantLabel(const QString &grant) {
    static const QHash<QString,const char *> labels{
        {"Context · shared · network",QT_TRANSLATE_NOOP("Koi","Network")},
        {"Context · sockets · pulseaudio",QT_TRANSLATE_NOOP("Koi","Audio and microphone")},
        {"Context · sockets · cups",QT_TRANSLATE_NOOP("Koi","Printing")},
        {"Context · sockets · x11",QT_TRANSLATE_NOOP("Koi","X11 display")},
        {"Context · sockets · system-bus",QT_TRANSLATE_NOOP("Koi","System bus")},
        {"Context · sockets · session-bus",QT_TRANSLATE_NOOP("Koi","Session bus")},
        {"Context · devices · all",QT_TRANSLATE_NOOP("Koi","All devices")},
        {"Context · devices · dri",QT_TRANSLATE_NOOP("Koi","Graphics acceleration")},
        {"Context · filesystems · home",QT_TRANSLATE_NOOP("Koi","Read and change your home folder")},
        {"Context · filesystems · home:ro",QT_TRANSLATE_NOOP("Koi","Read your home folder")}
    };
    const auto label = labels.value(grant,nullptr);
    if (!label) return grant;
    return Koi::tr("%1 (%2)").arg(Koi::tr(label),grant.section(" · ",-1));
}

PermissionComparison comparePermissions(const QString &id, const QString &installed, const QString &candidate) {
    const auto installedFields = parseAccess(id,installed), candidateFields = parseAccess(id,candidate);
    if (!installedFields || !candidateFields) return {Koi::tr("Permission comparison unavailable.")};
    auto grants = [](const AccessFields &fields) {
        QMap<QString,QString> result;
        for (const auto &[group,entries] : fields.asKeyValueRange()) {
            for (const auto &[key,values] : entries.asKeyValueRange()) {
                if (group == "Environment") {
                    result.insert(Koi::tr("Environment variable · %1").arg(key),values.first());
                    continue;
                }
                for (const auto &value : values)
                    result.insert(group + " · " + key + " · " + value,{});
            }
        }
        return result;
    };
    const auto before = grants(*installedFields), after = grants(*candidateFields);
    QStringList changes;
    for (auto it = after.cbegin(); it != after.cend(); ++it) {
        if (!before.contains(it.key())) {
            changes << (it.key() == "Context · filesystems · home" ? Koi::tr("Added access to your home folder.")
                : Koi::tr("Added  ·  %1").arg(grantLabel(it.key())));
        } else if (before.value(it.key()) != it.value()) {
            changes << Koi::tr("Changed  ·  %1").arg(it.key());
        }
    }
    for (const auto &key : before.keys())
        if (!after.contains(key)) changes << Koi::tr("Removed  ·  %1").arg(grantLabel(key));
    // Flattening the lists for display loses ordering. Never infer unchanged access from that alone.
    if (changes.isEmpty() && *installedFields != *candidateFields)
        changes << Koi::tr("Permission rules changed. Review the new access individually.");
    changes.sort();
    return {changes.isEmpty() ? Koi::tr("No changes to the reviewed permissions.") : changes.join("\n"),
            true, !changes.isEmpty()};
}

Preview preview(const App &app, const QString &brew, bool offline) {
    Preview p;
    if (!validId(app.id)) return p;
    if (app.source == Source::Brew) {
        p = brewPreview(app,brew);
        if ((!app.installed || !app.next.isEmpty()) &&
            (p.version.isEmpty() || !p.plan.checked || (app.installed && p.version != app.next)))
            p.plan.blocked = Koi::tr("Homebrew could not confirm the formula or its installation state. Refresh and review it again.");
        return p;
    }
    if (app.source == Source::Flatpak && (!app.installed || !app.next.isEmpty())) {
        p.revision = app.reviewedCommit(offline);
        if (p.revision.isEmpty())
            p.plan.blocked = Koi::tr("The Flatpak revision could not be confirmed. Refresh this source before continuing.");
    }
    if (app.isRuntime || app.source == Source::Desktop) return p;
    p.version = app.version;
    if (app.source == Source::Apt) {
        const auto target = app.arch == "all" || app.arch.isEmpty() ? app.id : app.id + ":" + app.arch;
        const auto result = app.installed ? run("dpkg-query",{"-s",target},6000) :
            run("apt-cache", {"show", target + "=" + app.version}, 6000);
        const auto fields = controlFields(result.text);
        if (result.ok && fields.value("Package") == app.id && fields.value("Version") == app.version &&
            fields.value("Architecture") == app.arch) p = debianPreview(fields);
        else p.warning = Koi::tr("Package details are unavailable. Refresh the APT catalog and try again.");
        projectDetails(p,app);

    } else if (app.source == Source::Flatpak && !flatpakArgs(app,Action::Install).isEmpty()) {
        if (app.listing) {
            p.downloadSize = app.listing->downloadSize;
            p.installedSize = app.listing->installedSize;
        }
        p.runtime = runtimeInfo(app);
        if (!offline && onlineExtras() && app.flathub && !applyFlathub(p,app.id,fetchCatalogData(QUrl("https://flathub.org/api/v2/appstream/" + app.id))))
            p.warning = Koi::tr("Flathub details are unavailable. Showing the local listing.");
        const auto scope = "--" + app.scope;
        QStringList remote{"remote-info", scope, "--show-metadata", app.origin, app.flatpakRef()};
        if (!p.revision.isEmpty()) remote.insert(2,"--commit="+p.revision);
        if (offline) remote.insert(2,"--cached");
        if (app.installed) {
            auto local = run("flatpak",{"info",scope,"--show-metadata",app.flatpakRef()},6000);
            if (local.ok) readPermissions(p,app.id,local.text);
            auto access = run("flatpak",{"info",scope,"--show-permissions",app.flatpakRef()},6000);
            if (access.ok) p.effectiveAccess = access.text.trimmed();
            if (!app.next.isEmpty()) {
                auto candidate = run("flatpak",remote,6000);
                const auto changes = comparePermissions(app.id,p.permissions,candidate.ok ? candidate.text : QString());
                p.permissionChanges = changes.text;
                if (!changes.verified && p.plan.blocked.isEmpty()) p.plan.blocked = changes.text;
            }
        } else {
            auto result = run("flatpak",remote,6000);
            if (result.ok) readPermissions(p,app.id,result.text);
        }
    }
    return p;
}
}
