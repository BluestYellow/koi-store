# Koi Store

[![Version 0.27.0](https://img.shields.io/badge/version-0.27.0-2878C8?style=flat-square)](https://github.com/BluestYellow/koi-store/releases/tag/v0.27.0)
[![License BSD-3-Clause](https://img.shields.io/badge/license-BSD--3--Clause-238636?style=flat-square)](LICENSE)
[![Platform Cutefish on Debian 13](https://img.shields.io/badge/platform-Cutefish%20on%20Debian%2013-008A95?style=flat-square)](#install-on-cutefish)
![Vibe Coded with Codex](https://img.shields.io/badge/Vibe%20Coded%20with-Codex-7952B3?style=flat-square)

Koi Store is an independent software store for the [Cutefish desktop](https://cutefish.org/) on Debian 13. Compare Flatpak and Debian versions of an app, review permissions and dependencies, and choose what to install or update. You can also manage Homebrew formulae and local x86-64 Type 2 AppImages on Linux.

**[Download 0.27.0](https://github.com/BluestYellow/koi-store/releases/tag/v0.27.0)** · [Install on Cutefish](#install-on-cutefish) · [Build from source](#build-and-run)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="screenshots/discover-dark.png">
  <img src="screenshots/discover-light.png" alt="Koi Store Discover showing collections and suggestions from the local catalog" width="960">
</picture>

[Light theme](screenshots/discover-light.png) · [Dark theme](screenshots/discover-dark.png) · [User guide](docs/user-guide.md) · [Changelog](CHANGELOG.md)

## Install on Cutefish

Choose one **Debian 13 amd64** package from the [release page](https://github.com/BluestYellow/koi-store/releases/tag/v0.27.0). Download it and `SHA256SUMS` into an empty folder. Both builds install as `koi-store` and replace each other.

- **Cutefish** — `koi-store_0.27.0-1_amd64.deb` requires Cutefish Toolkit and includes native controls and Wayland popup effects.
- **Experimental Qt** — `koi-store-generic-experimental_0.27.0-1_amd64.deb` uses standard Qt controls without Cutefish dependencies. GNOME 48 compatibility has not been verified. Please report your distribution, desktop version and session type in [issue #3](https://github.com/BluestYellow/koi-store/issues/3).

In the download folder, verify the checksum. Continue only if your chosen package is listed as `OK`.

```sh
sha256sum --ignore-missing -c SHA256SUMS
```

Install the package you verified. To switch builds at the same version, add `--reinstall` after `install`.

- **Cutefish** — `sudo apt install ./koi-store_0.27.0-1_amd64.deb`
- **Experimental Qt** — `sudo apt install ./koi-store-generic-experimental_0.27.0-1_amd64.deb`

Open **Koi Store** from the launcher or run `koi-store` as your regular user. APT installs Flatpak with Koi Store. [Flathub and Homebrew](docs/user-guide.md#set-up-software-sources) are optional.

## What's new in 0.27.0

- **[AppImages](docs/user-guide.md#local-appimages)** — Review a local file with **Open Package**, install it, choose trusted update sources, and roll back to the previous copy.
- **Updates** — See results as each source responds. Koi reuses successful checks for 15 minutes.
- **Activity** — Follow the queue, filter the history, and review failed operations before retrying them. Press **Ctrl+J** to open Activity.
- **Desktop support** — This release fixes native compilation with Qt 6.10 and adds an experimental Debian package for desktops without Cutefish Toolkit.

## Review changes before installing

Opening **Updates** checks installed software using the local APT index and enabled sources. Use the refresh button or **F5** to include a repository refresh. The gear opens **Update Preferences**. Background checks remain optional.

Koi shows which Flatpak runtime an app needs and which dependencies APT plans to install or update. You can inspect Flatpak permissions, compare installation scopes, and [select individual updates](screenshots/review-updates.png).

| Flatpak download and runtime | Debian package changes |
| --- | --- |
| ![Estimated Flatpak download including the GNOME runtime](screenshots/flatpak-review.png) | ![APT review listing additional packages and an update](screenshots/debian-review.png) |

These examples use simulated transactions. Actual sizes depend on your system.

## Dependencies

Building from source requires CMake 3.22+, a C++20 compiler, Qt 6.8+, AppStream 1.0+, APT, PackageKit 1.3+, libcurl 7.85+, and Flatpak 1.14+. On Debian 13, install the build and test dependencies with APT.

```sh
sudo apt install git g++ cmake ninja-build pkg-config qt6-base-dev qt6-svg-plugins \
    libappstream-dev libapt-pkg-dev libpackagekit-glib2-dev libflatpak-dev libcurl4-openssl-dev \
    packagekit flatpak libglib2.0-bin dbus-daemon fonts-dejavu-core appstream desktop-file-utils gzip dpkg-dev bubblewrap squashfs-tools
```

For the interface shown above, install [Cutefish Toolkit](https://github.com/cutefishos/cutefish-toolkit) before configuring CMake. On a Cutefish system with its package sources enabled, the following packages also enable translucent menus on Wayland.

```sh
sudo apt install cutefish-toolkit qt6-base-private-dev libwayland-dev libwayland-bin libxkbcommon-dev
```

CMake reports `Using native Cutefish window controls` and `Using Cutefish Wayland popup glass` when both integrations are available. Other builds can use standard Qt widgets. Homebrew is optional.

## Build and run

Cloning the repository checks out `main`. To build the revision you already have, start with `cmake --preset release` in the project directory. Run these commands as your regular user.

```sh
git clone https://github.com/BluestYellow/koi-store.git
cd koi-store
cmake --preset release
cmake --build --preset release
ctest --preset release
./build/release/koi-store
```

Koi uses your configured package sources. The desktop authorization agent handles operations that need administrator access. For separate native Cutefish and Qt fallback builds, see the [verification guide](docs/verification.md#how-to-reproduce-the-checks).

### Build a Debian package

After building and testing 0.27.0 on amd64, run the following from the project directory to add Koi to your launcher.

```sh
cpack --config build/release/CPackConfig.cmake -G DEB -B build/packages && \
    sudo apt install ./build/packages/koi-store_0.27.0-1_amd64.deb
```

## Feedback and contributions

Developed by [bluex](https://github.com/BluestYellow). [Open a Koi Store issue](https://github.com/BluestYellow/koi-store/issues/new/choose) with steps to reproduce the problem and the details from **About → Copy Details**. Remove private paths from logs and screenshots.

See the [contribution guide](CONTRIBUTING.md) and [architecture and test notes](docs/architecture.md). Koi is a community project. Changes to the Cutefish desktop itself follow the [upstream contribution guide](https://cutefish.org/docs/contributing/).

## License

Koi Store is licensed under the [BSD 3-Clause License](LICENSE). The [AppStream metadata](packaging/org.koi.Store.metainfo.xml) uses CC0-1.0. The bundled [Cutefish surface blur protocol](src/protocols/cutefish-surface-blur-v1.xml) retains its [BSD 3-Clause license](src/protocols/LICENSE.cutefish-toolkit).
