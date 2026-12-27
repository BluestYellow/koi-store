#include "activity.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace Store {
QString Job::verb() const {
    switch (action) {
    case Action::Install: return "Install";
    case Action::Update: return "Update";
    case Action::Remove: return "Remove";
    }
    return {};
}

bool JobQueue::contains(const App &app) const {
    auto matches = [&](const Job &job) { return job.app.updateId() == app.updateId(); };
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

void ActivityLog::append(const Job &job, const Result &result) {
    const auto &app = job.app;
    // No local file paths, remote URLs, permissions, or command output in the log.
    records.prepend(QJsonObject{{"time",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {"action",job.verb()},{"name",app.name.left(120)},{"id",app.id.left(256)},
        {"source",app.provider()},{"scope",app.scope},{"origin",app.origin.left(128)},
        {"branch",app.source == Source::Flatpak ? app.ref.section('/',2) : QString()},
        {"arch",app.arch.left(40)},{"version",app.version.left(80)},{"next",app.next.left(80)},
        {"success",result.ok},{"canceled",result.canceled},{"restart",result.restart}});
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
