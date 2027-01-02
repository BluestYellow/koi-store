#include "store.h"
#include "activity.h"
#include "removal.h"
#include "sources.h"
#include <unistd.h>
#include <sys/stat.h>
#include <QCoreApplication>
#include <QDir>
#include <QJsonObject>
#include <QFile>
#include <QTemporaryDir>
#include <stdexcept>

using namespace Store;
namespace {
void require(bool ok, const QString &reason) {
    if (!ok) throw std::runtime_error(reason.toStdString());
}
QString command(const QStringList &args) {
    const auto result = run("flatpak",args);
    require(result.ok,result.text);
    return result.text.trimmed();
}
void writeFile(const QString &path, const QString &data) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(data.toUtf8()) == data.toUtf8().size(),path);
}
App fixture(bool installed, bool updates = false) {
    Catalog c;
    addFlatpaks(c,true,updates,{"user"});
    require(c.warnings.isEmpty(), c.warnings.join("\n"));
    require(c.flatpakState == FlatpakState::Configured,"Missed the configured user source");
    for (const auto &a : c.apps) {
        if (a.id == "org.example.StoreFixture" && a.origin == "fixture" && a.scope == "user") {
            require(!a.flathub,"Local remote must not use Flathub listings");
            require(a.installed == installed,"Unexpected installation state");
            return a;
        }
    }
    throw std::runtime_error("Missing fixture in the isolated catalog");
}
void change(App app, Action action) {
    if (action == Action::Install) app.revision = app.reviewedCommit();
    require(app.scope == "user" && app.origin == "fixture" && app.id == "org.example.StoreFixture",
            "Refusing to act on anything outside the fixture");
    bool sawProgress = false;
    std::stop_source controller;
    auto result = transact(app,action,{},[&](const Progress &event) {
        if (event.percent >= 0 && event.percent <= 100) sawProgress = true;
    },controller.get_token());
    require(result.ok,result.text);
    if (action != Action::Remove && result.text.contains('%'))
        require(sawProgress,"Flatpak reported a percentage but the store missed it");
}

