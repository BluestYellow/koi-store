# Using Koi Store

[Build and run Koi Store](../README.md#build-and-run)

## Set up software sources

APT installs Flatpak as a dependency of the Koi Store Debian package. Homebrew and Flathub are optional. Discover shows **More software sources** if Homebrew is missing or Flatpak needs setup. **Dismiss** hides the suggestions on future visits. You can also reach setup from **Software Sources** in the sidebar.

- **Set Up Flatpak** offers **Add Flathub…** when no sources are configured. Review the address and confirm to add Flathub for your account and refresh the catalog. Cancel leaves the configuration unchanged. Use **Software Sources** to choose another source, enable a disabled source, or configure all users. System changes may require desktop authorization. If Flatpak itself is missing, follow the Debian instructions and choose **Check for Flatpak**.
- **Set Up Homebrew** offers **Install Homebrew…** when Koi cannot find an installation. Review the destination and Debian package changes, then select **Install**. The desktop may ask for authorization to install prerequisites for all users. Koi verifies the [official installer](https://github.com/Homebrew/install) and runs it for your account. The catalog loads automatically, without opening a terminal or changing your shell settings. If you set up Homebrew outside Koi, choose **Check Again**.
- Koi uses a new folder under your home directory. Homebrew limits the installation path length and some formulae may need to build from source. Koi will stop if the destination already exists. See [Homebrew on Linux](https://docs.brew.sh/Homebrew-on-Linux) for the standard installation and troubleshooting.

Setup needs an internet connection for downloads. Offline, you can still read the instructions and browse cached listings. To undo a source change, use **Software Sources** to disable or remove the remote. Flatpak can refuse removal while installed apps depend on it. If Homebrew setup fails, any installed Debian prerequisites and partial files remain. Removing Koi leaves Homebrew in place.

## Local AppImages

Open one local `.AppImage` with **Open Package**, drop it onto Koi or select Koi in **Open With**. The file manager keeps your default handler. Koi supports conventional x86-64 Type 2 images with a SquashFS payload and an application desktop entry. The reader needs bubblewrap, user namespaces and squashfs-tools. Inspection does not run the file or require a FUSE mount.

Check the file and its source before continuing. An AppImage supplies its own name and version. A matching checksum identifies the reviewed bytes but cannot verify the publisher. The program runs with your account's access to files. **Run Once** uses a temporary executable copy. **Install** keeps a separate copy under `$XDG_DATA_HOME/koi-store/appimages` (normally `~/.local/share/koi-store/appimages`) and adds a menu shortcut. Original permissions, existing integrations and portable profiles stay in place. A copy can start with a different profile.

- Use **Run without FUSE** when available to have the runtime extract the app at startup. This takes extra time and space. Some runtimes leave extracted files in the user cache. The setting applies to the selected installation in Koi and the desktop menu.
- **Review Legacy FUSE Support** is available for eligible older runtimes with a missing library and a compatible Debian candidate. Review the separate system-wide installation and authorize it through the desktop. It may require a network connection. Device or mount restrictions can still prevent a normal launch.
- Find the app by name in search or **Installed**. Close it before changing it. Use **Replace from File** to review another build and **Roll Back** to switch to the retained version with its launch preference. This cannot reverse changes the application made to your data. Koi does not check AppImage updates online.
- **Remove** deletes managed versions and the generated shortcut. It leaves personal data and system libraries in place. If Koi detects changed files, review the installation folder before proceeding. Removing Koi itself leaves the copies on disk and disables their menu launchers.

## Window controls and navigation

On Cutefish, use the controls above search to close, minimize, or maximize the window. Drag an empty area in the header to move the window. Double-click it to maximize or restore. The controls follow the colored window controls preference in Cutefish Settings. Dialogs use the single close button provided by Cutefish for dialogs.

Use the paired **Back** and **Forward** arrows beside the page title to revisit sections, searches, and app details. You can also use the side buttons on a mouse. Drag the edge of the sidebar to resize it. Double-click the divider to reset its width.

Open **About** at the bottom of the sidebar to see the app version, developer, build tools, interface, architecture, and application ID. **Copy Details** copies these values and the repository URL for a bug report. **View on GitHub** opens the [project repository](https://github.com/BluestYellow/koi-store) in your browser.

## Find and manage software

Discover and All Apps group entries that share an AppStream ID. Open the app page to compare versions, Flatpak branches, and user or system installations. Installed copies take priority. In **Discover**, start typing to search Flatpak, Debian and Homebrew. Results appear automatically. Press Enter to focus the first result or Escape in the search field to clear it. You can start a search while sources load in the background. Results expand as each source becomes available.

- Try a task like “photo editor” or “screen recorder.” Discover recognizes common English and Portuguese terms, ignores accents and matches partial words. It uses local metadata, so coverage depends on the descriptions, keywords and categories each source provides. Exact names and package IDs come first.
- **Browse Categories** filters graphical apps by desktop and AppStream categories. **Made for Cutefish** uses Cutefish package and component IDs. **Popular Apps** ranks by rating count. **Recently Updated** uses dated releases with a known predecessor. **New Releases** covers stable releases from the last 90 days. Coverage depends on local metadata. Refresh to update Flatpak AppStream data.
- **Discover** includes **Create and Edit** and **Work and Learn** across toolkits. Two Qt 6 collections show up to four apps each. **Top-Rated Qt 6 Apps** ranks apps with at least 100 ratings. **Today’s Qt 6 Picks** rotates daily among other apps with at least 10 ratings. Both require an average of at least four out of five stars. **Show All Apps** opens the full graphical catalog, even when ratings are unavailable. Search from Discover to include command-line tools and libraries. Use the Apps, Tools and Libraries tabs to switch between matches. An exact package name takes priority. All Apps can sort by name, number of ratings or release date. Installed lists use natural name order when the search field is empty. Discover, All Apps and Installed Apps understand the same task queries within their respective catalogs. System and package lists use literal search.
- **Explore the Catalog** shows local suggestions if ratings are unavailable. Turn off **Online content and privacy** → **Load optional online content** in **Software Sources** to stop new requests for ratings, reviews, remote descriptions, icons and screenshots. Cached items remain visible. Package managers still use the network.
- **Next request** opens the next waiting package or app link without replacing your current review.
- Select an app row to review the package before installation. The page shows available sizes, developer and license information, descriptions, links, and screenshots. Click a screenshot to enlarge it. You can also open an entry with `koi-store --show-app org.kde.kate`.
- Installed apps keep their catalog descriptions and screenshots when available. Flatpak pages show declared permissions, current overrides, and a comparison for pending updates. When a catalog or local Flatpak app has no readable permissions, installation requires checking **Install with unknown permissions**. Only proceed if you trust the publisher. Age ratings come from AppStream or Flathub when provided. Permissions and publisher verification do not guarantee safety.
- Check **Package information** on the app page for identifiers, the Flatpak branch, or a local file’s SHA-256 checksum. The page also lists Flatpak permissions. Choose **View Flatpak Manifest** to inspect the full declaration. A release listed by Flathub can differ from the version available through a remote.
- Choose **Install** to see the version, review Flatpak access, expand **Technical details**, confirm who will get the app and review the estimated download and any additional package changes. For Flatpak, the estimate includes a required runtime if it is missing from the selected installation. Choose **Cancel** or press Escape to leave without installing.
- **Add-ons** lists catalog extensions declared for an app. Review each extension separately. Flatpak add-ons match the installation, source, architecture, and branch of the host app. Refresh the catalog if AppStream metadata is missing.
- **Ratings and reviews** displays aggregate votes for recognized components. Choose **Read Reviews** to request up to 20 comments from GNOME ODRS with the component ID, US English locale, generic Linux platform, and a random per-request identifier.
- **View Dependencies** lists declared Debian requirements. For APT and local .deb files, a separate simulation shows additional packages and updates. When every archive size is available, the estimated download includes dependencies. Local files already on disk are excluded. Cached files and later changes can affect the final transfer.
- Find Homebrew formulae by name or description in **Discover**. Checks use existing Homebrew metadata. **Software Sources → Manage Homebrew → Update Homebrew…** updates the manager and formula catalog after confirmation. Review the stable version, source tap, license, install location, and missing dependencies before confirming. The app page flags possible source builds and shows any setup instructions. **Direct Dependencies** and **Build Dependencies** list declared requirements separately. Download size is unavailable. The status bar follows installation stages reported by Homebrew.
- **Installed** shows apps with launchers, Flatpak apps, and recognized AppStream desktop components. **System Apps** focuses on Cutefish and system launchers. **All Packages** also lists installed dependencies, non-graphical Debian packages, and Homebrew formulae.
- Installed apps offer **Open**, **Clear Cache**, and **Remove…**. A pending update replaces **Check for Updates** with **Update**. Availability depends on the launcher, package manager, and storage locations. Choose **Show** to open a directory in the file manager.
- Close the app before using **Clear Cache**. Only a single verified Flatpak installation qualifies. Other package folders are view-only. Review the listed private cache and temporary folders and the estimated space you can reclaim. Confirming permanently deletes eligible files inside them. **Cancel** is the default.
- Choose **Remove** to review the package and which users will be affected. Koi Store keeps your files by default. **Cancel** is the default action.
- For an eligible Flatpak, **Deep cleanup** lets you move the displayed folder to Trash after the app has been removed. This includes saved files, profiles, settings, and cache. Only your account’s folder moves, even for a system installation. To undo the move, restore the folder from Trash before reopening the app. Space is reclaimed when you empty Trash.
- Close the app first. Cleanup is unavailable when Koi Store cannot verify that the folder is private, including when another installation or branch could use it. APT and Homebrew reviews show package or formula removal only. This also applies to installed .deb files. Package names cannot establish exclusive ownership of personal folders, so Koi Store skips data cleanup for these sources.
- **Update Preferences** offers manual checks (default), notifications, or automatic stable Flathub updates for the current account. If upgrading from a version with system-wide startup, open Koi once to migrate an existing opt-in. When enabled, the monitor starts at sign-in for your account and closing the window leaves it running. Switch to manual checks to stop background operation. Scheduled checks run every six hours. They read the local APT index and defer system notifications to Cutefish when available. Automatic updates require identical Flatpak metadata and pin the inspected revision. Review other changes manually.
- **Activity** shows the current task, pending operations, failures, and the last 100 results. Cancel a queued task, request cancellation during a supported Flatpak or PackageKit operation, or open a failed item to review it again. A queued local package keeps its staged copy until the operation finishes. Closing the window during a change leaves the task running. Reopen the store to follow progress. Ending the process clears detailed retry information. Filter by **Needs attention** to find failures and skipped cleanup. Operation history stays on this computer. After restarting, failures retain a recovery hint and a process exit code when available.
- **Updates** checks configured providers on request. The sidebar count groups launchers of the same Debian package and architecture. Choose **Update All…** to review the list. Select Flatpak apps with permission changes individually. **Select Eligible** skips them. When Koi cannot verify a comparison or confirm a dependency plan, refresh that source before continuing. Previously known updates may remain visible while a source is unavailable. Download estimates cover the chosen packages. APT can also update dependencies. Flatpak runtimes are listed separately. Completed operations remain applied if another item fails. A detail page checks the selected app's provider. Click an available update to review it before applying it.
- **Software Sources** lists configured APT repositories and manages Flatpak remotes. Choose a preferred source or add Flathub using the prefilled address. Review the installation scope before changing a source. Removing a remote never uses force. Add it back with the original address to restore availability.
- Open an AppStream link such as `appstream://org.kde.kate` to review a matching catalog entry.
- **Flatpak** uses your existing user and system remotes. Refresh the catalog on first use if a remote has no cached listing. When a stable Flathub app is visible, the store uses its app ID to fetch the icon and short description from Flathub. Cached icons and descriptions are available offline.
- **Debian & APT** uses the local APT index. Choose **Check for Updates** to refresh repository metadata.
- **Homebrew** detects a Linux installation in the standard prefix, your home directory, or the executable search path. The store does not install Homebrew automatically.
- Review local `.flatpak`, `.flatpakref`, or `.flatpakrepo` files with **Open Package**, drag and drop, or the file manager. Confirm the target installation and source URLs. The reviewed copy is checked again before Flatpak runs. A new source may supply future updates.
- Use **Open Package**, drag a local package into the window, or pass its path on the command line. Review the private copy’s metadata, dependencies, and SHA-256 checksum before choosing **Install**. Only install packages from a publisher you trust.

## Review updates

This example shows a Flatpak update selected and a Debian update deferred. Choose **Update Selected** to run only the checked items.

![Koi Store reviewing a sample Flatpak and Debian update](../screenshots/review-updates.png)

## Keyboard shortcuts

| Shortcut | Action |
| --- | --- |
| Ctrl+F | Focus search |
| Ctrl+O | Review a local package or source |
| Ctrl+J | Open Activity |
| F5 | Refresh the current catalog or check updates on the Updates page |
| Enter | Focus results from search or open the selected result |
| Escape | Return from details or clear search |
| Alt+Left | Go back |
| Alt+Right | Go forward |
