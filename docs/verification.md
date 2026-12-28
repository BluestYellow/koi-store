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

## What the checks cover

- The engine checks identity, plan changes, failure states, cache boundaries and activity records. The isolated Flatpak test builds a local repository and exercises installation, updates, cancellation and removal.
- The activation test uses a private session bus. Desktop scenarios use offscreen rendering, both color schemes, narrow layouts and simulated jobs. A separate run exercises 150 percent scaling.
- The package test extracts the Debian archive, checks metadata, icons, manuals, dependencies and the production binary, and exercises manual startup without installing anything. Desktop file and AppStream validation require their respective command-line tools.
- Check `ctest --test-dir build/native -N` for all ten tests. Minimal builds can omit platform-specific checks. Earlier revisions use the suites available at that revision.

## Before publishing

Use a disposable Cutefish session to check the compositor, screen reader, real authorization dialogs, an upgrade from the published package, removal, and live APT and Homebrew transactions. Run the hosted workflows and review their results. The local suites do not certify these integrations.

## Individual changes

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
| offer name rating count and release sorting in All Apps | Check count and date ordering and preserve the selection through navigation. |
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
| map the original import and verify each stabilization commit | Check the parent, version, changelog and regression note of every commit from the published baseline. |
| exercise packaged binaries scaled desktops and activation during a theme change | Run native and fallback release suites, inspect extracted binaries and check queue state after a sidebar rebuild and verify the native Cancel target before first paint. |
