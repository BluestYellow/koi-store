# Engine and integration guide

## Catalog

The C++20 engine reads the three inventories concurrently off the GUI thread. Discover accepts input on the first frame. Each provider adds its results to an indexed snapshot. New snapshots preserve open reviews and the active query. AppStream links wait for the full catalog. Package changes stay disabled during explicit refreshes. A bounded Qt thread pool also handles directory inspection and package commands. A single catalog worker serializes reads. An explicit refresh supersedes pending startup results. The window serializes writes. A generation counter discards directory results that belong to a previous selection.

Discover stores up to 20 display rows in discover.json under the user cache directory. It reads the file asynchronously, rejects a different date or schema, and waits for the full catalog before opening a cached entry. Missing keys trigger a new selection. Manual refresh bypasses the snapshot. Remote Flatpak rows use AppStream names, summaries and release versions. Installed versions still come from the local inventory.

The catalog reads the APT cache in read-only mode through libapt-pkg. AppStream supplies localized names, summaries, and cached icons when present. Desktop entries use US English with the default value as a fallback. The engine matches launchers to package owners through dpkg-query. Multiple launchers may belong to one package. A package action affects that entire package.

Flatpak entries preserve the user or system scope, origin, architecture, and branch. The initial display reads cached listings. Refresh requests query remotes and keep a cached fallback on failure. A missing provider or an error is reported in the window. Linux Homebrew uses the installed brew executable for formula names, installed versions, updates, and package changes. It supports unqualified formula names. Taps with qualified names and macOS casks are outside this release.

### Local AppImages

The Debian inventory worker also merges Koi's per-user AppImage records after it reads desktop entries. Only an exact generated shortcut is suppressed as a duplicate. The installation UUID remains stable across replacements. The monitor includes only AppImages with a user-approved update source. Local inventory reads a bounded ELF section for suggestions without contacting a publisher. An absent source in a version 1 record means the user has not decided. An empty source disables checks. A configured source stays pinned across upgrades and rollback.

AppImage checks resolve the latest stable GitHub release, a zsync control file, or a static HTTPS download. A worker uses libcurl with TLS verification, socket address checks, limited redirects, bounded responses and timeouts. Direct connections bypass proxies. Plain file checks compare Content-Length. GitHub assets must match a single compatible filename. The zsync checksum identifies changed bytes and does not establish publisher identity. No AppImage is eligible for unattended replacement. A pending offer is tied to the installation UUID, digest, and approved source. Each queued update rechecks the offer, validates the staged download and launch mode, then reuses the locked replacement path. No downloaded code runs during the update.

The reader verifies ELF and SquashFS boundaries and stages a private copy. It invokes Debian's unsquashfs in a restricted bubblewrap process to list the root and read one desktop entry. The reader also accepts bounded PNG icons and re-encodes their pixels for the menu and catalog. Other artwork falls back to a generic icon. Metadata never supplies executable commands. Installation copies the reviewed bytes again and compares SHA-256 before publication. Koi records two revisions and their individual launch preferences. It locks the installation during a write and checks the existing shortcut before changing it. Removal targets specific managed files and leaves unrelated files in place.

The menu and store start a separate Koi process. A worker holds a shared installation lock, checks the digest and executes the verified file descriptor. Normal startup checks device and helper availability plus a legacy library hint. Extraction uses a private temporary directory. Any unrecognized contents left by a runtime remain untouched. The [FUSE study](appimage-fuse.md) explains compatibility limits. Optional legacy support reuses the APT plan simulation and rejects proposals beyond the one requested library.

### App identities and extensions

Discover and All Apps use matching AppStream IDs, including the legacy desktop suffix, to choose one row per graphical app. An installed variant takes precedence, followed by stable releases, the preferred channel, Flatpak, and the user installation. The selector resolves the full package key every time the user changes variants. An app with a different component ID stays separate even when the names match.

The engine reads category tags, keywords, dated releases, and extension relationships from Debian metadata and each Flatpak installation’s local AppStream catalog. Refresh updates available Flatpak metadata. The ten category filters apply to graphical apps. Popular Apps ranks by vote count. Recently Updated requires a dated predecessor. New Releases includes releases from the last 90 days, including new versions of existing apps. Made for Cutefish checks package and component IDs.

