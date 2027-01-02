#include "appimage.h"
#include "activity.h"
#include "i18n.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QRegularExpression>

namespace Store {
QString Job::verb() const {
    if (!operation.isEmpty()) return operation;
    switch (action) {
    case Action::Install: return QT_TRANSLATE_NOOP("Koi","Install");
    case Action::Update: return QT_TRANSLATE_NOOP("Koi","Update");
    case Action::Remove: return QT_TRANSLATE_NOOP("Koi","Remove");
    }
    return {};
}

QString Job::installedVersion(const QString &brew) const {
    if (action == Action::Remove || !validId(app.id)) return {};
    if (app.source == Source::AppImage) return Image::lookup(app.id).current.version;
    if (app.source == Source::Flatpak) {
        const auto result = run("flatpak",{"info","--"+app.scope,"--show-commit",app.flatpakRef()},3000);
        const auto commit = result.text.trimmed();
        if (result.ok && commit.size() == 64 && QByteArray::fromHex(commit.toLatin1()).toHex() == commit.toLatin1())
            return commit;
    } else if (app.source == Source::Brew) {
        const auto result = run(brew,{"list","--formula","--versions",app.id},5000);
        const auto value = result.text.trimmed();
        if (result.ok && !value.contains('\n') && value.startsWith(app.id+" ")) return value.section(' ',1).trimmed();
    } else if (app.source == Source::Apt || app.source == Source::File) {
        const auto id = app.arch.isEmpty() || app.arch == "all" ? app.id : app.id + ":" + app.arch;
        const auto result = run("dpkg-query",{"-W","-f=${db:Status-Status}\t${Version}",id},3000);
        if (result.ok && result.text.startsWith("installed\t")) return result.text.section('\t',1).trimmed();
    }
    return {};
}

bool JobQueue::contains(const App &app) const {
    auto debian = [](Source source) { return source == Source::File || source == Source::Apt; };
    auto matches = [&](const Job &job) {
        const auto &other = job.app;
        if (!debian(app.source) || !debian(other.source)) return other.updateId() == app.updateId();
        // Keep cancellation keys distinct, but serialize competing package targets.
        return app.id == other.id && (app.arch == other.arch || app.arch == "all" || other.arch == "all" ||
                                      app.arch.isEmpty() || other.arch.isEmpty());
    };
    return (current && matches(*current)) || std::any_of(pending.begin(),pending.end(),matches);
}

bool JobQueue::enqueue(const Job &job) {
    if (contains(job.app)) return false;
    pending.append(job);
    return true;
}

bool JobQueue::startNext() {
    if (current || pending.isEmpty()) return false;
    current = pending.takeFirst();
    return true;
}

bool JobQueue::cancel(const QString &key) {
    return pending.removeIf([&](const Job &job) { return job.app.updateId() == key; }) > 0;
}

// Persist a closed set of reasons. Diagnostics may contain local paths or tokens.
static QString diagnosticCode(const Result &result) {
    if (result.ok || result.canceled) return {};
    const auto text = result.text.toLower();
    if (result.timedOut || text.contains("timed out") || text.contains("timeout")) return "timeout";
    if (text.contains("changed") || text.contains("revision")) return "changed";
    if (text.contains("no space")) return "storage";
    if (text.contains("permission denied") || text.contains("authorized")) return "authorization";
    if (text.contains("network") || text.contains("resolve host") || text.contains("connection") ||
        text.contains("offline")) return "network";
    if (text.contains("dependenc")) return "dependencies";
    return "provider";
}

// Keep one diagnostic line, never a command transcript. Drop the rest
// of the line at the first path, URL, credential or markup boundary.
static QString updateError(const Job &job, const Result &result) {
    if (job.action != Action::Update || !job.operation.isEmpty() || result.ok || result.canceled) return {};
    static const QRegularExpression diagnostic(
        R"(\b(error|failed|failure|denied|invalid|cannot|can't|could not|unable|missing|no|not|unavailable|timed out|timeout|mismatch|aborted|refused|unsupported|changed|expired|corrupt|requires?)\b)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression sensitive(
        R"(\S*[/\\@?=<>]|[\p{Cc}\p{Cf}]|\b(token|password|passwd|secret|authorization|bearer|cookie|api[-_ ]?key|credentials?)\b|[a-z0-9_-]{32,})",
        QRegularExpression::CaseInsensitiveOption);
    for (auto line : result.text.left(4096).split('\n')) {
        const auto boundary = line.indexOf(sensitive);
        if (boundary >= 0) line.truncate(boundary);
        line = line.simplified().left(320);
        if (diagnostic.match(line).hasMatch()) return line;
    }
    return {};
}

QString recoveryHint(const QJsonObject &record) {
    const auto code = record["diagnostic"].toString();
    if (code.isEmpty()) return record["reason"].toString(); // Previously saved, sanitized messages.
    QString hint;
    if (code == "timeout") hint = Koi::tr("Timed out. Refresh before retrying.");
    else if (code == "changed") hint = Koi::tr("Package changed. Review the latest version.");
    else if (code == "storage") hint = Koi::tr("Insufficient disk space. Free space before retrying.");
    else if (code == "authorization") hint = Koi::tr("Access denied. Check account permissions.");
    else if (code == "network") hint = Koi::tr("Connection failed. Check your network and software sources.");
    else if (code == "dependencies") hint = Koi::tr("Dependency problem. Review the package plan.");
    else hint = Koi::tr("Provider failed. Refresh the source and review the package.");
    const int exitCode = record["exitCode"].toInt(-1);
    if (exitCode >= 0) hint = Koi::tr("%1 (exit code %2)").arg(hint).arg(exitCode);
    const auto detail = record["updateError"].toString();
    return detail.isEmpty() ? hint : detail + "\n" + hint;
}

void ActivityLog::append(const Job &job, const Result &result) {
    const auto &app = job.app;
    // Keep the full provider response in memory only.
    QJsonObject record{{"time",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {"event",job.eventId},{"auxiliary",!job.operation.isEmpty()},{"action",job.verb()},{"name",app.name.left(120)},{"id",app.id.left(256)},
        {"source",app.provider()},{"scope",app.scope},{"origin",app.origin.left(128)},
        {"branch",app.source == Source::Flatpak ? app.ref.section('/',2) : QString()},
        {"arch",app.arch.left(40)},{"version",app.version.left(80)},{"next",app.next.left(80)},
        {"installedVersion",result.observedVersion.left(100)},
        {"cleanup",result.cleanup == Cleanup::Skipped ? "skipped" : result.cleanup == Cleanup::Trashed ? "trashed" : ""},
        {"diagnostic",diagnosticCode(result)},{"exitCode",result.exitCode},
        {"success",result.ok},{"canceled",result.canceled},{"restart",result.restart}};
    const auto detail = updateError(job,result);
    if (!detail.isEmpty()) record.insert("updateError",detail);
    records.prepend(record);
    while (records.size() > 100) records.removeLast();
}

bool ActivityLog::save(const QString &path) const {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QSaveFile file(path);
    const auto data = QJsonDocument(records).toJson(QJsonDocument::Compact);
    return file.open(QIODevice::WriteOnly) && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
        && file.write(data) == data.size() && file.commit();
}

ActivityLog ActivityLog::load(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024*1024) return {};
    auto data = QJsonDocument::fromJson(file.readAll()).array();
    return data.size() > 100 ? ActivityLog{} : ActivityLog{data};
}
}
