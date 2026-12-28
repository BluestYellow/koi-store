#include "i18n.h"
#include "brewsetup.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <unistd.h>

namespace Store {
QString brewPrefix(const QString &home) {
    // The upstream installer limits the prefix to the byte length of its default.
    static const QRegularExpression safeHome(R"(\A/[a-zA-Z0-9_./-]+\z)");
    if (!safeHome.match(home).hasMatch() || QDir::cleanPath(home) != home) return {};
    for (const auto suffix : {"/.linuxbrew","/.brew"}) {
        const auto path = home + suffix;
        if (path.toUtf8().size() <= qsizetype(sizeof("/home/linuxbrew/.linuxbrew")-1)) return path;
    }
    return {};
}

BrewSetup brewRequirements(const Catalog &catalog, const QString &architecture) {
    BrewSetup plan;
    if (architecture != "amd64" && architecture != "arm64") {
        plan.error = Koi::tr("Homebrew setup requires a 64-bit Intel, AMD, or ARM system.");
        return plan;
    }
    QSet<QString> needed{"build-essential","procps","curl","file","git"};
    for (const auto &app : catalog.apps) {
        if (app.source != Source::Apt || (app.arch != architecture && app.arch != "all") ||
            !needed.remove(app.id)) continue;
        if (!app.installed) plan.missing << app;
    }
    if (!needed.isEmpty()) plan.error = Koi::tr("Refresh the Debian catalog. Missing packages: %1").arg(needed.values().join(", "));
    return plan;
}

static QString checkDestination(const QString &prefix) {
    if (geteuid() == 0 || QFileInfo::exists("/etc/homebrew/brew.no_install"))
        return Koi::tr("Homebrew installation is disabled on this system.");
    if (!brewPath().isEmpty()) return Koi::tr("Homebrew was detected. Refresh the catalog.");
    if (prefix.isEmpty() || prefix != brewPrefix(QDir::home().canonicalPath()))
        return Koi::tr("Your home directory does not meet Homebrew’s path requirements. See the official installation guide.");
    const QFileInfo target(prefix);
    if (target.exists() || target.isSymLink())
        return Koi::tr("Koi won’t overwrite an existing folder or link. Check %1 before trying again.").arg(prefix);
    if (!QFileInfo(target.path()).isWritable()) return Koi::tr("Your home directory is not writable.");
    return {};
}

BrewSetup prepareHomebrew(const Catalog &catalog) {
    BrewSetup plan;
    plan.prefix = brewPrefix(QDir::home().canonicalPath());
    plan.error = checkDestination(plan.prefix);
    if (!plan.error.isEmpty()) return plan;
    auto architecture = run("/usr/bin/dpkg",{"--print-architecture"});
    if (!architecture.ok) { plan.error = architecture.text; return plan; }
    auto requirements = brewRequirements(catalog,architecture.text.trimmed());
    requirements.prefix = plan.prefix;
    if (requirements.error.isEmpty()) {
        const auto preview = brewPrerequisites(requirements.missing,requirements.changes,false);
        if (!preview.ok) requirements.error = preview.text.isEmpty() ? Koi::tr("Could not verify the Debian prerequisites.") : preview.text;
    }
    return requirements;
}

bool verifiedBrewInstaller(const QByteArray &script) {
    return QCryptographicHash::hash(script,QCryptographicHash::Sha256).toHex() ==
        "1a3e980f037257256f665a6dd3a67091d6f760e62459ea73c1bbd2e454c6530b";
}

Result installHomebrew(const BrewSetup &plan, const ProgressCallback &report) {
    if (!plan.error.isEmpty()) return {false,plan.error};
    const auto error = checkDestination(plan.prefix);
    if (!error.isEmpty()) return {false,error};
    report({Koi::tr("Verifying the Homebrew installer…")});
    const auto script = fetchCatalogData(brewInstallerUrl);
    if (script.isEmpty()) return {false,Koi::tr("Could not download the Homebrew installer. Check your connection and try again.")};
    if (!verifiedBrewInstaller(script)) return {false,Koi::tr("The Homebrew installer failed verification. Nothing was installed.")};
    QTemporaryFile file;
    if (!file.open() || file.write(script) != script.size() || !file.flush())
        return {false,Koi::tr("Could not stage the Homebrew installer.")};
    const auto installerPath = file.fileName();
    file.close();
    if (!plan.missing.isEmpty()) {
        report({Koi::tr("Installing Debian prerequisites…")});
        auto changes = plan.changes;
        auto result = brewPrerequisites(plan.missing,changes,true);
        if (!result.ok) return result;
    }
    // Create only a fresh, private prefix. Never repair or take ownership of
    // someone else's installation, even if it appeared during authorization.
    const auto changed = checkDestination(plan.prefix);
    if (!changed.isEmpty()) return {false,changed};
    if (!QDir().mkdir(plan.prefix,QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        return {false,Koi::tr("Could not create %1").arg(plan.prefix)};
    report({Koi::tr("Downloading and installing Homebrew…")});
    QProcessEnvironment env;
    env.insert("HOME",QDir::homePath());
    env.insert("SHELL","/bin/bash");
    env.insert("PATH","/usr/bin:/bin");
    env.insert("LC_ALL","C.UTF-8");
    env.insert("NONINTERACTIVE","1");
    env.insert("HOMEBREW_NO_SUDO","1");
    env.insert("HOMEBREW_NO_ANALYTICS","1");
    env.insert("GIT_TERMINAL_PROMPT","0");
    env.insert("GIT_CONFIG_GLOBAL","/dev/null");
    env.insert("GIT_CONFIG_NOSYSTEM","1");
    QProcess installer;
    installer.setProcessEnvironment(env);
    installer.setWorkingDirectory(plan.prefix);
    installer.setStandardInputFile(QProcess::nullDevice());
    installer.setProcessChannelMode(QProcess::MergedChannels);
    // Bound the entire process group, including a stalled Git fetch.
    installer.start("/usr/bin/timeout",{"--kill-after=15s","20m","/bin/bash","--noprofile","--norc",
                                        installerPath,"--path",plan.prefix},QIODevice::ReadOnly);
    if (!installer.waitForStarted()) return {false,installer.errorString()};
    if (!installer.waitForFinished(21 * 60 * 1000) || installer.exitStatus() != QProcess::NormalExit || installer.exitCode() != 0)
        return {false,Koi::tr("Setup stopped. Files may remain in %1.\n").arg(plan.prefix) +
                      QString::fromUtf8(installer.readAll().right(1800)).trimmed()};
    report({Koi::tr("Checking Homebrew…")});
    const auto brew = plan.prefix + "/bin/brew";
    if (brewPath() != brew) return {false,Koi::tr("Koi could not find the new Homebrew installation.")};
    return run(brew,{"--version"});
}
}