The add-on panel uses explicit AppStream extension relationships. A Flatpak runtime qualifies as an optional add-on when the catalog declares it as an add-on with a matching parent ID prefix, remote, scope, architecture, and branch. Generic runtimes and SDKs only receive updates through the store. Inspect and confirm each add-on separately.

### Flathub icons and summaries

**Load optional online content** in Software Sources controls ODRS, Flathub enrichment and screenshots. It defaults to enabled. Turning it off prevents new requests for these services, including queued requests that have yet to start. Cached content stays local. Package queries, updates and explicitly requested installer downloads remain independent.

The catalog recognizes Flathub by the repository URL in each Flatpak installation. Discover, visible list rows, and app details request metadata for stable Flathub entries. The store sends each visible app ID to Flathub’s AppStream API, checks the returned ID, and accepts PNG icons up to 512 × 512 from the HTTPS media path on dl.flathub.org. Four workers handle downloads and decoding. Scrolling replaces the pending selection with the current viewport.

The presentation cache holds up to 128 entries in memory. Each successful download saves the icon and summary together under the store’s cache directory. Disk entries are reused for seven days and remain available if a later request fails. The store falls back to local metadata and theme icons when necessary. Catalog search and package actions continue to use the local snapshot.

## Package previews

Opening a package starts a read-only lookup. Available packages use a separate two-worker pool. Installed packages load the listing alongside folder inspection. Leaving the page clears queued lookups and invalidates pending results. The page keeps the original package identity for confirmation and installation. `Preview::review` uses the same metadata for two views. The page shows the full listing. The installation confirmation highlights the download, planned changes, permissions, and warnings. Its disclosure holds the package identifiers, architecture, and size breakdown. Both views use the shared summary and technical details controls. Cache clearing, removal, and installation share the dialog frame, scroll area, disclosure, and safe default action.

- The Debian AppStream pool excludes Flatpak metadata. Scoped Flatpak readers own those catalogs. On glibc, the worker releases unused allocator pages after building the snapshot. Run `store-tests --catalog-memory` with a populated read-only catalog to check retained scratch memory.
- Flatpak supplies cached package sizes. The store checks for the runtime in the selected scope and looks up its separate sizes in the same remote’s cache. The remote manifest supplies permissions for the exact ref. A new app with unknown permissions requires explicit consent. Unverified comparisons block updates. User overrides and portal grants can change actual access.
- Installed Flatpaks also show the effective permissions reported by Flatpak. For pending updates, the store compares declared context, D-Bus policies, USB devices, and environment variable names. A missing manifest leaves the comparison unavailable. OARS or Flathub supplies an age rating when present.
- Opening a stable app from a recognized Flathub repository sends its app ID to Flathub’s AppStream API. The page checks the returned ID and distinguishes the latest listed stable release from the package version. Other remotes skip that lookup.
- APT reads the exact candidate version through `apt-cache show` and matches its package name, architecture, and version. AppStream supplements matching graphical packages. Local files use the staged copy’s control fields and file size. Installed Debian entries use `dpkg-query`. Catalog search uses short descriptions read in APT index order.
- The Debian review runs a noninteractive PackageKit simulation on a worker. The plan distinguishes proposed changes from declared dependencies. For up to 512 archives, a single local APT lookup checks every package name, version, architecture, and size before reporting a combined estimate. A staged .deb contributes no download bytes. Incomplete results leave the total unknown. The transaction repeats the simulation and compares the action and full package ID for every operation. Missing or changed plans block installation. Staged Debian files are checked against their SHA-256 digest before simulation and submission.
- A bulk `brew desc` lookup enriches existing catalog entries. The review accepts exactly one matching formula from `brew info --json=v2 --formula`. It checks Linux bottle metadata against the host architecture and the formula directory from `brew --cellar`. Homebrew makes the final build decision. Missing version or dependency information blocks installation and upgrades. Install and upgrade workers recheck the tap, target version, missing and declared dependencies, build requirements, source and bottle metadata against the reviewed plan. The approved plan includes the recipe checksum and installed kegs. Before a write, the formula must still have the reviewed checksum, match the installed versions and report the expected update state. Missing verification data and pinned or disabled formulae block approval. Homebrew resolves the target during execution, so the preflight check does not lock the tap.
- During a Homebrew install, the worker translates recognized output headings into status messages. Only the process result determines success.
- Screenshot requests go only to the HTTPS media paths on dl.flathub.org and appstream.debian.org. Downloads have byte and time limits, reject redirects, and use an in-memory pixmap cache. An unavailable image is hidden. Website links open only on request. Offline reviews retain available catalog information.

