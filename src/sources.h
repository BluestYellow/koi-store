#pragma once
#include "store.h"

namespace Store {
struct Remote {
    QString scope, name, url;
    bool disabled = false;
    QString channel() const { return scope + "/" + name; }
};
struct Sources {
    QList<Remote> remotes;
    QStringList apt, errors;
};
enum class RemoteAction { Add, Enable, Disable, Remove };
Sources sources();
QStringList sourceArgs(const Remote &remote, RemoteAction action, const QString &file = {});
Result editRemote(const Remote &remote,RemoteAction action, const QString &file = {});
QString appstreamId(const QString &uri);
QStringList aptSources(const QString &directory);
bool httpsSource(const QString &url);
}

namespace Store {
struct FlatpakFile {
    std::shared_ptr<QTemporaryDir> staging;
    QString path, kind, name, origin, runtimeRepo, ref, digest, error;
    Preview preview;
};
FlatpakFile inspectFlatpak(const QString &file);
QStringList flatpakFileArgs(const FlatpakFile &file,const QString &scope);
Result applyFlatpakFile(const FlatpakFile &file,const QString &scope);
}
