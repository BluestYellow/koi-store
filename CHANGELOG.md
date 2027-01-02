# Changelog

## Unreleased

## [0.27.0](https://github.com/BluestYellow/koi-store/releases/tag/v0.27.0) - 2027-01-02

### Added

- Review and install local x86-64 Type 2 AppImages without mounting them. Open them from the menu or manage them in Installed. The app page groups Open, Replace from File, and Remove under the app name and shows file details, launch options, and rollback when available.
- Review optional legacy FUSE library support separately from AppImage installation.
- Check approved AppImage sources in Updates and receive scheduled notifications. Review GitHub releases, zsync feeds, and direct HTTPS downloads before updating individual apps.
- Open the installation folder from an AppImage’s Location link and highlight the current file in supported file managers.

### Changed

- Center Cutefish dialog titles, simplify short confirmations, and align cards, scroll bars, and separators across the store.
- Browse Activity in the main window. Filter the history and return to the catalog while a task runs.
- Shorten the Remove and Update All button labels while keeping the confirmation and review steps.
- Opening Updates checks installed software and shows results as each source responds. The page reuses successful results for 15 minutes. Use the refresh button or F5 to check again and refresh the APT index.
- Find the same refresh control on the right of each catalog header. In Updates, it shares a segmented control with preferences. Choose Update All next to the update count to review changes.

### Fixed