## Ranking and interface

Discover builds a read-only search index with each snapshot. Names, identifiers, summaries, component IDs, keywords and categories are case-folded and stripped of combining marks. Graphical apps also receive a set of concepts from a small bilingual vocabulary. The last query term can match a vocabulary prefix of three or more characters. The worker requires every meaningful term to match, then ranks exact names and IDs, prefixes, direct task matches, substrings, metadata, summaries and related concepts. Equal scores favor Cutefish applications. Component grouping respects explicit package IDs before preferences. The engine checks a bilingual ranking matrix on both indexed and unindexed catalogs. Tools and libraries retain literal matching. Search text stays local. Optional listing requests for visible apps still follow the online content preference.

Installed views sort by natural name. All Apps supports name, rating count and release date. The default catalog order uses these toolkit estimates.

1. Qt 6
2. Qt 5
3. GTK 4
4. GTK 3
5. Other or unknown

Flatpak takes precedence within an equal toolkit rank. Direct package dependencies and Flatpak runtime families are signals. A bundled toolkit, a compatibility library, or a different GTK major version in the same runtime may cause misclassification. The detail view labels this field **Likely toolkit**.

Discover ranks available graphical Qt 6 apps by their mean star rating, breaking ties by the number of ratings and then catalog order. Both collections require an average of at least four stars. The top list takes up to four apps with at least 100 ratings. The daily list takes up to four other apps with at least 10 ratings. A stable Flatpak takes precedence over an APT entry with the same component ID. Installed APT launchers use their desktop IDs. The store checks the current ID first, then the legacy `.desktop` form to avoid counting overlapping votes twice.

Create and Edit and Work and Learn use category metadata across toolkits, with at least ten ratings averaging four stars or more. When no rated collection qualifies, Explore the Catalog selects local apps without inventing votes.

The daily list walks through a reproducible shuffle of eligible apps, moving four positions at local midnight. With an unchanged catalog and ratings, the selection stays the same throughout the day and the full pool gets a turn before the cycle repeats. Fewer than eight eligible daily apps can result in overlap between consecutive days. The feed contains aggregate votes, so the rotation does not measure recent popularity.

