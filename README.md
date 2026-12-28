# Koi Store

Koi Store is an independent software store for the [Cutefish desktop](https://cutefish.org/) on Debian 13. Find an app once, compare its Flatpak and Debian versions, and choose where to install it. You can also manage Linux Homebrew formulae from the same window.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="screenshots/discover-dark.png">
  <img src="screenshots/discover-light.png" alt="Koi Store Discover showing collections and suggestions from the local catalog" width="960">
</picture>

[Light theme](screenshots/discover-light.png) · [Dark theme](screenshots/discover-dark.png) · [User guide](docs/user-guide.md) · [Changelog](CHANGELOG.md)

The screenshots and [verification log](docs/verification.md) describe the development branch. The published download below follows its own release notes.

## Install on Cutefish

Download the [Debian package and SHA256SUMS](https://github.com/BluestYellow/koi-store/releases/tag/v0.18.0) into the same folder. The prebuilt package targets Debian 13 on amd64 and requires Cutefish Toolkit. Run these commands in the download folder. APT installs the package only if the checksum matches.

```sh
sha256sum -c SHA256SUMS && sudo apt install ./koi-store_0.18.0-1_amd64.deb
```

Open **Koi Store** from the launcher or run `koi-store` as your regular user.

APT installs Flatpak with Koi Store. To add Flathub for your account, open **Software Sources → Set Up Flatpak** and choose **Add Flathub…**. To install Homebrew without opening a terminal, choose **Software Sources → Set Up Homebrew → Install Homebrew…** and review any required Debian packages. Both sources are optional. See [Set up software sources](docs/user-guide.md#set-up-software-sources).

## Review changes before installing

Koi shows which Flatpak runtime an app needs and which dependencies APT plans to install or update. You can inspect Flatpak permissions, compare installation scopes, and [select individual updates](screenshots/review-updates.png).

| Flatpak download and runtime | Debian package changes |
| --- | --- |
| ![Estimated Flatpak download including the GNOME runtime](screenshots/flatpak-review.png) | ![APT review listing additional packages and an update](screenshots/debian-review.png) |

These examples use simulated transactions. Actual sizes depend on your system.

## Dependencies

Koi uses C++20, Qt 6.8 or newer, AppStream, APT, PackageKit, and Flatpak 1.14 or newer. On Debian 13, install the build and test dependencies with APT.

```sh
sudo apt install git g++ cmake ninja-build pkg-config qt6-base-dev qt6-svg-plugins \
    libappstream-dev libapt-pkg-dev libpackagekit-glib2-dev libflatpak-dev \
    packagekit flatpak libglib2.0-bin dbus-daemon appstream desktop-file-utils gzip dpkg-dev
```

For the interface shown above, install [Cutefish Toolkit](https://github.com/cutefishos/cutefish-toolkit) before configuring CMake. On a Cutefish system with its package sources enabled, the following packages also enable translucent menus on Wayland.

```sh
sudo apt install cutefish-toolkit qt6-base-private-dev libwayland-dev libwayland-bin libxkbcommon-dev
```

CMake reports `Using native Cutefish window controls` and `Using Cutefish Wayland popup glass` when both integrations are available. Other builds can use standard Qt widgets. Homebrew is optional.

## Build and run

```sh
git clone https://github.com/BluestYellow/koi-store.git
cd koi-store
cmake --preset release
cmake --build --preset release
ctest --preset release
./build/release/koi-store
```

Run Koi as your regular desktop user. The desktop authorization agent handles operations that need administrator access. Koi uses your configured package sources.

### Build a Debian package

To add Koi to your launcher, build and install a local package from the project directory. The example uses an amd64 build.

```sh
cpack --config build/release/CPackConfig.cmake -G DEB -B build/packages
cd build/packages
sha256sum *.deb > SHA256SUMS
sha256sum -c SHA256SUMS
sudo apt install ./koi-store_0.18.0-1_amd64.deb
```

## Feedback and contributions

Developed by [bluex](https://github.com/BluestYellow). [Open a Koi Store issue](https://github.com/BluestYellow/koi-store/issues/new/choose) with steps to reproduce the problem and the details from **About → Copy Details**. Remove private paths from logs and screenshots.

See the [contribution guide](CONTRIBUTING.md) and [architecture and test notes](docs/architecture.md). Koi is a community project. Changes to the Cutefish desktop itself follow the [upstream contribution guide](https://cutefish.org/docs/contributing/).

### Development note

I used Codex to assist in the development of Koi Store.

## License

Koi Store is licensed under the [BSD 3-Clause License](LICENSE). The new [AppStream metadata](packaging/org.koi.Store.metainfo.xml) uses CC0-1.0. The bundled [Cutefish surface blur protocol](src/protocols/cutefish-surface-blur-v1.xml) retains its [BSD 3-Clause license](src/protocols/LICENSE.cutefish-toolkit).
