#include "i18n.h"
#include "sources.h"
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QFile>
#include <QFileInfo>
#include <flatpak.h>

namespace Store {
namespace {
QString checksum(const QString &path) {
    QFile input(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!input.open(QIODevice::ReadOnly) || !hash.addData(&input)) return {};
    return hash.result().toHex();
}
}

FlatpakFile inspectFlatpak(const QString &file) {
    FlatpakFile data;
    const QFileInfo info(file);
    data.kind = info.suffix().toLower();
    auto fail = [&](QString reason) {
        data.error = reason;
        return data;
    };
    if (!info.isFile() || info.isSymLink() || !QStringList{"flatpak","flatpakref","flatpakrepo"}.contains(data.kind))
        return fail(Koi::tr("Choose a regular Flatpak bundle, reference, or repository file."));
    if (data.kind != "flatpak" && info.size() > 1024*1024) return fail(Koi::tr("The source descriptor is too large."));
    data.staging = std::make_shared<QTemporaryDir>();
    data.path = data.staging->filePath("review." + data.kind);
    if (!data.staging->isValid() || !QFile::copy(file,data.path) || (data.digest = checksum(data.path)).isEmpty())
        return fail(Koi::tr("Could not make a private copy for review."));
    g_autoptr(GError) error = nullptr;
    if (data.kind == "flatpak") {
        g_autoptr(GFile) staged = g_file_new_for_path(QFile::encodeName(data.path));
        g_autoptr(FlatpakBundleRef) bundle = flatpak_bundle_ref_new(staged,&error);
        if (!bundle) return fail(QString::fromUtf8(error->message));
        data.name = QString::fromUtf8(flatpak_ref_get_name(FLATPAK_REF(bundle)));
        data.ref = QString::fromUtf8(flatpak_ref_format_ref_cached(FLATPAK_REF(bundle)));
        g_autofree auto url = flatpak_bundle_ref_get_origin(bundle);
        g_autofree auto runtime = flatpak_bundle_ref_get_runtime_repo_url(bundle);
        data.origin = QString::fromUtf8(url);
        data.runtimeRepo = QString::fromUtf8(runtime);
        g_autoptr(GBytes) metadata = flatpak_bundle_ref_get_metadata(bundle);
        if (metadata && g_bytes_get_size(metadata) <= 1024*1024) {
            auto bytes = static_cast<const char *>(g_bytes_get_data(metadata,nullptr));
            readPermissions(data.preview,data.name,QString::fromUtf8(bytes,g_bytes_get_size(metadata)));
        }
    } else {
        g_autoptr(GKeyFile) key = g_key_file_new();
        if (!g_key_file_load_from_file(key,QFile::encodeName(data.path),G_KEY_FILE_NONE,&error))
            return fail(QString::fromUtf8(error->message));
        const bool repo = data.kind == "flatpakrepo";
        const char *section = repo ? "Flatpak Repo" : "Flatpak Ref";
        auto field = [&](const char *name) {
            g_autofree auto value = g_key_file_get_string(key,section,name,nullptr);
            return QString::fromUtf8(value);
        };
        data.origin = field("Url");
        data.runtimeRepo = field("RuntimeRepo");
        if (!httpsSource(data.origin)) return fail(Koi::tr("A valid HTTPS repository is required."));
        if (repo) {
            data.name = info.completeBaseName();
            if (!validId(data.name)) data.name = "local-source";
            if (field("GPGKey").isEmpty()) return fail(Koi::tr("This repository file has no signing key."));
        } else {
            data.name = field("Name");
            const auto branch = field("Branch").isEmpty() ? QString("stable") : field("Branch");
            if (!validId(data.name) || !validId(branch)) return fail(Koi::tr("Invalid Flatpak name or branch."));
            const auto kind = g_key_file_get_boolean(key,section,"IsRuntime",nullptr) ? "runtime/" : "app/";
            data.ref = kind + data.name + "/" + QString::fromUtf8(flatpak_get_default_arch()) + "/" + branch;
            g_autoptr(FlatpakRef) ref = flatpak_ref_parse(data.ref.toUtf8(),&error);
            if (!ref) return fail(QString::fromUtf8(error->message));
        }
    }
    for (const auto &url : {data.origin,data.runtimeRepo})
        if (!url.isEmpty() && !httpsSource(url)) return fail(Koi::tr("Only HTTPS sources are supported."));
    return data;
}

QStringList flatpakFileArgs(const FlatpakFile &file,const QString &scope) {
    if (!file.error.isEmpty() || !file.staging || !validId(file.name) ||
        (scope != "user" && scope != "system") || file.path != file.staging->filePath("review." + file.kind)) return {};
    if (file.kind == "flatpakrepo")
        return sourceArgs({scope,file.name,file.origin},RemoteAction::Add,file.path);
    if (file.kind != "flatpakref" && file.kind != "flatpak") return {};
    return {"install","--" + scope,"--noninteractive","--assumeyes",
            file.kind == "flatpakref" ? "--from" : "--bundle",file.path};
}

Result applyFlatpakFile(const FlatpakFile &file,const QString &scope) {
    const auto args = flatpakFileArgs(file,scope);
    if (args.isEmpty() || file.digest.isEmpty() || checksum(file.path) != file.digest)
        return {false,Koi::tr("The reviewed file is no longer available or has changed.")};
    return run("flatpak",args,-1);
}
}