A background worker downloads the public [Open Desktop Ratings Service](https://odrs.gnome.org/) aggregate ratings feed without sending app IDs or an inventory. The store reuses its cache for one day and requests fresh data on a manual Discover refresh. If the request fails, it keeps the last valid data. **Show All Apps** remains available while ratings load or when none are available. The desktop smoke test reads only cached ratings. It also uses cached Flathub listings unless `STORE_TEST_LIVE=1` is set.

The detail page calculates the average and five-star histogram from the aggregate counts. Read Reviews requests up to 20 written reviews from GNOME ODRS for the selected component using a new random identifier each time. The request includes a generic platform and locale. The response is displayed as text with the version and date if supplied. Reviews are read-only.

Cutefish ListView renders the visible catalog rows. Qt supplies the accessible item model, keyboard selection, and scroll position. Both views use the same row height and pixel offset. Discover uses the same Cutefish row layout and images with a disclosure arrow for each app. Search coalesces edits for 60 ms and reuses catalog entries by index. Discover keeps the current page visible until the worker returns results for the latest query. A pixmap cache avoids decoding artwork for every repaint. The window follows the Cutefish appearance service over session D-Bus and uses the desktop's icon theme, Qt platform integration, and file chooser. Cutefish's librsvg reader handles icon masks and shadows when available. Missing artwork uses a themed MIME type icon for the package or executable.

### Cutefish window controls

On a Cutefish session with toolkit support, the main window uses a single client-side header. The sidebar starts at the top of the window. The controls use `cutefish::ui::window_controls::render` with the current pixel ratio and the desktop's colored or monochrome preference. Qt handles accessible buttons and sends move and resize requests to the compositor. Store dialogs use a single close control and keep cancellation as the default for package confirmation. The file chooser stays with the platform.

The Qt application hosts the Cutefish toolkit in embedded mode. A socket notifier dispatches toolkit events on the GUI thread. Each embedded control draws at the current device scale. Qt handles keyboard navigation, accessibility, and text input. The desktop appearance service supplies the font family, point size, icon theme, color mode, accent, and window control preference.

Cutefish supplies the labels, images, sidebar divider, alert views, and read-only text areas. When available, the sidebar uses the installed Settings artwork. The application composes its package rows and panel backgrounds from the toolkit’s layout, drawing, and theme APIs. Qt handles window management, clipboard integration, and text selection. Builds without the toolkit fall back to Qt widgets.

Back and Forward share a bounded history of 64 transitions. Entries store the section, query, scroll offset, and full package identity. Reopening a detail page resolves its key against the current catalog. A missing key returns to the listing. A local review uses the original staged file while it remains in history. Opening another local package can evict an earlier review. Closing the store drops the history.

Cutefish RowComboBox draws standalone and in-row selectors. Embedded menus use the toolkit's layout, check marks, and keyboard navigation in a Qt popup. On Wayland, Koi sends the toolkit's popup glass settings to the compositor on Qt's own connection. The [Cutefish surface blur protocol](https://github.com/cutefishos/cutefish-toolkit/blob/acbf913/protocols/cutefish-surface-blur-v1.xml) and toolkit license are in `src/protocols/`. The popup uses an opaque theme background where compositor blur is unavailable. Repository fields use Cutefish TextField frames with Qt input methods and editing actions. The update review uses Cutefish checkboxes in a scrolling panel. Builds without the toolkit retain Qt controls.

The desktop smoke test checks the two arrow states, history traversal, row activation after scrolling, restored scroll positions, sidebar resizing and reset, search, segmented filters, dialog cancellation, long messages, update button margins, window controls, and both color schemes. Set `STORE_TEST_OUTPUT` to an existing directory under `build/` to save screenshots.

## Transactions and personal files

- Flatpak installations and updates in the queue use libflatpak transactions. Each catalog install and update is pinned to a reviewed commit. The CLI handles queries, local files, repository management, and removal with separate arguments. Updates and removals verify the installed origin and use the exact scoped ref. Removal passes `--no-related` and omits the data deletion option.
- Software Sources lists APT configuration in read-only mode and lets users add, enable, disable, or remove Flatpak repositories after confirmation. The store never forces remote deletion. The prefilled Flathub source is optional. Re-enable a disabled source or re-add a removed source using its original location and name.
- Local Flatpak bundles, references, and repository descriptors are staged privately and checked by SHA-256 before applying. The review shows the target, declared sources, and available access data. Local repository descriptors must include a signing key. Review the publisher separately. AppStream links open a catalog entry and never start an installation.
- APT changes use the PackageKit APT backend. The store resolves the reviewed version, simulates the transaction, and declines plans that would remove additional packages or downgrade software. Essential and selected desktop infrastructure packages cannot be removed from this UI. Dependency changes are possible and the package manager remains responsible for authorization.
- A local Debian file is copied to a private temporary directory before inspection. The reviewed copy remains available until the transaction ends. A digest identifies that copy. It does not authenticate the publisher. A package may execute privileged maintainer scripts.
- Homebrew setup uses PackageKit to simulate missing native Debian prerequisites together. The worker rechecks the proposed changes before requesting a trusted installation. Koi downloads [a pinned installer](https://github.com/Homebrew/install/blob/1df8e3f87f3a84ebc3ec2ebde1e17fcd44909b68/install.sh) and checks its SHA-256 before any package changes. Update the URL and digest together after reviewing upstream changes. The digest covers the installer only. Homebrew fetches its own releases and dependencies.
- The installer runs with `NONINTERACTIVE=1` and `HOMEBREW_NO_SUDO=1` in a new `~/.linuxbrew` directory, or `~/.brew` when the longer path exceeds the installer limit. Koi checks the executable with `brew --version` and reloads the catalog. There is no automatic rollback.
- Homebrew runs as the current user. Checks only query outdated formulae. Update Homebrew requires separate confirmation. All commands disable implicit auto-updates.
- A launcher without an identified package owner can be opened. Automatic update and removal remain unavailable because the store cannot infer how it was installed.
- Storage inspection looks for existing Flatpak directories, declared filesystem permissions, known XDG and Cutefish locations, package directories, and Homebrew prefixes. It lists up to 12 representative Debian file locations. These are hints about storage and access. No runtime file tracing occurs.
- Only reviewed, unshared private Flatpak cache and temporary directories qualify. Clearing files requires confirmation. The engine rechecks eligible paths against the approved list, opens owned directories relative to the home directory, rejects unsafe trees, and avoids traversing child directories on another filesystem. It keeps cache roots, app data, settings, and shared temporary folders. If no private cache can be identified, cleanup is disabled.

### Queue and update policy

Update All opens a selectable review with Flatpak access changes. Only verified entries with no permission changes qualify for bulk Flatpak app selection. Flatpak filesystem aliases are normalized before detecting conflicts. Conflicting rules or parent traversal prevent verification. Reordering a permission list requires individual review. An incomplete installed inventory invalidates the affected Flatpak scope or Homebrew inventory, even when the command reports success. A failed check preserves pending versions for unchanged installations and disables those actions until a successful refresh. Candidates from the Debian security archive are listed first. This identifies the repository, without assigning a severity to individual changes. APT launchers sharing a package and architecture count once. The estimate reports unknown sizes separately. Dependencies, caches, and remote changes affect the final transfer. A full successful check saves its timestamp. A refresh after a change retains unrelated pending Flatpak and Homebrew versions if the installation is unchanged.

Package operations run sequentially. Browsing and adding jobs to the queue remain available. Queued jobs can be withdrawn. The active operation can accept a cancellation request through libflatpak or PackageKit when supported. Each job has its own result. Successful changes stay applied when a later job fails. Review and Retry reopens the exact package page or the staged Debian copy. Use normal removal or reinstall to reverse a package change when the provider allows it. There is no batch rollback.

The store sends desktop notifications and atomically saves up to 100 results in the user’s application data directory as `activity.json`. Records contain package and source identifiers, requested and observed versions, timestamps, sanitized failure categories, available process exit codes, cleanup outcomes and restart flags. Raw command output and reviewed local paths are excluded. Detailed failures and staged copies for retries live in memory for the current session.

Manual checks are the default. Koi creates a per-user XDG autostart file on opt-in and removes only a matching file on opt-out. Existing opt-ins migrate when Koi first runs after an upgrade. Custom entries and symbolic links are preserved. The opt-in monitor uses a single session bus service and checks every six hours. While hidden, it defers browsing, reads installed packages and update candidates only, and skips AppStream and search indexes. Activation loads the full catalog. Closing the idle window retains pending updates and releases the browsing inventory. It reads the local APT cache and observes the Cutefish SoftwareUpdate service to avoid competing checks and duplicate APT notices. Scheduled installation requires a successful Flatpak check, a stable Flathub app in the user installation, and identical installed and candidate metadata. The worker pins the approved commit. Flatpak may also update dependencies. Other packages and changed permissions need manual review.

### Optional removal cleanup

Koi Store treats package removal and moving data to Trash as separate operations. The unchecked option is available only for a single installed Flatpak whose private folder can be reviewed. The review uses the exact ID under `~/.var/app` and never consumes the displayed storage hints, package file lists, permissions, or cache cleanup candidates. It checks all Flatpak installations and running instances. APT and Homebrew use a package-only review without a personal folder or fingerprint. Installed local .deb files belong to APT. A launcher without a package owner has no removal action.

The worker opens owned directories relative to directory descriptors with Linux `openat2`. Symlinks in the profiles directory, nested mounts, hard links, special files, foreign owners, group-writable directories, and inspection errors block the move. The only allowed symbolic link in the app folder is Flatpak’s `.ld.so/active`. It must name a single 64-character lowercase hexadecimal file in the same directory. The worker reads the pinned link text without following it and checks the target separately. It must be a regular file owned by the current user with one link and no group or other write permissions. Both entries contribute to the fingerprint. A metadata fingerprint covers the application identity, names, inode numbers, sizes, and change times. Review stops after 100,000 entries or 64 levels. The worker rechecks the review before uninstalling and checks the data and absence of the app after success. The checks cannot lock out unrelated processes changing files or reinstalling the app concurrently.

Cleanup uses a single no-replace rename into the current user’s standard home Trash with restore metadata. The store never recursively deletes the reviewed folder or empties Trash. If the move fails, the package can still be uninstalled. The status explains when cleanup was skipped. Restore the folder before restarting a reinstalled app to avoid a name conflict.

## Verification

Set `STORE_TEST_LIVE=1` for an optional desktop smoke test against available Kate listings. Set `STORE_TEST_BREW=1` to review real metadata for `jq` and `openssl@3` with the local Homebrew executable. Use `STORE_TEST_APT=1` for a PackageKit simulation of an available Kate package and any local .deb supplied to the smoke test. These checks dismiss installation dialogs. The default smoke test uses synthetic previews.

CTest runs engine checks on temporary files, a Flatpak lifecycle test against a disposable local repository, and an offscreen desktop test with simulated queue results. Native builds with dbus-run-session and gdbus also exercise the disabled monitor, activation, and single-instance routing on a private bus. The Flatpak test creates its own home, user installation, runtime, and application. On native builds with `dbus-run-session`, it routes session and system bus requests to a private bus for the duration of the test. This also works in a container without a system bus. The mock Homebrew executable is injected explicitly. These tests do not confirm privileged writes against the host system.

Run the following commands after a release build for additional local checks.

```sh
./build/release/store-tests --inventory
./build/release/store-tests --simulate ./build/packages/koi-store_0.26.2-1_amd64.deb
mkdir -p build/screens
QT_QPA_PLATFORM=offscreen STORE_TEST_OUTPUT="$PWD/build/screens" ./build/release/koi-store-ui-tests --smoke-test
```

Inventory output and screenshots can include local application names and paths. Keep them private. The optional simulation compares two independent PackageKit previews of the local file and of the ninja-build package. It requires an available, uninstalled ninja-build candidate and a local package with a pending change. It does not approve either transaction. Before a public release, verify the Polkit dialog, cancellation, real APT changes, and a real Linux Homebrew installation in a disposable desktop session.

## Accessibility and translation

Press Ctrl+J to inspect Activity. Search results expose the package name, summary, provider, installation, and update information to assistive technology. The update checklist describes each row, rating bars report their vote count, and the footer announces changes through Qt accessibility events. The desktop test checks the accessible model and rating bar data. Verify the reading order with a screen reader on a desktop before release.

The source language and the default build use US English. Navigation, collection names, package controls, and dialogs use the Koi translation context. Category filters, activity actions, access keys and storage rules use stable identifiers. Destructive prompts receive an explicit flag, independent of button text. The engine tests install a temporary translator to check that display labels change while identifiers and action codes stay intact. Package metadata, backend diagnostics, and some status messages remain in English. Use Qt Linguist tools to extract the strings and compile a reviewed catalog under the build directory.

```sh
mkdir -p build/translations
/usr/lib/qt6/bin/lupdate src -source-language en_US -target-language en_US -ts build/translations/koi-store_en_US.ts
/usr/lib/qt6/bin/lrelease build/translations/koi-store_en_US.ts -qm build/translations/koi-store_en_US.qm
cmake --preset release -DKOI_TRANSLATIONS="$PWD/build/translations/koi-store_en_US.qm"
```

Pass absolute paths separated by semicolons for multiple Qt catalogs. The app selects a matching embedded catalog for the desktop language. Clear the CMake option with `-DKOI_TRANSLATIONS=` to restore the default build.