void verifyRemoval(const App &app) {
    const auto home = QDir::homePath();
    const auto folder = home + "/.var/app/" + app.id;
    const auto saved = folder + "/data/save";
    const auto sibling = folder + ".Other";
    const auto other = sibling + "/document";
    const auto trash = home + "/.local/share/Trash";
    require(QDir().mkpath(folder + "/data") && QDir().mkpath(sibling),"Private test folders");
    writeFile(saved,"my saved file");
    writeFile(other,"unrelated");
    const auto temp = folder + "/cache";
    require(QDir().mkpath(temp+"/nested") && QDir().mkpath(folder+"/tmp"),"Create private cache");
    writeFile(temp+"/nested/blob","old");
    writeFile(folder+"/tmp/.hidden","temp");
    const auto approved = folders(app);
    qint64 bytes = 0;
    for (const auto &entry : approved) {
        if (entry.disposable) {
            require(entry.reclaimable >= 0,"Missing cache estimate");
            bytes += entry.reclaimable;
        } else require(entry.reclaimable == -1,"Private data counted as cache");
    }
    require(bytes > 0,"Empty estimate for allocated cache files");
    writeFile(temp+"/nested/blob","changed");
    require(!clearCache(app,approved).ok,"Cache changed after review");
    require(QFile::link(saved,temp+"/link") && cacheFingerprint(app,temp).isEmpty() &&
            QFile::remove(temp+"/link"),"Unsafe cache link");
    require(!::link(QFile::encodeName(saved),QFile::encodeName(temp+"/hard")) &&
            cacheFingerprint(app,temp).isEmpty() && QFile::remove(temp+"/hard"),"Shared file");
    require(clearCache(app,folders(app)).ok && !QFile::exists(temp+"/nested") &&
            !QFile::exists(folder+"/tmp/.hidden") && QFile::exists(saved),"Clear verified cache only");
    require(QFile::rename(temp,temp+".old") && QFile::link(folder+"/data",temp) &&
            cacheFingerprint(app,temp).isEmpty() && QFile::remove(temp),"Reject replaced cache root");
    const auto cache = folder + "/.ld.so";
    const auto active = cache + "/active";
    const auto first = QString(64,'a');
    const auto second = QString(64,'b');
    require(QDir().mkpath(cache),"Create loader cache");
    writeFile(cache + "/" + first,"first");
    writeFile(cache + "/" + second,"second");
    auto pointer = [&](const QString &target) {
        require(!::symlink(QFile::encodeName(target),QFile::encodeName(active)),"Create cache pointer");
    };
    for (const auto &invalid : {other,cache + "/" + first,QString("../data/save"),QString("./") + first,
                               first + "0",QString(64,'F'),QString(64,'c')}) {
        pointer(invalid);
        require(!reviewRemoval(app).available() && QFile::remove(active),"Unsafe or missing cache target accepted");
    }
    const auto indirect = cache + "/" + QString(64,'d');
    pointer(QString(64,'d'));
    require(QFile::link(other,indirect) && !reviewRemoval(app).available() && QFile::remove(indirect),
            "Accepted a loader cache link chain");
    require(!::link(QFile::encodeName(other),QFile::encodeName(indirect)) &&
            !reviewRemoval(app).available() && QFile::remove(indirect),"Shared cache target accepted");
    writeFile(indirect,"writable");
    require(!chmod(QFile::encodeName(indirect),0666) && !reviewRemoval(app).available() &&
            QFile::remove(indirect) && QFile::remove(active),"Writable cache target accepted");
    const auto nested = folder + "/data/.ld.so";
    require(QDir().mkpath(nested),"Create nested lookalike");
    writeFile(nested + "/" + first,"nested");
    require(!::symlink(QFile::encodeName(first),QFile::encodeName(nested + "/active")) &&
            !reviewRemoval(app).available() && QFile::remove(nested + "/active"),"Nested cache pointer accepted");
    pointer(first);
    const auto before = reviewRemoval(app);
    require(before.available() && QFile::remove(active),"Valid loader cache was blocked: " + before.reason);
    pointer(second);
    require(reviewRemoval(app).available() && !removeApp(app,{},before).ok && QFile::exists(saved),
            "Accepted changed cache pointer");
    const auto initial = reviewRemoval(app);
    require(initial.available() && initial.folder == folder,"Missing review: " + initial.reason);
    auto forged = initial;
    forged.folder = sibling;
    require(!removeApp(app,{},forged).ok,"Accepted an unreviewed folder");
    writeFile(saved,"updated save");
    require(!removeApp(app,{},initial).ok,"Accepted stale approval");
    const auto alias = folder + ".Alias";
    require(QFile::link(folder,alias),"Create alias");
    require(!reviewRemoval(app).available() && QFile::remove(alias),"Accepted an aliased profile");
    const auto link = folder + "/data/link";
    require(QFile::link(sibling,link),"Create nested link");
    const auto withLink = reviewRemoval(app);
    require(!withLink.available() && withLink.reason.contains("symbolic link") && QFile::remove(link),
            "Nested symlink accepted or not identified");
    require(!::link(QFile::encodeName(other),QFile::encodeName(link)),"Create hard link");
    const auto shared = reviewRemoval(app);
    require(!shared.available() && shared.reason.contains("hard links") && QFile::remove(link),
            "Shared file accepted or not identified");
    require(!mkfifo(QFile::encodeName(link),0600),"Create FIFO");
    require(!reviewRemoval(app).available() && QFile::remove(link),"Special file accepted");
    auto reviewed = reviewRemoval(app);
    require(reviewed.available(),"Missing review before replacement");
    require(QDir().rename(folder,folder+".old") && QFile::link(sibling,folder),"Replace data folder");
    require(!removeApp(app,{},reviewed).ok && QFile::exists(other),"Followed replacement link");
    require(QFile::remove(folder) && QDir().rename(folder+".old",folder),"Restore test folder");
    auto wrong = app;
    wrong.origin = "different";
    require(!reviewRemoval(wrong).available(),"Accepted another origin");
    require(!removeApp(wrong,{},std::nullopt).ok && QFile::exists(saved),"Wrong origin removed data");
    wrong = app;
    wrong.scope = "system";
    require(!reviewRemoval(wrong).available(),"Accepted another scope");
    const auto deployment = qEnvironmentVariable("FLATPAK_USER_DIR") + "/app/" + app.ref;
    if (geteuid() != 0) {
        reviewed = reviewRemoval(app);
        require(reviewed.available() && chmod(QFile::encodeName(deployment),0500) == 0,"Read-only test deployment");
        const auto failed = removeApp(app,{},reviewed);
        require(!chmod(QFile::encodeName(deployment),0700),"Restore test deployment permissions");
        require(!failed.ok,"Expected removal to fail: " + failed.text);
        require(QFile::exists(saved),"Cleanup after failed removal");
        fixture(true);
    }
    require(removeApp(app,{},std::nullopt).ok && QFile::exists(saved),"Default removal touched data");
    require(!reviewRemoval(app).available(),"Reviewed an absent app");
    auto available = fixture(false);
    change(available,Action::Install);
    auto blocked = fixture(true);
    reviewed = reviewRemoval(blocked);
    require(reviewed.available() && QFile::link(sibling,trash),"Set up redirected Trash");
    const auto skipped = removeApp(blocked,{},reviewed);
    require(skipped.ok && skipped.cleanup == Cleanup::Skipped && skipped.text.contains("skipped") && QFile::exists(saved)
            && !QFile::exists(sibling+"/files"),"Unsafe Trash redirect or deletion fallback");
    require(QFile::remove(trash),"Clear test redirect");
    change(fixture(false),Action::Install);
    const auto fresh = fixture(true);
    reviewed = reviewRemoval(fresh);
    require(reviewed.available(),reviewed.reason);
    const auto outcome = removeApp(fresh,{},reviewed);
    require(outcome.ok && outcome.cleanup == Cleanup::Trashed && !QFile::exists(folder),outcome.text);
    auto files = QDir(trash+"/files").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    require(files.size() == 1 && files.first().startsWith(app.id + "-"),"Unexpected Trash contents");
    QFile info(trash + "/info/" + files.first() + ".trashinfo");
    require(info.open(QIODevice::ReadOnly) && QByteArray::fromPercentEncoding(info.readAll()).contains("Path=" + folder.toUtf8() + "\n"),
            "Missing original path");
    require(QDir().rename(trash+"/files/"+files.first(),folder),"Unable to restore private folder");
    require(QFileInfo(active).isSymLink() && QFileInfo(active).symLinkTarget() == cache + "/" + second,
            "Loader cache pointer was lost or rewritten");
    QFile restored(saved), neighbor(other);
    require(restored.open(QIODevice::ReadOnly) && restored.readAll()=="updated save","Save lost");
    require(neighbor.open(QIODevice::ReadOnly) && neighbor.readAll()=="unrelated","Sibling affected");
}

}

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    umask(0077);
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    const auto root = temp.path();
    try {
        for (const auto &name : {"HOME","XDG_RUNTIME_DIR","XDG_CACHE_HOME","XDG_DATA_HOME","XDG_CONFIG_HOME",
                                 "FLATPAK_USER_DIR","FLATPAK_SYSTEM_DIR","FLATPAK_CONFIG_DIR"}) {
            const auto path = root + "/" + name;
            require(QDir().mkpath(path) && qputenv(name,path.toUtf8()),path);
            QFile::setPermissions(path,QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        const auto share = root + "/HOME/.local/share";
        require(QDir().mkpath(share) && qputenv("XDG_DATA_HOME",share.toUtf8()),"Temporary Trash");
        require(QDir::homePath() == root+"/HOME","Expected a disposable home");
        const auto app = root + "/app", runtime = root + "/platform", repo = root + "/repo";
        for (auto path : {app + "/files/bin", app + "/export", runtime + "/files", runtime + "/export",runtime + "/usr"})
            require(QDir().mkpath(path),path);
        const auto arch = command({"--default-arch"});
        const auto platform = "org.example.Platform/" + arch + "/1";
        writeFile(runtime + "/metadata","[Runtime]\nname=org.example.Platform\nruntime=" + platform + "\nsdk=" + platform + "\n");
        writeFile(runtime + "/usr/fixture","test");
        writeFile(app + "/metadata","[Application]\nname=org.example.StoreFixture\nruntime=" + platform + "\nsdk=" + platform + "\ncommand=fixture\n[Context]\nshared=network;\n");
        writeFile(app + "/files/bin/fixture","first");
        command({"build-export","--runtime",repo,runtime,"1"});
        command({"build-export","--runtime",root+"/FLATPAK_SYSTEM_DIR/repo",runtime,"1"});
        command({"build-export",repo,app,"stable"});
        require(command({"remotes","--user","--columns=name"}).isEmpty(),"Expected an empty user installation");
        Catalog empty;
        addFlatpaks(empty,false,false);
        require(empty.flatpakState == FlatpakState::NoSources,"Expected a fresh installation");
        command({"remote-add","--user","--no-gpg-verify","fixture","file://" + repo});
        auto configured = sources();
        require(configured.remotes.size() == 1,"Expected one fixture source");
        auto remote = configured.remotes.first();
        require(remote.scope == "user" && remote.name == "fixture","Wrong test source");
        require(editRemote(remote,RemoteAction::Disable).ok,"Could not disable test source");
        Catalog disabled;
        addFlatpaks(disabled,false,false);
        require(disabled.flatpakState == FlatpakState::Disabled,"Disabled source looked unconfigured");
        remote.disabled = true;
        require(editRemote(remote,RemoteAction::Enable).ok,"Could not re-enable test source");
        Catalog enabled;
        addFlatpaks(enabled,false,false);
        require(enabled.flatpakState == FlatpakState::Configured,"An empty cache hid an enabled source");
        const auto bundle = root + "/sample.flatpak";
        command({"build-bundle",repo,bundle,"org.example.StoreFixture","stable"});
        auto selected = inspectFlatpak(bundle);
        require(selected.error.isEmpty(),selected.error);
        require(selected.ref == "app/org.example.StoreFixture/" + arch + "/stable" &&
                selected.preview.access.contains("Network"),"Invalid bundle review");
        require(flatpakFileArgs(selected,"user").contains("--bundle"),"Incorrect bundle operation");
        writeFile(selected.path,"changed");
        require(!applyFlatpakFile(selected,"user").ok,"Changed package was accepted");
        auto item = fixture(false);
        const auto info = preview(item,{});
        item.revision = info.revision;
        require(item.revision.size() == 64,"Missing install commit");
        auto stale = item;
        stale.revision = QString(64,'0');
        require(!transact(stale,Action::Install,{}).ok,"Unexpected revision accepted");
        fixture(false);
        require(!info.downloadSize.isEmpty() && !info.installedSize.isEmpty(),"Missing package sizes");
        require(info.access.contains("Network"),"Missing Flatpak permission");
        require(!info.runtime.installed && info.runtime.name == "org.example.Platform 1",
                "Missing required runtime");
        // A file remote can lack a cached summary even after a successful listing.
        require(info.runtime.downloadSize.isEmpty() == info.estimatedDownload().isEmpty(),
                "Incomplete runtime sizes must not yield a combined estimate");
        require(info.images.isEmpty() && info.release.isEmpty(),"Unexpected Flathub metadata for local remote");
        std::stop_source canceled;
        canceled.request_stop();
        require(transact(item,Action::Install,{},{},canceled.get_token()).canceled,"Pre-cancel was ignored");
        fixture(false);
        std::stop_source during;
        auto interrupted = transact(item,Action::Install,{},[&](const Progress &event) {
            if (event.cancellable) during.request_stop();
        },during.get_token());
        require(!interrupted.ok && during.stop_requested(),"Flatpak ignored a cancellation request");
        fixture(false);
        change(item,Action::Install);
        auto installed = fixture(true);
        const auto installedPage = preview(installed,{});
        require(installedPage.access.contains("Network") && !installedPage.effectiveAccess.isEmpty(),
                "Installed app lost its declared or effective permissions");
        const auto shared = preview(item,{});
        require(shared.runtime.installed && shared.estimatedDownload() == shared.downloadSize,
                "The estimate includes an installed runtime");
        writeFile(runtime + "/usr/fixture","updated platform");
        command({"build-export","--runtime",repo,runtime,"1"});
        Catalog platforms;
        addFlatpaks(platforms,true,true,{"user"});
        bool foundPlatform = false;
        for (auto update : platforms.pendingUpdates()) {
            if (update.isRuntime && update.ref == platform && update.scope == "user" && update.origin == "fixture") {
                foundPlatform = true;
                reviewFlatpakAccess(update);
                auto missing = update;
                missing.revision = QString(64,'0');
                const auto rejected = transact(missing,Action::Update,{});
                require(!rejected.ok && rejected.text.contains("Flatpak error"),rejected.text);
                ActivityLog history;
                history.append({missing,Action::Update},rejected);
                const auto hint = recoveryHint(history.records.first().toObject());
                require(hint.contains("Flatpak error") && !hint.contains(root),hint);
                auto outcome = transact(update,Action::Update,{});
                require(outcome.ok,outcome.text);
            }
        }
        require(foundPlatform,"A runtime-only update was not listed");
        writeFile(app + "/files/bin/fixture","second");
        command({"build-export",repo,app,"stable"});
        auto pending = fixture(true,true);
        require(!pending.next.isEmpty(),"The new revision was not detected");
        // Only the temporary catalog marks the test repository as eligible.
        pending.flathub = true;
        Catalog automatic;
        automatic.apps.append(pending);
        checkAutomaticAccess(automatic);
        const auto approved = automatic.apps.first();
        require(approved.unchangedAccess && approved.revision.size() == 64,
                "Could not approve the unchanged test manifest");
        writeFile(app + "/metadata","[Application]\nname=org.example.StoreFixture\nruntime=" + platform +
            "\nsdk=" + platform + "\ncommand=fixture\n[Context]\nshared=network;\nfilesystems=home;\n");
        command({"build-export",repo,app,"stable"});
        checkAutomaticAccess(automatic);
        require(!automatic.apps.first().unchangedAccess && automatic.apps.first().revision.isEmpty(),
                "Automatic updates must stop on a permission change");
        change(approved,Action::Update);
        require(command({"info","--user","--show-commit",approved.flatpakRef()}) == approved.revision,
                "The automatic update did not keep the reviewed revision");
        auto manual = fixture(true,true);
        require(!manual.next.isEmpty(),"The revision with new access needs manual review");
        reviewFlatpakAccess(manual);
        require(manual.accessChanges.verified && manual.accessChanges.changed && manual.accessChanges.text.contains("home"),"Missing manual access change");
        change(manual,Action::Update);
        auto updated = fixture(true,true);
        require(updated.next.isEmpty(),"The update is still pending");
        require(updated.key() == installed.key(),"Application identity changed unexpectedly");
        // The same two rules in reverse order change the effective home grant.
        const auto rules = "[Application]\nname=org.example.StoreFixture\nruntime=" + platform +
            "\nsdk=" + platform + "\ncommand=fixture\n[Context]\nfilesystems=";
        writeFile(app + "/metadata",rules + "home;!~;\n");
        command({"build-export",repo,app,"stable"});
        command({"update","--user","--noninteractive","--assumeyes",updated.flatpakRef()});
        require(!command({"info","--user","--show-permissions",updated.flatpakRef()}).contains("filesystems=home;"),
                "Expected the final denial to remove home access");
        writeFile(app + "/metadata",rules + "!~;home;\n");
        command({"build-export",repo,app,"stable"});
        auto ambiguous = fixture(true,true);
        reviewFlatpakAccess(ambiguous);
        require(!ambiguous.revision.isEmpty() && !ambiguous.accessChanges.verified && !ambiguous.unchangedAccess,
                "Reordered home aliases must not qualify for bulk review");
        command({"update","--user","--noninteractive","--assumeyes",updated.flatpakRef()});
        require(command({"info","--user","--show-permissions",updated.flatpakRef()}).contains("filesystems=home;"),
                "Expected the final grant to enable home access");
        auto dirs = folders(updated);
        require(!dirs.isEmpty() && dirs.first().path.startsWith(root + "/"),"Expected an isolated installation path");
        command({"build-export",repo,app,"beta"});
        command({"install","--user","--noninteractive","--assumeyes","fixture","app/"+updated.id+"/"+arch+"/beta"});
        require(cacheFingerprint(updated,root+"/HOME/.var/app/"+updated.id+"/cache").isEmpty(),"Shared branch cache");
        require(reviewRemoval(updated).reason.contains("Another installation"),"Did not detect a second branch");
        command({"uninstall","--user","--noninteractive","--assumeyes","app/"+updated.id+"/"+arch+"/beta"});
        verifyRemoval(updated);
        fixture(false);
    } catch (const std::exception &error) {
        qCritical() << error.what();
        return 1;
    }
    return 0;
}
