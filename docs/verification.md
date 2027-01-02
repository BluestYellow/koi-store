# Store stabilization checks

Use these regression cases to review behavior independently of the release number.

## How to reproduce the checks

Run CTest as a regular user. Use separate build directories. The native configuration requires Cutefish Toolkit, Qt private headers and Wayland development files. The Qt fallback deliberately disables the toolkit.

```sh
cmake -S . -B build/native -G Ninja -DCMAKE_BUILD_TYPE=Release -DKOI_REQUIRE_NATIVE=ON
cmake -S . -B build/qt -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_DISABLE_FIND_PACKAGE_CutefishToolkit=ON
for build in build/native build/qt
do
    cmake --build "$build" --parallel 4 || exit 1
    mkdir -p "$build/screens"
    STORE_TEST_OUTPUT="$PWD/$build/screens" ctest --test-dir "$build" --output-on-failure || exit 1
done
python3 tests/history.py HEAD
```

## Stage the two Debian packages

After both suites pass, keep the native filename and label the Qt archive as experimental. Both archives have the same Debian package name and version. Distribute them as separate downloads, never as competing entries in one APT index.

```sh
set -eu
for variant in native qt
do
    (cd "build/$variant" && cpack -G DEB)
done
dest=build/packages/0.27.0
mkdir -p "$dest"
cp build/native/koi-store_0.27.0-1_amd64.deb "$dest/"
cp build/qt/koi-store_0.27.0-1_amd64.deb "$dest/koi-store-generic-experimental_0.27.0-1_amd64.deb"
cd "$dest"
sha256sum koi-store_0.27.0-1_amd64.deb koi-store-generic-experimental_0.27.0-1_amd64.deb > SHA256SUMS
sha256sum -c SHA256SUMS
```

## What the checks cover

- Test Activity from the sidebar and Ctrl+J, including Back and Forward, queued cancellation, live completion, filters, and review before retrying. Check dialog titles and action spacing in both themes. Use a short screen and a larger font to verify that Update Preferences keeps the buttons visible while the description scrolls.
- Updates tests hold a simulated source open while another finishes. Check the partial list, inline progress, history navigation, recent result reuse and explicit retry. Review the pending, current, checking and partial captures in both builds. In a disposable desktop session, compare a normal visit with F5. Only the latter should request an APT refresh. While Cutefish is installing, verify that Koi defers APT and reports the other sources.
- The image-updates test uses local responses to cover ELF update hints, source validation, release selection, zsync headers, direct links, catalog refresh, notification eligibility, prerelease ordering and equivalent numeric versions. The AppImage lifecycle test also covers canceled transfers, changed releases, bad checksums, updates and rollback. Desktop tests exercise explicit update selection and source editing. No publisher connection is required.
- The AppImage test builds disposable gzip and Zstandard images, checks the private reader, and verifies installation, launch preferences, menu startup, replacement, rollback and cleanup. It also checks linked AppRun targets, missing revisions, rejected rebuilds, preview shortcut migration and the transition from background checks to the full catalog. It requires squashfs-tools and usable bubblewrap user namespaces. A skipped test in a restricted container leaves this integration unverified. Run the [offline lab](appimage-lab.md) separately for real runtimes.
- In the AppImage review, desktop tests tab through the options and actions in both directions. They compare each control with its original appearance after it loses focus and check that Enter and Escape safely dismiss the review on opening.
- The file-location test uses a private session bus, a simulated file manager, and a disposable installation path. It checks mouse and keyboard activation, text copying, file selection, directory fallback, and a missing directory.
- The engine checks identity, plan changes, failure states, cache boundaries and activity records. The isolated Flatpak test builds a local repository and exercises installation, updates, cancellation and removal.
- The activation test uses a private session bus and traces a simulated Flatpak provider at idle, during the first check and after activation. In a disposable offline environment with installed packages, run `store-tests --monitor-inventory` and `store-tests --catalog-memory` to compare the two catalog modes. Desktop scenarios use offscreen rendering, both color schemes, narrow layouts and simulated jobs. A separate run exercises 150 percent scaling.
- The package test extracts the Debian archive, checks metadata, icons, manuals, dependencies and the production binary, and exercises manual startup without installing anything. Desktop file and AppStream validation require their respective command-line tools.
- Check `ctest --test-dir build/native -N` for all thirteen tests. Minimal builds can omit platform-specific checks. Earlier revisions use the suites available at that revision.