- Let Cutefish draw the Koi Store icon background once in the dock and launcher.
- Keep update status messages and source checks readable. Scroll long descriptions in Update Preferences on small screens.
- Update system Flatpaks without requesting a root-only commit override. Reject changes to the reviewed revision.
- Keep a filtered provider error in Activity for failed updates when available.
- Prevent AppImage downgrades, skip rejected rebuilds and check linked AppRun targets before replacing an installation.
- Recover missing AppImage copies, preserve the launch preference during manual replacement and recognize shortcuts from preview builds.
- Keep the keyboard focus outline on the current control when tabbing through an AppImage review. Cancel remains the default without a permanent outline.
- Show each FUSE warning on its own line so the review stays readable when a scrollbar appears.
- Locate the private Qt GUI target for Cutefish Wayland builds on Qt 6.10 and later. Thanks to [Christian Manivong](https://github.com/BluestYellow/koi-store/pull/4) for the fix.

### Packaging

- Provide an experimental Qt build for Debian 13 amd64 without Cutefish dependencies or recommendations. GNOME 48 compatibility is unverified.

## [0.26.2](https://github.com/BluestYellow/koi-store/releases/tag/v0.26.2) - 2026-12-28

### Added

- Start searching by typing in Discover and rank applications by task.
- Choose whether to load optional online content. Discover can show daily local picks offline.
- Sort All Apps by name, number of ratings, or release date.
- Review permissions, versions and package details before installing. Identify Debian security updates and retry failed operations from Activity.

### Changed

- Cache daily recommendations and load Flatpak inventories concurrently.
- Improve contrast, keyboard navigation, application details and recovery when a source is unavailable.
- Keep the catalog responsive while providers load and package jobs finish.
- Enable update checks per account and include desktop metadata and a manual in the Debian package.

### Fixed

- Check Flatpak revisions, APT actions and local archive integrity before applying changes.
- Restrict cache cleanup to reviewed private directories and distinguish skipped cleanup from successful removal.
- Require individual consent for changed or unknown Flatpak access and recheck Homebrew recipes before writing.
- Preserve pending updates during provider outages and prevent stale search results from opening.
- Keep recommendation artwork stable during startup and size dialogs for the available screen.

## [0.18.0](https://github.com/BluestYellow/koi-store/releases/tag/v0.18.0) - 2026-12-28

- Show optional setup shortcuts in Discover when Flatpak or Homebrew needs configuration.
- Offer to add Flathub for the current account and distinguish disabled sources from empty catalogs.
- Install Homebrew from the store without opening a terminal. Review Debian prerequisites and the installation folder before confirming.

## [0.17.2](https://github.com/BluestYellow/koi-store/releases/tag/v0.17.2) - 2026-12-27

- License Koi Store under BSD-3-Clause and include the license in the Debian package.
- Publish an amd64 package for Cutefish on Debian 13 with a SHA-256 checksum.

## Development builds

The entries below document local builds separately from the linked release notes above. The Debian changelog also records 0.25.0-1, an internal package used for upgrade testing.

### 0.17.1

- Link to the public Koi Store repository from About and include the URL in copied details.

### 0.17.0

- Add an About dialog with the app version, development credits, and a button to copy build details.

### 0.16.3

- Use the compositor's popup glass and the compact Cutefish settings selector for menus.

### 0.16.2

- Use a scrolling Cutefish checklist for batch updates with package provenance, version changes and download sizes.

### 0.16.1

- Replaced hand-styled repository fields and standard text context menus with Cutefish controls.

### 0.16.0

- Use Cutefish selectors and drop-down menus in Discover, All Apps, app details, update preferences, and software sources.

### 0.15.1

- Deferred Discover requests while the monitor is hidden and tested single-instance activation on a private session bus.

### 0.15.0

- Added accessible update and source descriptions, status announcements, a keyboard shortcut for Activity, and Qt translation support.

### 0.14.2

- Restricted D-Bus activation to opening the store, guarded against privileged launches, and tested pinned updates when access changes.

### 0.14.1

- Corrected canceled task counts and history write errors. Added a simulated end-to-end batch, failure, and retry test.

### 0.14.0

- Enabled cooperative cancellation for active Flatpak and PackageKit jobs. Canceled changes are identified in Activity.

### 0.13.0

- Added opt-in background checks, Cutefish update coordination, notifications, and automatic updates for unchanged stable user Flathub manifests.

### 0.12.0

- Listed AppStream add-ons for Debian and Flatpak apps. Kept platform runtimes separate from optional extensions.

### 0.11.0

- Added private review and installation of local Flatpak bundles, references, and signed-source descriptors.

### 0.10.0

- Added Software Sources, Flatpak remote management, source preferences, a read-only APT overview, and AppStream links.

### 0.9.0

- Added rating distributions and on-demand community reviews with version information.

### 0.8.0

- Kept rich listings for installed apps and added age ratings, access summaries, active Flatpak permissions and update permission comparisons.

### 0.7.0

- Added update selection, a serialized queue, per-task results, retry reviews, local history, and desktop completion notifications.

### 0.6.0

- Included Flatpak runtimes in update checks, retained pending versions across unrelated transactions, and added download estimates and restart indications.

### 0.5.0

- Added category browsing, Cutefish apps, popular apps, recent updates, and new releases. Search includes AppStream keywords and component IDs.

### 0.4.0

- Grouped matching AppStream IDs in Discover and All Apps. The source selector keeps each installation, remote, architecture, and branch distinct.

### Other early changes

- Shortened installation confirmations to highlight downloads, package changes, permissions, and warnings. Technical details start collapsed for every source.
- Replaced the generic deep cleanup warning for APT and Homebrew with an explanation of package-only removal.
- Fixed a false cleanup warning for Flatpak profiles with a verified internal loader cache link. The removal review now explains which check blocked cleanup.
- Unified package details and installation reviews across Flatpak, Homebrew, APT, and local Debian files. Debian previews now show planned changes and a combined download estimate when available.
- Grouped installed app actions in the header. **Clear Cache** now lists eligible paths in the same confirmation dialog used for installation and removal.
- Added searchable Homebrew descriptions, formula details, installation reviews with missing dependencies and build warnings, and status updates during installation.
- Added native installation and removal reviews with expandable package details. Eligible Flatpak removals can optionally move the current user’s private app folder to Trash after a successful uninstall.
- Installed the Koi Store icon in the Cutefish theme to prevent a second white background in the launcher. Other desktops still use the hicolor icon.
- Renamed the app to Koi Store and added a koi basket icon. The Debian package and executable are now `koi-store`.
- Visible stable Flathub apps now show icons and short descriptions from Flathub in Discover, catalog lists, and app details. The store caches them for offline use.
- Discover shows top-rated Qt 6 apps and a separate daily rotation, followed by **Show All Apps**. Ratings remain available offline after a successful download.

### 0.3.2 - 2026-12-27

- Replaced the illustrated Discover banner and custom cards with grouped Cutefish rows. Select any row to open the package review.
- Adopted Cutefish lists, labels, images, sidebar artwork and divider, confirmation alerts, and scrollable text areas. Package information and file access use the desktop’s theme colors and spacing.
- Centered the Updates action with the header controls and increased its top and right margins. The search field stays in place between sections.

### 0.3.1 - 2026-12-27

- Replaced the separate back links with Cutefish Back and Forward controls. History restores the section, search, scroll position, and package identity.
- Integrated the desktop's search field, segmented filters, buttons, progress indicator, scroll bars, and dialog controls. The sidebar can be resized and reset.
- Applied the system font size, accent, and theme colors. Packages without artwork use desktop file icons.
- Verified the Homebrew page on Cutefish Wayland and checked both color schemes offscreen, including a local package at 150% scale. Privileged package operations were not exercised.

### 0.3.0 - 2026-12-27

- Added pre-installation reviews with package sizes, publisher details, descriptions, screenshots, release notes, and website links when available.
- Separated Flatpak app and runtime estimates and added a summary and full manifest of requested permissions.
- Added dependency information for APT packages, local Debian files, and Linux Homebrew formulae. Local files now open a review page before confirmation.
- Added direct catalog navigation with `--show-app`. Discover cards now open reviews through **View**.
- Tested live Kate metadata, a disposable Flatpak repository, local Debian files, and simulated Homebrew output. Live Homebrew and privileged package changes remain unverified.

### 0.2.1 - 2026-12-27

- Removed the focus border around result lists when returning from app details. Keyboard navigation and item selection still work.

### 0.2.0 - 2026-12-27

- Integrated native Cutefish controls into the sidebar and aligned the page header with the controls.
- Added title dragging, double-click to maximize or restore, and resize handles for integrated windows.
- Updated the launcher icon and simplified sidebar navigation.
- Kept system decorations for other desktops and builds without Cutefish Toolkit.

### 0.1.0 - 2026-12-27

First local preview for Cutefish 1.0 and Debian 13 on amd64.

- Added the Qt 6 storefront, desktop theme integration, featured collections, search, and installed software views.
- Added Flatpak user and system listings and transactions, APT and AppStream integration, local Debian package review, and Linux Homebrew formula management.
- Added app storage inspection, scoped cache cleanup, update checks, and guarded removal.
- Added CMake presets, a Debian package, automated tests, and a GitHub Actions workflow.

#### Validation limits

The local Flatpak lifecycle ran against an isolated repository. PackageKit installations were simulated. Homebrew was tested with a fixture. Real privileged package changes, a live Homebrew installation, and remote CI have not been verified. Toolkit and folder detection are estimates.
