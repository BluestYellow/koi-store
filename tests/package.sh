#!/bin/sh
# Build and exercise a disposable Debian package without installing it.
set -eu
cpack=$1
config=$2
version=$3
native=$4
test "$(id -u)" != 0
root=$(mktemp -d "$PWD/package-test.XXXXXXXX")
trap 'rm -rf -- "$root"' EXIT
"$cpack" --config "$config" -G DEB -B "$root"
set -- "$root"/koi-store_*.deb
test "$#" = 1 && test -f "$1" || exit 1
deb=$1
test "$(dpkg-deb -f "$deb" Package)" = koi-store
test "$(dpkg-deb -f "$deb" Version)" = "$version-1"
test "$(dpkg-deb -f "$deb" Homepage)" = https://github.com/BluestYellow/koi-store
deps=$(dpkg-deb -f "$deb" Depends)
for dependency in libqt6widgets6 libflatpak0 packagekit coreutils; do
    echo "$deps" | grep -Fwq "$dependency"
done
if test "$native" = 1; then
    echo "$deps" | grep -Fwq cutefish-toolkit
elif echo "$deps" | grep -Fwq cutefish-toolkit; then
    exit 1
fi
dpkg-deb -x "$deb" "$root/image"
cd "$root/image"
test ! -e etc/xdg/autostart
test "$(find . -type f -perm /111)" = ./usr/bin/koi-store
test -s usr/share/applications/org.koi.Store.desktop
test -s usr/share/metainfo/org.koi.Store.metainfo.xml
test -s usr/share/icons/Cutefish/apps/scalable/org.koi.Store.svg
test -s usr/share/icons/hicolor/scalable/apps/org.koi.Store.svg
test -s usr/share/doc/koi-store/copyright
gzip -t usr/share/man/man1/koi-store.1.gz usr/share/doc/koi-store/changelog*.gz
gzip -cd usr/share/doc/koi-store/changelog.Debian.gz | grep -Fq "koi-store ($version-1)"
gzip -cd usr/share/doc/koi-store/changelog.gz | grep -Fq "## [$version]"
if grep -aEq 'Launch fixture|smoke-test|org.example.EditorFixture' usr/bin/koi-store; then
    echo "Test-only strings in the packaged program" >&2
    exit 1
fi
export HOME="$root/home" QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=
export XDG_CONFIG_HOME="$HOME/config" XDG_DATA_HOME="$HOME/data" XDG_CACHE_HOME="$HOME/cache"
mkdir -p "$XDG_CONFIG_HOME"
test "$(./usr/bin/koi-store --version)" = "koi-store $version"
timeout 5 ./usr/bin/koi-store --background
test ! -e "$XDG_CONFIG_HOME/autostart/org.koi.Store.Monitor.desktop"
if timeout 5 ./usr/bin/koi-store --smoke-test >"$root/output" 2>&1; then
    exit 1
else
    test "$?" = 1
    grep -Fq 'smoke-test' "$root/output"
fi
