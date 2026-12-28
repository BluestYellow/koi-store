#include "i18n.h"
#include "sources.h"
#include <QDir>
#include <QFile>
#include <QRegularExpression>

namespace Store {
bool httpsSource(const QString &value) {
    const QUrl url(value,QUrl::StrictMode);
    return url.isValid() && url.scheme() == "https" && !url.host().isEmpty() && url.userInfo().isEmpty()
        && !url.hasQuery() && !url.hasFragment();
}

QString appstreamId(const QString &uri) {
    static const QRegularExpression link(R"(\Aappstream:(?:/{1,3})?([A-Za-z0-9][A-Za-z0-9_.+-]{0,254})/?\z)");
    auto id = link.match(uri).captured(1);
    if (id.endsWith(".desktop")) id.chop(8);
    return id;
}

QStringList aptSources(const QString &directory) {
    QDir dir(directory);
    QStringList files{"sources.list"};
    for (const auto &name : QDir(dir.filePath("sources.list.d")).entryList({"*.list","*.sources"},QDir::Files))
        files << "sources.list.d/" + name;
    QStringList result;
    auto append = [&](const QString &uri, const QString &suite, bool enabled) {
        const QUrl url(uri);
        if (!url.isValid() || url.scheme().isEmpty()) return;
        const auto origin = url.adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
        result << origin.toDisplayString() + "  ·  " + suite + (enabled ? "" : "  ·  Disabled");
    };
    for (const auto &name : files) {
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;
        const auto content = QString::fromUtf8(file.read(1024*1024));
        if (name.endsWith(".sources")) {
            for (auto record : content.split("\n\n",Qt::SkipEmptyParts)) {
                auto entry = controlFields(record);
                for (auto url : entry.value("URIs").simplified().split(' ',Qt::SkipEmptyParts))
                    append(url,entry.value("Suites").simplified(),entry.value("Enabled").toLower() != "no");
            }
        } else {
            static const QRegularExpression deb(R"(^deb(?:-src)?\s+(?:\[[^\]]*\]\s+)?(\S+)\s+(\S+))");
            for (auto line : content.split('\n')) {
                auto item = deb.match(line.trimmed());
                if (item.hasMatch()) append(item.captured(1),item.captured(2),true);
            }
        }
    }
    result.removeDuplicates();
    return result;
}

Sources sources() {
    Sources result;
    for (const QString scope : {"user","system"}) {
        const auto listing = run("flatpak",{"remotes","--"+scope,"--show-disabled","--columns=name,url,options"},5000);
        if (!listing.ok) { result.errors << listing.text; continue; }
        for (const auto &line : listing.text.split('\n',Qt::SkipEmptyParts)) {
            auto f = line.split('\t');
            if (f.size() < 2 || !validId(f[0])) continue;
            result.remotes << Remote{scope,f[0],f[1],f.value(2).contains("disabled")};
        }
    }
    result.apt = aptSources("/etc/apt");
    return result;
}

QStringList sourceArgs(const Remote &remote,RemoteAction action,const QString &file) {
    if (!validId(remote.name) || (remote.scope != "user" && remote.scope != "system")) return {};
    const auto flag = "--" + remote.scope;
    switch (action) {
    case RemoteAction::Enable: case RemoteAction::Disable:
        return {"remote-modify",flag,action == RemoteAction::Enable ? "--enable" : "--disable",remote.name};
    case RemoteAction::Remove: return {"remote-delete",flag,remote.name};
    case RemoteAction::Add:
        if (!httpsSource(remote.url)) return {};
        if (!file.isEmpty()) {
            if (!QDir::isAbsolutePath(file) || !file.endsWith(".flatpakrepo")) return {};
            return {"remote-add",flag,"--from",remote.name,file};
        }
        if (!QUrl(remote.url).path().endsWith(".flatpakrepo")) return {};
        return {"remote-add",flag,"--from",remote.name,remote.url};
    }
    return {};
}

Result editRemote(const Remote &remote,RemoteAction action,const QString &file) {
    const auto args = sourceArgs(remote,action,file);
    if (args.isEmpty()) return {false,Koi::tr("Use a valid remote name and an HTTPS .flatpakrepo address.")};
    if (action != RemoteAction::Add) {
        const auto before = sources();
        bool found = false;
        for (const auto &item : before.remotes)
            if (item.channel() == remote.channel() && remote.url == item.url && remote.disabled == item.disabled)
                found = true;
        if (!found) return {false,Koi::tr("This source changed. Open Software Sources again.")};
    }
    return run("flatpak",args,-1);
}
}
