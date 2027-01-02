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
recommends=$(dpkg-deb -f "$deb" Recommends)
if test "$native" = 1; then
    echo "$recommends" | grep -Fwq cutefish-qt-plugins
    echo "$recommends" | grep -Fwq cutefish-icon-theme
elif echo "$recommends" | grep -qi cutefish; then
    echo "Generic builds must not recommend Cutefish packages" >&2
    exit 1
else
    dpkg-deb -f "$deb" Description | grep -Fq "experimental Qt build"
fi
if echo "$deps" | grep -Eq '(^|, *)(coreutils|dpkg)(,|$)'; then
    echo "Redundant essential dependency" >&2
    exit 1
fi
for dependency in bubblewrap squashfs-tools libqt6widgets6 libflatpak0 packagekit libglib2.0-bin; do
    echo "$deps" | grep -Fwq "$dependency"
done
if ! echo "$deps" | tr ',' '\n' | awk '$1 == "libstdc++6" { count++ } END { exit count != 1 }'; then
    echo "Expected exactly one libstdc++6 dependency" >&2
    exit 1
fi
if test "$native" = 1; then
    echo "$deps" | grep -Fwq cutefish-toolkit
elif echo "$deps" | grep -Fwq cutefish-toolkit; then
    exit 1
fi
if dpkg-deb -c "$deb" | grep -E '^d' | grep -v '^drwxr-xr-x '; then
    echo "Unexpected directory permissions" >&2
    exit 1
fi
dpkg-deb -x "$deb" "$root/image"
cd "$root/image"
test ! -e etc/xdg/autostart
test "$(find . -type f -perm /111)" = ./usr/bin/koi-store
case $(readelf -d usr/bin/koi-store) in
    *libcurl-gnutls.so.4*) curl_package=libcurl3t64-gnutls ;;
    *libcurl.so.4*) curl_package=libcurl4t64 ;;
    *) echo "Missing libcurl shared library" >&2; exit 1 ;;
esac
curl_deps=$(echo "$deps" | tr ',' '\n' | awk '$1 ~ /^libcurl/ { print $1 }' | sort -u)
if test "$curl_deps" != "$curl_package"; then
    echo "Expected only $curl_package for AppImage downloads" >&2
    exit 1
fi
test -s usr/share/applications/org.koi.Store.desktop
grep -q "application/vnd.appimage;" usr/share/applications/org.koi.Store.desktop
if echo "$deps" | grep -Eq "(^|, *)(fuse|fuse3|libfuse2t64)(,| |$)"; then exit 1; fi
test -s usr/share/metainfo/org.koi.Store.metainfo.xml
test ! -e usr/share/icons/Cutefish/apps/scalable/org.koi.Store.svg
test -s usr/share/icons/hicolor/scalable/apps/org.koi.Store.svg
if grep -q "url(#tile)" usr/share/icons/hicolor/scalable/apps/org.koi.Store.svg; then exit 1; fi
test -s usr/share/doc/koi-store/copyright
gzip -t usr/share/man/man1/koi-store.1.gz usr/share/doc/koi-store/changelog*.gz
gzip -cd usr/share/doc/koi-store/changelog.Debian.gz | grep -Fq "koi-store ($version-1)"
gzip -cd usr/share/doc/koi-store/changelog.Debian.gz | grep -Fq "koi-store (0.25.0-1)" || {
    echo "Missing previous Debian package entry" >&2
    exit 1
}
release="https://github.com/BluestYellow/koi-store/releases/tag/v$version"
gzip -cd usr/share/doc/koi-store/changelog.gz | grep -Fq "## [$version]($release) - " || {
    echo "Missing release entry for $version in the packaged changelog" >&2
    exit 1
}
grep -Fq "<url>$release</url>" usr/share/metainfo/org.koi.Store.metainfo.xml || {
    echo "Missing AppStream release link for $version" >&2
    exit 1
}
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
