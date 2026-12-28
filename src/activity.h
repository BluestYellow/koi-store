#pragma once

#include "removal.h"
#include <QDateTime>
#include <QJsonArray>
#include <QUuid>

namespace Store {
bool setMonitorStartup(const QString &root,bool enable);
bool automaticCandidate(const App &app);
bool checkDue(QDateTime last,QDateTime now);
bool canCheckAlongsideDesktop(const QString &state);
void reviewFlatpakAccess(App &app);
void checkAutomaticAccess(Catalog &catalog);
struct Job {
    App app;
    Action action;
    Deb file{};
    std::optional<RemovalReview> cleanup{};
    Job(const App &item, Action operation, Deb local = {}, std::optional<RemovalReview> review = {})
        : app(item), action(operation), file(std::move(local)), cleanup(std::move(review)) {}
    QString operation;
    QString eventId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString verb() const;
    QString installedVersion(const QString &brew) const;
};

QString recoveryHint(const QJsonObject &record);
struct ActivityLog {
    QJsonArray records;
    void append(const Job &job, const Result &result);
    bool save(const QString &file) const;
    static ActivityLog load(const QString &file);
};
struct JobQueue {
    QList<Job> pending;
    std::optional<Job> current;
    bool contains(const App &app) const;
    bool enqueue(const Job &job);
    bool startNext();
    bool cancel(const QString &key);
};
}
