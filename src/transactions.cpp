#include "imageupdates.h"
#include "store.h"
#include "i18n.h"
#include "brewsetup.h"
#include <QLocale>
#include <QRegularExpression>
#include <limits>
#include <flatpak.h>
#if !FLATPAK_CHECK_VERSION(1,14,0)
#error "Koi Store requires Flatpak 1.14 or newer"
#endif
#include <packagekit-glib2/packagekit.h>

namespace Store {
namespace {
// Disconnect the callback before releasing the GLib object it references.
class Cancellation {
    std::unique_ptr<GCancellable,decltype(&g_object_unref)> handle{g_cancellable_new(),g_object_unref};
    std::stop_callback<std::function<void()>> callback;
public:
    explicit Cancellation(std::stop_token stop)
        : callback(stop,[this] { g_cancellable_cancel(handle.get()); }) {}
    GCancellable *get() const { return handle.get(); }
};

Result canceled() { return {false,Koi::tr("Canceled."),false,true}; }

Result status(PkResults *results, GError *error) {
    if (error) return {false, QString::fromUtf8(error->message)};
    if (!results) return {false, Koi::tr("PackageKit did not return a result.")};
    g_autoptr(PkError) failure = pk_results_get_error_code(results);
    if (failure) return {false, QString::fromUtf8(pk_error_get_details(failure))};
    auto exit = pk_results_get_exit_code(results);
    if (exit != PK_EXIT_ENUM_SUCCESS) return {false, QString::fromUtf8(pk_exit_enum_to_string(exit))};
    return {true, {}};
}

Result resolve(PkClient *client, const App &app, Action action, GCancellable *cancel = nullptr) {
    const bool removing = action == Action::Remove;
    PkBitfield filters = pk_bitfield_value(removing ? PK_FILTER_ENUM_INSTALLED : PK_FILTER_ENUM_NOT_INSTALLED);
    if (!removing) pk_bitfield_add(filters, PK_FILTER_ENUM_NEWEST);
    QByteArray name = app.id.toUtf8();
    char *names[] = {name.data(), nullptr};
    g_autoptr(GError) error = nullptr;
    g_autoptr(PkResults) results = pk_client_resolve(client, filters, names, cancel, nullptr, nullptr, &error);
    if (cancel && g_cancellable_is_cancelled(cancel)) return canceled();
    auto outcome = status(results, error);
    if (!outcome.ok) return outcome;
    g_autoptr(GPtrArray) list = pk_results_get_package_array(results);
    for (uint i = 0; i < list->len; ++i) {
        auto package = PK_PACKAGE(g_ptr_array_index(list, i));
        const auto expected = action == Action::Update ? app.next : app.version;
        const auto arch = QString::fromUtf8(pk_package_get_arch(package));
        if (app.id == pk_package_get_name(package) && (app.arch == arch || app.arch == "all" || arch == "all")
            && expected == pk_package_get_version(package))
            return {true, QString::fromUtf8(pk_package_get_id(package))};
    }
    return {false, Koi::tr("The reviewed version is no longer available. Refresh the catalog and try again.")};
}
}

// Resolve the reviewed native versions together so shared dependencies are
// counted once and PackageKit can authorize a single trusted transaction.
Result brewPrerequisites(const QList<App> &missing, QStringList &changes, bool apply) {
    if (missing.isEmpty()) return {changes.isEmpty(),{}};
    g_autoptr(PkClient) client = pk_client_new();
    pk_client_set_interactive(client,apply);
    QList<QByteArray> ids;
    QSet<QString> requested;
    for (const auto &app : missing) {
        if (app.source != Source::Apt || app.installed || !validId(app.id))
            return {false,Koi::tr("Invalid Homebrew prerequisite.")};
        const auto target = resolve(client,app,Action::Install);
        if (!target.ok) return target;
        ids << target.text.toUtf8();
        requested.insert(target.text.section(';',0,2));
    }
    QList<char *> items;
    for (auto &id : ids) items << id.data();
    items << nullptr;
    const auto trusted = pk_bitfield_value(PK_TRANSACTION_FLAG_ENUM_ONLY_TRUSTED);
    g_autoptr(GError) error = nullptr;
    g_autoptr(PkResults) simulation = pk_client_install_packages(client,
        trusted | pk_bitfield_value(PK_TRANSACTION_FLAG_ENUM_SIMULATE),items.data(),nullptr,nullptr,nullptr,&error);
    auto outcome = status(simulation,error);
    if (!outcome.ok) return outcome;
    g_autoptr(GPtrArray) packages = pk_results_get_package_array(simulation);
    QStringList proposed;
    for (uint i = 0; i < packages->len; ++i) {
        auto package = PK_PACKAGE(g_ptr_array_index(packages,i));
        const auto info = pk_package_get_info(package);
        const bool update = info == PK_INFO_ENUM_UPDATING;
        if (!update && info != PK_INFO_ENUM_INSTALL && info != PK_INFO_ENUM_INSTALLING)
            return {false,Koi::tr("APT proposed an unexpected change. Review the prerequisites in Debian & APT.")};
        const auto id = QString::fromUtf8(pk_package_get_id(package));
        requested.remove(id.section(';',0,2));
        proposed << (update ? Koi::tr("Update %1:%2 to %3") : Koi::tr("Install %1:%2 %3"))
            .arg(id.section(';',0,0),id.section(';',2,2),id.section(';',1,1));
    }
    if (!requested.isEmpty()) return {false,Koi::tr("PackageKit could not confirm all Homebrew prerequisites.")};
    proposed.sort();
    if (!apply) {
        changes = proposed;
        return {true,{}};
    }
    if (changes != proposed) return {false,Koi::tr("The Debian packages changed. Review the installation again.")};
    g_autoptr(PkResults) installed = pk_client_install_packages(client,trusted,items.data(),nullptr,nullptr,nullptr,&error);
    return status(installed,error);
}

Result refreshApt() {
    g_autoptr(PkClient) client = pk_client_new();
    pk_client_set_interactive(client, true);
    g_autoptr(GError) error = nullptr;
    g_autoptr(PkResults) results = pk_client_refresh_cache(client, true, nullptr, nullptr, nullptr, &error);
    return status(results, error);
}

namespace {
// The local archive is already on disk. Only count downloads for exact PackageKit IDs.
QString downloadTotal(QSet<QString> pending) {
    if (pending.isEmpty() || pending.size() > 512) return {};
    // Query the local APT index once. A partial or ambiguous result is not a total.
    const auto result = run("apt-cache",QStringList{"show"} + pending.values(),6000);
    if (!result.ok) return {};
    qint64 bytes = 0;
    for (const auto &record : result.text.split("\n\n",Qt::SkipEmptyParts)) {
        const auto fields = controlFields(record);
        const auto key = fields.value("Package") + ":" + fields.value("Architecture") + "=" + fields.value("Version");
        if (!pending.remove(key)) return {};
        const auto size = fields.value("Size").toLongLong();
        if (size <= 0 || size > std::numeric_limits<qint64>::max()-bytes) return {};
        bytes += size;
    }
    if (!pending.isEmpty()) return {};
    return QLocale(QLocale::English,QLocale::UnitedStates).formattedDataSize(bytes,1,QLocale::DataSizeSIFormat);
}

void packageProgress(PkProgress *state, PkProgressType change, gpointer data) {
    if (change != PK_PROGRESS_TYPE_STATUS && change != PK_PROGRESS_TYPE_PERCENTAGE &&
        change != PK_PROGRESS_TYPE_SPEED && change != PK_PROGRESS_TYPE_ALLOW_CANCEL) return;
    const auto status = pk_progress_get_status(state);
    QString stage;
    switch (status) {
    case PK_STATUS_ENUM_WAITING_FOR_AUTH: stage = Koi::tr("Waiting for authorization…"); break;
    case PK_STATUS_ENUM_WAITING_FOR_LOCK: stage = Koi::tr("Waiting for the package manager…"); break;
    case PK_STATUS_ENUM_DOWNLOAD: stage = Koi::tr("Downloading packages…"); break;
    case PK_STATUS_ENUM_DEP_RESOLVE: stage = Koi::tr("Checking dependencies…"); break;
    case PK_STATUS_ENUM_SIG_CHECK: stage = Koi::tr("Verifying signatures…"); break;
    case PK_STATUS_ENUM_INSTALL: stage = Koi::tr("Installing packages…"); break;
    case PK_STATUS_ENUM_UPDATE: stage = Koi::tr("Updating packages…"); break;
    case PK_STATUS_ENUM_COPY_FILES: stage = Koi::tr("Copying files…"); break;
    case PK_STATUS_ENUM_COMMIT: stage = Koi::tr("Applying changes…"); break;
    case PK_STATUS_ENUM_CLEANUP:
    case PK_STATUS_ENUM_FINISHED: stage = Koi::tr("Finishing up…"); break;
    default: stage = Koi::tr("Processing packages…"); break;
    }
    const int percent = pk_progress_get_percentage(state);
    Progress event{stage,percent >= 0 && percent <= 100 ? percent : -1};
    event.cancellable = pk_progress_get_allow_cancel(state);
    const auto speed = pk_progress_get_speed(state);
    if (status == PK_STATUS_ENUM_DOWNLOAD && speed > 0)
        event.rate = QLocale(QLocale::English,QLocale::UnitedStates).formattedDataSize(speed,1,QLocale::DataSizeSIFormat) + "/s";
    (*static_cast<ProgressCallback *>(data))(event);
}

Result debianTransaction(const App &app, Action action, bool simulateOnly, InstallPlan *review,
                         ProgressCallback progress = {}, std::stop_token stop = {}) {
    Cancellation cancellation(stop);
    auto cancel = cancellation.get();
    if (review && !simulateOnly) return {false,Koi::tr("An installation preview must be simulated.")};
    if (!validId(app.id) || (app.source != Source::Apt && app.source != Source::File) ||
        (app.source == Source::File && action != Action::Install) ||
        (action == Action::Remove && app.protectedPackage))
        return {false, Koi::tr("This package cannot be changed here.")};
    g_autoptr(PkClient) client = pk_client_new();
    pk_client_set_interactive(client, !simulateOnly);
    if (progress) progress({Koi::tr("Checking dependencies…")});
    const bool local = app.source == Source::File;
    auto target = local ? Result{true, app.ref} : resolve(client, app, action,cancel);
    if (!target.ok) return target;
    auto utf8 = target.text.toUtf8();
    char *items[] = {utf8.data(), nullptr};
    auto execute = [&](bool preview) -> Result {
        if (stop.stop_requested()) return canceled();
        PkBitfield flags = local ? 0 : pk_bitfield_value(PK_TRANSACTION_FLAG_ENUM_ONLY_TRUSTED);
        if (preview) pk_bitfield_add(flags, PK_TRANSACTION_FLAG_ENUM_SIMULATE);
        g_autoptr(GError) error = nullptr;
        g_autoptr(PkResults) result = nullptr;
        // Simulation can reach 100% before the real operation even starts.
        const auto callback = !preview && progress ? packageProgress : nullptr;
        if (local && !app.matchesArchive())
            return {false,Koi::tr("The staged Debian file changed. Open the original package again.")};
        if (local)
            result = pk_client_install_files(client, flags, items, cancel, callback, &progress, &error);
        else if (action == Action::Remove)
            result = pk_client_remove_packages(client, flags, items, false, false, nullptr, nullptr, nullptr, &error);
        else if (action == Action::Update)
            result = pk_client_update_packages(client, flags, items, cancel, callback, &progress, &error);
        else
            result = pk_client_install_packages(client, flags, items, cancel, callback, &progress, &error);
        auto outcome = status(result, error);
        if (!outcome.ok && stop.stop_requested() && ((error && g_error_matches(error,G_IO_ERROR,G_IO_ERROR_CANCELLED)) ||
            (result && pk_results_get_exit_code(result) == PK_EXIT_ENUM_CANCELLED)))
            return canceled();
        if (outcome.ok && !preview) {
            const auto restart = pk_results_get_require_restart_worst(result);
            outcome.restart = restart == PK_RESTART_ENUM_SYSTEM || restart == PK_RESTART_ENUM_SECURITY_SYSTEM;
        }
        if (!outcome.ok || !preview) return outcome;
        g_autoptr(GPtrArray) plan = pk_results_get_package_array(result);
        bool removesTarget = false;
        bool foundTarget = false;
        QSet<QString> downloads;
        QStringList operations;
        for (uint i = 0; i < plan->len; ++i) {
            auto p = PK_PACKAGE(g_ptr_array_index(plan, i));
            const auto info = pk_package_get_info(p);
            const bool remove = info == PK_INFO_ENUM_REMOVING || info == PK_INFO_ENUM_REMOVE;
            if (remove && action == Action::Remove &&
                target.text.section(';',0,2) == QString::fromUtf8(pk_package_get_id(p)).section(';',0,2)) {
                removesTarget = true;
                continue;
            }
            if (remove ||
                info == PK_INFO_ENUM_DOWNGRADE || info == PK_INFO_ENUM_DOWNGRADING ||
                info == PK_INFO_ENUM_OBSOLETE || info == PK_INFO_ENUM_OBSOLETING) {
                const QString warning = Koi::tr("APT would remove or downgrade a package. Review the dependencies in APT.");
                if (review) review->blocked = warning;
                return {false,warning};
            }
            if (action == Action::Remove) return {false,Koi::tr("Unexpected change during removal.")};
            operations << QString::number(int(info)) + "|" + QString::fromUtf8(pk_package_get_id(p));
            if (!review) continue;
            if (info != PK_INFO_ENUM_INSTALL && info != PK_INFO_ENUM_INSTALLING &&
                info != PK_INFO_ENUM_UPDATING && info != PK_INFO_ENUM_REINSTALLING)
                return {false,Koi::tr("The package manager returned an incomplete installation plan.")};
            const auto name = QString::fromUtf8(pk_package_get_name(p));
            const auto arch = QString::fromUtf8(pk_package_get_arch(p));
            const auto version = QString::fromUtf8(pk_package_get_version(p));
            if (!validId(name) || !validId(arch) || version.isEmpty()) return {false,Koi::tr("Invalid package details.")};
            const auto key = name + ":" + arch + "=" + version;
            if (name == app.id && (action == Action::Update ? app.next : app.version) == version &&
                (arch == app.arch || app.arch == "all" || arch == "all")) {
                foundTarget = true;
                if (!local) downloads.insert(key);
            } else {
                downloads.insert(key);
                auto &changes = info == PK_INFO_ENUM_UPDATING ? review->upgrades : review->additional;
                const auto id = name + (arch.isEmpty() || arch == "all" || arch == app.arch ? "" : ":" + arch);
                if (!changes.contains(id)) changes << id;
            }
        }
        if (!simulateOnly && action != Action::Remove && !app.approvedPlan.matches(operations))
            return {false,Koi::tr("The Debian transaction changed. Review the package and dependencies again.")};
        if (review && foundTarget) {
            operations.sort();
            review->operations = operations;
            review->checked = true;
            if (!review->additional.isEmpty() || !review->upgrades.isEmpty())
                review->downloadTotal = downloadTotal(downloads);
        }
        if (action == Action::Remove && !removesTarget)
            return {false,Koi::tr("APT could not verify the exact package to remove.")};
        return outcome;
    };
    auto preview = execute(true);
    if (simulateOnly || !preview.ok) return preview;
    return execute(false);
}
}

Result changeDebian(const App &app, Action action, bool simulateOnly) {
    return debianTransaction(app,action,simulateOnly,nullptr);
}

InstallPlan debianPlan(const App &app) {
    InstallPlan plan;
    if ((app.installed && app.next.isEmpty()) || !validId(app.id) || !validId(app.arch)) {
        plan.blocked = Koi::tr("No valid APT target is available. Refresh and review this package again.");
        return plan;
    }
    if (app.source == Source::File) {
        const auto id = app.arch == "all" ? app.id : app.id + ":" + app.arch;
        const auto installed = run("dpkg-query",{"-W","-f=${db:Status-Status}\t${Version}",id},3000);
        if (installed.ok && installed.text.startsWith("installed\t"))
            plan.currentVersion = installed.text.section('\t',1,1).trimmed();
    }
    const auto result = debianTransaction(app,app.installed ? Action::Update : Action::Install,true,&plan);
    if (result.ok && !plan.checked && !app.version.isEmpty() && app.version == plan.currentVersion)
        plan.blocked = Koi::tr("This version is already installed. APT reported no changes.");
    if (plan.blocked.isEmpty() && (!result.ok || !plan.checked || plan.operations.isEmpty()))
        plan.blocked = Koi::tr("APT could not verify the changes. Refresh the catalog and review the package again.");
    return plan;
}

// System updates resolve the remote head. verifyTarget still rejects any
// commit other than the one approved in the review dialog.
static QByteArray updatePin(const App &app) {
    return app.scope == "user" ? app.revision.toLatin1() : QByteArray{};
}

QStringList flatpakArgs(const App &app, Action action) {
    if (app.source != Source::Flatpak || !validId(app.id) || !validId(app.arch) ||
        (app.scope != "user" && app.scope != "system") ||
        app.ref.count('/') != 2 || app.ref.section('/', 0, 1) != app.id + "/" + app.arch ||
        !validId(app.ref.section('/', 2))) return {};
    if (app.isRuntime && app.extends.isEmpty() && action != Action::Update) return {};
    QStringList args{action == Action::Install ? "install" : action == Action::Update ? "update" : "uninstall",
                     "--" + app.scope, "--noninteractive", "--assumeyes", app.isRuntime ? "--runtime" : "--app"};
    if (action == Action::Update && !app.revision.isEmpty()) {
        static const QRegularExpression commit(R"(\A[0-9a-f]{64}\z)");
        if (!commit.match(app.revision).hasMatch()) return {};
        if (!updatePin(app).isEmpty()) args << "--commit=" + app.revision;
    }
    if (action == Action::Install) {
        if (!validId(app.origin)) return {};
        args << app.origin;
    }
    if (action == Action::Remove) args << "--no-related";
    return args << app.flatpakRef();
}

TextCallback flatpakProgress(const App &app, ProgressCallback report) {
    // Flatpak numbers the plan rows and reports a separate percentage for each row.
    return [id=app.id,report=std::move(report),names=QHash<int,QString>{}](const QString &line) mutable {
        if (line.startsWith("Looking for matches")) {
            report({Koi::tr("Checking dependencies…")});
            return;
        }
        if (line.contains('\t')) {
            const auto fields = line.split('\t');
            const int index = fields.first().chopped(1).toInt();
            const auto component = fields.value(2).trimmed();
            const auto branch = fields.value(3).trimmed();
            if (index > 0 && fields.first().endsWith('.') && validId(component) && validId(branch))
                names.insert(index,component == id ? "Application" : runtimeName(component,branch));
            return;
        }
        static const QRegularExpression step(
            R"(^(?:Installing|Updating)(?: ([0-9]+)/([0-9]+))?(?:…|\.\.\.)(.*)$)");
        const auto match = step.match(line);
        if (!match.hasMatch()) return;
        const int index = match.captured(1).toInt();
        const int count = match.captured(2).toInt();
        if (!match.captured(1).isEmpty() && (index < 1 || count < index)) return;
        Progress event{names.value(index ? index : 1, "Package")};
        if (count > 1) event.stage += QString(" (%1 of %2)").arg(index).arg(count);
        static const QRegularExpression value(
            R"((?:^|\s)([0-9]{1,3})%(?=\s|$)(?:\s+(([0-9]+(?:\.[0-9]+)?)\s*(?:[kKMGT]?B|bytes?)/s)(?=\s|$))?)");
        // GLib separates the speed and its unit with a nonbreaking space.
        const auto amount = value.match(match.captured(3).simplified());
        if (amount.hasMatch() && amount.captured(1).toInt() <= 100) {
            event.percent = amount.captured(1).toInt();
            if (amount.captured(3).toDouble() > 0) event.rate = amount.captured(2);
        }
        report(event);
    };
}

namespace {
void reportFlatpak(FlatpakTransactionProgress *state, gpointer data) {
    const auto &report = *static_cast<const ProgressCallback *>(data);
    if (!report) return;
    g_autofree auto status = flatpak_transaction_progress_get_status(state);
    Progress event{QString::fromUtf8(status)};
    event.cancellable = true;
    if (!flatpak_transaction_progress_get_is_estimating(state))
        event.percent = flatpak_transaction_progress_get_progress(state);
    const auto bytes = flatpak_transaction_progress_get_bytes_transferred(state);
    const auto elapsed = g_get_monotonic_time() - flatpak_transaction_progress_get_start_time(state);
    if (bytes && elapsed > 250000)
        event.rate = QLocale().formattedDataSize(qRound64(bytes * 1000000.0/elapsed),1,QLocale::DataSizeSIFormat) + "/s";
    report(event);
}

void flatpakOperation(FlatpakTransaction *,FlatpakTransactionOperation *,
                      FlatpakTransactionProgress *progress, gpointer data) {
    g_signal_connect(progress,"changed",G_CALLBACK(reportFlatpak),data);
    reportFlatpak(progress,data);
}

struct FlatpakTarget {
    const App &app;
    bool changed = false;
};

gboolean verifyTarget(FlatpakTransaction *transaction, gpointer data) {
    auto &target = *static_cast<FlatpakTarget *>(data);
    const auto &app = target.app;
    g_autoptr(FlatpakTransactionOperation) op = flatpak_transaction_get_operation_for_ref(
        transaction,app.origin.toUtf8(),app.flatpakRef().toUtf8(),nullptr);
    target.changed = !op || app.revision != flatpak_transaction_operation_get_commit(op);
    return !target.changed;
}

Result managedFlatpak(const App &app, Action action, ProgressCallback progress, std::stop_token stop) {
    Cancellation cancellation(stop);
    auto cancel = cancellation.get();
    // Keep GLib callbacks on this job's worker, including progress delivery.
    g_autoptr(GMainContext) context = g_main_context_new();
    g_autoptr(GMainContextPusher) pushed = g_main_context_pusher_new(context);
    g_autoptr(GError) error = nullptr;
    auto failure = [&]() {
        const bool stopped = stop.stop_requested() && error && g_error_matches(error,G_IO_ERROR,G_IO_ERROR_CANCELLED);
        if (stopped) return canceled();
        if (!error) return Result{false,Koi::tr("Flatpak did not finish the operation.")};
        auto message = QString::fromUtf8(error->message);
        if (action == Action::Update)
            message = Koi::tr("Flatpak error (%1, %2) — %3")
                .arg(QString::fromUtf8(g_quark_to_string(error->domain)),QString::number(error->code),message);
        return Result{false,message};
    };
    if (progress) progress({Koi::tr("Checking dependencies…"),-1,{},true});
    g_autoptr(FlatpakInstallation) installation = app.scope == "user" ?
        flatpak_installation_new_user(cancel,&error) : flatpak_installation_new_system(cancel,&error);
    if (!installation) return failure();
    g_autoptr(FlatpakTransaction) transaction = flatpak_transaction_new_for_installation(installation,cancel,&error);
    if (!transaction) return failure();
    FlatpakTarget target{app};
    g_signal_connect(transaction,"ready",G_CALLBACK(verifyTarget),&target);
    flatpak_transaction_set_no_interaction(transaction,true);
    g_signal_connect(transaction,"new-operation",G_CALLBACK(flatpakOperation),&progress);
    const auto ref = app.flatpakRef().toUtf8();
    const auto revision = updatePin(app);
    if (action == Action::Install) {
        if (!flatpak_transaction_add_install(transaction,app.origin.toUtf8(),ref,nullptr,&error)) return failure();
    } else if (action == Action::Update) {
        if (!flatpak_transaction_add_update(transaction,ref,nullptr,revision.isEmpty() ? nullptr : revision.constData(),&error))
            return failure();
    } else return {false,Koi::tr("Unsupported change.")};
    if (!flatpak_transaction_run(transaction,cancel,&error)) {
        if (target.changed) return {false,Koi::tr("The reviewed Flatpak changed. Refresh and review it again.")};
        return failure();
    }
    return {true,{}};
}
}

Result transact(const App &app, Action action, const QString &brew, const ProgressCallback &progress, std::stop_token stop) {
    if (stop.stop_requested()) return canceled();
    if (app.lastKnownOnly || !validId(app.id) || (action == Action::Install) == app.installed ||
        (action == Action::Update && app.next.isEmpty()))
        return {false, Koi::tr("The selection is no longer valid.")};
    switch (app.source) {
    case Source::Flatpak: {
        auto args = flatpakArgs(app, action);
        if (args.isEmpty()) break;
        if (action != Action::Install) {
            const auto origin = run("flatpak",{"info","--"+app.scope,"--show-origin",app.flatpakRef()});
            if (!origin.ok || app.origin.isEmpty() || origin.text.trimmed() != app.origin)
                return {false,Koi::tr("The selected Flatpak installation changed. Refresh the catalog.")};
        }
        if (action != Action::Remove) {
            if (app.revision.size() != 64) return {false,Koi::tr("Review the Flatpak revision first.")};
            return managedFlatpak(app,action,progress,stop);
        }
        return run("flatpak", args, -1);
    }
    case Source::Apt:
    case Source::File: return debianTransaction(app,action,false,nullptr,progress,stop);
    case Source::Brew: {
        QString target = app.id;
        if (action != Action::Remove) {
            // Only the read-only requirements check can be interrupted safely.
            if (progress && action == Action::Update) progress({Koi::tr("Checking dependencies…"),-1,{},true});
            if (stop.stop_requested()) return canceled();
            const auto current = preview(app,brew);
            if (progress && action == Action::Update) progress({Koi::tr("Preparing upgrade…")});
            if (stop.stop_requested()) return canceled();
            if (!current.canInstall() || !app.approvedPlan.matches(current.plan.operations))
                return {false,Koi::tr("Homebrew requirements changed or could not be verified. Review the formula again.")};
            if (current.section != "homebrew/core") target = current.section + "/" + app.id;
        }
        TextCallback onLine;
        if (progress && action != Action::Remove) {
            // Only translate recognized headings. Logs and commands stay out of the status bar.
            onLine = [&](const QString &line) {
                if (line.startsWith("==> Fetching downloads for:"))
                    progress({Koi::tr("Downloading packages…")});
                else if (line.startsWith("==> Installing dependencies for "))
                    progress({Koi::tr("Installing dependencies…")});
                else if (line.startsWith("==> Installing " + app.id + " dependency: ") ||
                         line.startsWith("==> Upgrading " + app.id + " dependency: ")) {
                    const auto name = line.section(" dependency: ",1).section(' ',0,0);
                    if (validId(name)) progress({Koi::tr("Setting up %1…").arg(name)});
                } else if (line == "==> Installing " + app.id)
                    progress({Koi::tr("Installing formula…")});
                else if (line.startsWith("==> Pouring ")) {
                    const auto name = line.mid(12).section("--",0,0);
                    if (validId(name)) progress({Koi::tr("Unpacking %1…").arg(name)});
                }
            };
        }
        return run(brew, {action == Action::Install ? "install" : action == Action::Update ? "upgrade" : "uninstall",
                          "--formula", target}, -1,onLine);
    }
    case Source::AppImage:
        if (action == Action::Update) return Image::installUpdate(app,progress,stop);
        break;
    case Source::Desktop: break;
    }
    return {false, Koi::tr("This application has no supported package manager.")};
}
}