## Reproduce the disposable desktop check

Use a Debian 13 Cutefish system with user namespaces, bubblewrap, headless compositor support and the native build dependencies. Run the following commands from the project root as a regular user. Supply only trusted local packages.

~~~sh
python3 tests/native.py build/native
(cd build/native && cpack -G DEB)
lintian --fail-on error build/native/*.deb
sh tests/cutefish.sh build/native/*.deb build/native/flatpak-tests
~~~

For an upgrade, pass a previous Koi Store DEB as the third argument. APT installs into an empty temporary root using a read-only snapshot of installed dependencies. The script verifies package status, payload checksums and removal. A separate unprivileged session starts the extracted application with a private D-Bus and the headless Cutefish compositor. It checks the Wayland window, buffer and second launch, then exercises the store’s Flatpak operations. Neither session has network access or writable host mounts.

To include Homebrew, use a trusted Linux checkout with its portable Ruby already present. The helper requires Git and GCC. Set KOI_TEST_GCC to the compiler path if it is outside /usr/bin. The test copies the manager into a disposable home, creates a local formula and exercises the Koi catalog, review and transaction code.

~~~sh
cmake --build build/native --target homebrew-tests
KOI_BREW_REPOSITORY="$HOME/.linuxbrew/Homebrew" sh tests/cutefish.sh build/native/*.deb build/native/flatpak-tests
~~~

## Local 0.25.40 checks

- Both builds passed all ten suites, including both color schemes and 150 percent scaling. The native package passed lintian.
- Isolated APT checks covered a fresh install, upgrades from 0.18.0-1 and 0.25.0-1 and removal. These used the local package files and the APT CLI. Interactive PackageKit authorization was outside this test.
- The Cutefish compositor displayed the store on a virtual output. Flatpak used a local repository. Homebrew installed the local formula at 1.0, upgraded it to 2.0 and removed it.
- The local search sample covered 69,493 entries. Text editing, video editing, PDF reading, email and browser queries in Portuguese ranked Text Editor, Kdenlive, Preview, KMail and Falkon first. Rankings can change with catalog metadata.

## Before publishing

Verify screen reader behavior, document portals, interactive Polkit approval and cancellation, and remote package sources in a full disposable desktop session. Run the hosted workflows and review their results. The headless session has no FUSE device or desktop portal.

## Regression cases

| Change | Verification |
| --- | --- |
| guard the hidden Discover page before ratings arrive | Keep the monitor hidden before activation with standard library assertions enabled. |
| show Flatpak permission changes in batch review | Check the visible home access warning and selected package in both themes. |
| bind manual reviews to the exact transaction revision | Reject a stale install commit and apply a pinned update against the disposable remote. |
| compare complete simulated actions and package IDs before applying | Test reordered, changed, missing and additional operations without applying system changes. |
| restrict permanent cleanup to reviewed private Flatpak cache trees | Exercise changed files, links, nested cache, hidden temporary files and profile preservation in a disposable installation. |
| verify the private archive before each PackageKit request | Modify a disposable staged archive and require rejection before simulation. |
| disable unavailable actions during catalog and package work | Verify idle controls disable and recover during simulated installs in both themes. |
| bound command lifetimes and let writes finish after closing | Exercise a timed out subprocess and close then reopen during simulated work. |
| load providers concurrently and show the first available inventory | Check that one partial inventory arrives before the merged set and all sources survive. |
| require confirmation before updating Homebrew itself | Reject update in a fake Homebrew executable and verify normal checks still succeed. |
| report skipped cleanup separately from successful removals | Redirect disposable Trash and check both skipped and completed cleanup flags. |
| record observed installed versions and exact Flatpak revisions | Compare the observed version to a different advertised one and reject unrelated formulae. |
| retain actionable failure reasons without saving raw process output | Reload a failed job and check that the reason survives without its path or token. |
| surface missing launchers and early process failures | Start a missing executable and a nonzero stub and verify visible feedback. |
| isolate partial update checks by provider | Fail each of two independent providers and ensure only healthy results qualify. |
| queue external requests and preserve each open review | Deliver a package then a component while busy and assert both requests stay ordered. |
| share progress history and notifications for auxiliary operations | Simulate failed cache cleanup and confirm worker completion and the history entry. |
| preserve separate AppStream listings and match their launchers | Load two components from one package and assert distinct identities with a shared update target. |
| block unverified Debian and Homebrew installation plans | Simulate unavailable, incomplete and verified plans and check the installation gate. |
| add a persistent switch for optional online content | Disable optional requests at the shared network boundary and check two endpoints without network traffic. |
| include creative and productivity apps across toolkits | Verify that a GTK photography app is eligible without changing the Qt lists. |
| move ranking thresholds to accessible section descriptions | Verify the title and tooltip separately for rendered collections. |
| show a daily local selection when ratings are unavailable | Check empty and populated offline catalogs without fabricating ratings. |
| present featured collections as native navigation rows | Verify all four rows expose a distinct title and description in both builds. |
| Sort All Apps by name, number of ratings, or release date. | Check count and date ordering and preserve the selection through navigation. |
| sort installed applications and packages by natural name | Order editor 2 before Editor 10 regardless of case or toolkit. |
| identify inferred toolkits as estimates in list rows | Check both unknown and inferred toolkit labels. |
| separate applications from tools while keeping exact package matches first | Run a mixed query with an exact command and verify both groups. |
| search Debian package summaries as well as identifiers | Check mixed case and multiple words across identifiers and package summaries. |
| show formula status and version instead of repeated provider labels and restore missing icons | Check installed and available formula metadata and inspect collection icons in both themes. |
| use one primary action and hide redundant checks for pending updates | Check the action count, order and bounds with and without an update. |
| show descriptions and screenshots before technical facts | Compare the rendered positions of the offline overview and package facts. |
| collapse unused gallery space for text-only descriptions | Check the height and column count of the offline description without a screenshot. |
| raise secondary text and button contrast in both color schemes | Calculate foreground and background luminance ratios in light and dark UI tests. |
| show version permissions and expandable package facts before installation | Verify visible version and permissions, disclosure availability and safe cancel behavior. |
| identify incomplete providers and offer an immediate retry | Confirm provider names and the retry action appear and clear together. |
| prioritize Debian security archive candidates and label update categories | Place a security archive candidate before an ordinary package without guessing other severity levels. |
| show one filterable entry per operation with inline retry | Check a failed simulation has one history row and opens the right package on retry. |
| separate the Flatpak form and keep input labels visible | Expand and collapse the source form, use the edit menu and verify the preference picker. |
| offer recovery for empty catalogs without reinstalling a provider | Simulate missing disabled and configured sources and an installed but empty Homebrew catalog. |
| split navigation catalog details operations and progress into focused units | Build all extracted units and exercise navigation, package dialogs and worker callbacks. |
| isolate desktop fixtures and simulated jobs in a test-only executable | Run desktop tests from the separate target and ensure the production CLI excludes smoke mode. |
| split UI scenarios and report failed predicates with line numbers | Run named scenarios with event-loop callbacks instead of fixed modal delays. |
| assert visible permissions revisions digests and binary details | Expand each provider disclosure and verify accessible field names and exact values. |
| align the guides and native screenshots with current behavior | Check screenshot links, named controls and the test-only executable example. |
| require native Cutefish and Wayland in a dedicated CI job | Configure the native build in strict mode and reject a forced fallback in that mode. |
| reuse the native results view and model across refreshes and navigation | Check view and model identity, keyboard focus and scroll offset after returning from a package. |
| index inventories and move search icon decoding and appearance queries off the UI thread | Check indexed lookups, superseded searches and worker-driven icon rendering. |
| share the render buffer and pointer and wheel translation across embedded controls | Exercise mouse wheel and precise touchpad deltas, native popup selection and text fields. |
| separate read-only storage hints from removal protection rules | Test package flags, explicit system protections and known and unknown profile mappings. |
| separate translated prompts from package and action identifiers | Use a test translator for removal and architecture, then verify package identity and the persisted action. |
| validate Debian metadata and enable monitor startup per account | Check AppStream and desktop files, manual and enabled startup, migration, custom overrides and symbolic links. Force a page refresh during a ratings capture. |
| Review [branch history](history.md#review-a-branch). | Check non-merge commit titles and whitespace. Verify that only release preparation commits change the project version. |
| exercise packaged binaries scaled desktops and activation during a theme change | Run native and fallback release suites, inspect extracted binaries and check queue state after a sidebar rebuild and verify the native Cancel target before first paint. |
| Open Discover immediately and move source management out of the catalog sidebar. | Check the first frame, cumulative provider results, sidebar entries and setup access through Software Sources. |
| Start searching from the first printable key in Discover without a click or Enter. | Type from the page, supersede a pending search, clear it and restore the query from history. |
| Rank live Discover results by name, task, keywords and AppStream categories with local English and Portuguese synonyms. | Check partial words, accents, multiword intent, exact commands, source variants and unrelated results with and without an index. |
| Require valid application metadata for automatic updates. | Reject identical malformed and mismatched manifests and retain a valid pinned control. |
| Exclude unverified permissions from batch selection. | Verify mixed batches keep unverified Flatpaks disabled and label partial approval correctly. |
| Require individual consent for permission changes. | Exercise bulk selection and manual opt-in. Detect environment changes without exposing values. |
| Require consent for installs with unknown access. | Check the same opt-in for catalog and file installs. Keep unverified updates blocked. |
| Verify upgrade dependencies and target versions. | Simulate missing requirements, changed dependencies, a stale target and an approved upgrade. |
| Retain known revisions after incomplete checks. | Keep prior Flatpak and APT targets for unchanged installs and exclude completed or upgraded packages. |
| Detect conflicting local and APT package operations. | Cover both job orders, renamed archives, active jobs, all architectures and distinct multiarch targets. |
| Associate declared desktop launchers with their AppStream components. | Match an alternate launcher name while preserving independent components in one package. |
| Honor explicit package IDs before source preferences. | Exercise indexed and unindexed results with a competing installed source and exact package ID. |
| Prevent activation of results from earlier queries. | Click the old row during debounce and check that only the current search becomes interactive. |
| Preserve the selected package across partial catalog results. | Insert a new match before the active row and verify selection by the complete package key. |
| Restore the focused result when leaving details. | Follow a scrolled row into details and verify focus, identity and scroll offset after Back. |
| Rank direct task matches ahead of incidental mentions. | Rank text editors, PDF readers, desktop browsers and mail clients for Portuguese task queries. |
| Match complete categories instead of embedded words. | Keep audio tag editors out of video searches and check both directions of compound category matching. |
| Favor integrated Cutefish apps within each relevance tier. | Compare equivalent editors before and after indexing while preserving exact external app names. |
| Separate libraries from tools in search results. | Classify Debian library sections and library descriptions separately from tools and graphical apps. |
| Use consistent task queries across application lists. | Run identical task queries in Discover, All Apps and Installed and exclude uninstalled matches from Installed. |
| Show Homebrew as the provider for formula results. | Verify provider identity in display text and tooltips and keep version and installation state visible. |
| Enforce top-result quality on competing task matches. | Compare seven tasks with distracting descriptions before and after indexing and retain exact-ID priority. |
| Resolve high-resolution desktop artwork and pixmaps. | Load a 512-pixel-only desktop icon from a temporary data root through the asynchronous worker. |
| Place optional source setup below the catalog. | Compare browsing and setup positions in both themes and exercise dismissal and setup navigation. |
| Reserve only visible recommendations across collections. | Pass a fifth eligible cross-category app to Work and Learn without repeating the first four. |
| Distinguish empty collections from unsuccessful searches. | Open empty popularity and release collections and verify relevant guidance without a search query. |
| Show the distinct pending package count in the sidebar. | Count duplicate launchers once, expose the count to assistive technology and clear it at zero. |
| Include versions and estimated size in individual reviews. | Show version transitions, estimated download sizes and explicit unknown sizes on update rows. |
| Reflect the active operation on package actions. | Check removal and cache cleanup on an installed app with an update available. |
| Apply filters to queued and running operations. | Switch between all, completed and attention views with pending work and empty history. |
| Separate outcomes and recovery guidance from package details. | Check separate timestamps and outcomes on successful and failed jobs and one reason on the failure. |
| Estimate reclaimable space during private folder inspection. | Check allocated blocks in isolated Flatpak caches, exclude personal data and reject changed folders. |
| Size dialogs for the desktop font and available screen. | Measure the longest update preference at 14 points and capture the large-text dialog. |
| Separate source preferences and optional online content. | Expand the native privacy disclosure and exercise the independent source form, picker and edit menu. |
| Isolate desktop scenarios and remove fixed dialog delays. | Run the same desktop checks before and after extraction with event-loop dialog activation. |
| Render permission changes from actual manifest comparisons. | Pass real parser output into batch and individual reviews and verify home and audio changes. |
| Reject malformed update replies and exercise partial outages. | Simulate APT, Flatpak and Homebrew outages and malformed Homebrew JSON while retaining the installed inventory. |
| Unify cancellation and guard progress by operation ID. | Cancel a Homebrew upgrade at preflight and exercise cancellation during an isolated Flatpak transaction. |
| Move scheduling and provider review out of Window. | Check scheduling without a window for unverified, approved, manual and unavailable providers. |
| Expose provider messages and permission labels to Qt translations. | Install a test translator, verify localized permissions and update messages, and extract the Qt catalog. |
| Persist structured diagnostics and safe exit codes. | Reload timeout and process failures, render localized recovery hints and check that private details stay out of history. |
| Check trusted main pushes and require the complete Cutefish suite. | Check the branch and event guard, ten enabled native suites and the package lint step. |
| Exercise the package in a disposable desktop session. | Install, upgrade and remove local DEBs with isolated APT, verify Wayland activation and run the private Flatpak lifecycle. |
| Decode Flatpak permission lists and scalar fields with GLib before comparing them. | Reject malformed escapes, duplicate keys and invalid bus policies on either side. Preserve escaped semicolons. |
| Block automatic and bulk approval of incomplete Flatpak comparisons. | Exercise unsupported sections, unknown grants and stale checkbox state in both themes. |
| Treat unreadable Flatpak declarations as unknown access for catalog and file installs. | Check stale summary removal, escaped paths, valid empty access and explicit consent in the dialog. |
| Keep read-only update records when a provider cannot return the installed inventory. | Lose all inventory twice, retain distinct pending items only in Updates and retire them after recovery or completion. |
| Require a successful provider check before enabling retained updates. | Distinguish an offline check, an inventory-only reload and an unrelated provider check from a confirmed update. |
| Reject inconsistent Flatpak and Homebrew update replies before applying them. | Reject unmatched references, invalid commits, duplicate rows and conflicting versions. Keep a valid empty response. |
| Recheck the Homebrew tap and build requirements before installing or upgrading a formula. | Change the tap, runtime dependency and build dependency independently and reject missing approval or origin. |
| Reduce resident catalog memory by avoiding duplicate metadata and returning unused worker pages. | Compare resident memory before and after an extra trim on a populated catalog and check the installed package index. |
| Defer browsing until activation and check only installed software while the monitor is hidden. | Trace provider calls across idle startup, the first scheduled check and activation. Verify a compact unindexed inventory and check scheduled approval with valid USB filters, unsupported queries and conflicting permissions. |
| Block ambiguous Flatpak filesystem grants and flag reordered permissions for individual review. | Compare reversed home aliases in a local Flatpak repository, block the batch checkbox and reject invalid paths in scheduled checks. |
| Keep known updates when a provider returns an incomplete or conflicting inventory. | Simulate truncated and duplicate Flatpak and Homebrew inventories, preserve pending versions and allow a later complete check to retire them. |
| Bind Homebrew approval to the formula source and current installation state. | Change the recipe checksum, installed versions, pinned state and update status after review and verify no upgrade starts. Exercise an unchanged formula in the isolated Homebrew lifecycle. |
| Stabilize Discover and align window and app controls. | Delay catalog completion and ratings separately. Check the Updates header height and installed app action styles in both themes. |
| Cache Discover and reduce Flatpak startup work. | Check same-day cache hits, invalid data, exact package keys, deferred clicks and parallel Flatpak reads with AppStream labels. |
| Keep Discover icons stable. | Restore a cached PNG before rendering and compare row pixels before and after a late Flathub response. |
| Load Discover icons on first launch. | Compare fresh and restored recommendations with cached Flathub images and with only local AppStream icons. Verify that a different remote cannot supply the fallback. |
