#!/bin/sh
# Debian 13. Only pass locally built, trusted artifacts. Run as a desktop user.
set -eu
test "$(id -u)" != 0
if [ "$#" -lt 2 ] || [ "$#" -gt 3 ]; then
    echo "Usage: $0 candidate.deb flatpak-tests [previous.deb]" >&2
    exit 2
fi
candidate=$(realpath "$1")
flatpak=$(realpath "$2")
previous=$(realpath "${3:-$1}")
test -x "$flatpak"
for archive in "$candidate" "$previous"; do
    test "$(dpkg-deb -f "$archive" Package)" = koi-store
    dpkg-deb -f "$archive" Depends | grep -qw cutefish-toolkit
done
if [ "$#" = 3 ]; then
    dpkg --compare-versions "$(dpkg-deb -f "$previous" Version)" lt "$(dpkg-deb -f "$candidate" Version)"
fi

# No host session, network, home, package database or writable system mounts.
sandbox() {
    bwrap --unshare-all --die-with-parent --new-session --clearenv \
        --ro-bind /usr /usr --ro-bind /etc /etc --tmpfs /etc/apt \
        --symlink usr/bin /bin --symlink usr/sbin /sbin \
        --symlink usr/lib /lib --symlink usr/lib64 /lib64 \
        --proc /proc --dev /dev --tmpfs /tmp --tmpfs /var --tmpfs /run \
        --tmpfs /home --dir /home/tester --chdir /home/tester \
        --setenv PATH /usr/bin:/bin --setenv HOME /home/tester --setenv LANG C.UTF-8 \
        --ro-bind "$candidate" /candidate.deb "$@"
}

# Only the package CLI gets namespace uid 0. Seed dependency state from a read-only snapshot.
sandbox --uid 0 --gid 0 --ro-bind /var/lib/dpkg/status /snapshot \
    --ro-bind "$previous" /previous.deb -- /bin/sh -eu <<'APT'
mkdir -p /var/lib/dpkg/info /var/lib/apt/lists/partial /var/cache/apt/archives/partial \
    /var/log/apt /etc/apt/sources.list.d /etc/apt/apt.conf.d /etc/apt/preferences.d /var/tmp
awk -v RS='' -v ORS='\n\n' '$2 != "koi-store"' /snapshot >/var/lib/dpkg/status
dpkg-query -W -f='${binary:Package}\n' | while read -r package; do
    : >"/var/lib/dpkg/info/$package.list"
done
mkdir -p /tmp/image/var/lib
mv /var/lib/dpkg /tmp/image/var/lib/
apt_private() {
    apt-get -y -o Dir::State::status=/tmp/image/var/lib/dpkg/status \
        -o DPkg::Options::=--root=/tmp/image -o APT::Sandbox::User=root \
        "$@" >/tmp/apt.log 2>&1 || { tail -30 /tmp/apt.log; exit 1; }
}
install_archive() {
    apt_private install "$1"
    expected=$(dpkg-deb -f "$1" Version)
    test "$(dpkg-query --root=/tmp/image -W -f='${Status} ${Version}' koi-store)" = "install ok installed $expected"
    test -x /tmp/image/usr/bin/koi-store
    (cd /tmp/image && md5sum --quiet -c var/lib/dpkg/info/koi-store.md5sums)
    echo "APT installed and verified $expected"
}
if ! cmp -s /previous.deb /candidate.deb; then install_archive /previous.deb; fi
install_archive /candidate.deb
apt_private remove koi-store
test ! -e /tmp/image/usr/bin/koi-store
test ! -e /tmp/image/usr/share/applications/org.koi.Store.desktop
echo "APT removal passed"
APT

# Omit portal activation files. The isolated session has no document portal or FUSE device.
sandbox --tmpfs /usr/share/dbus-1/services --ro-bind "$flatpak" /flatpak-tests --dir /run/tester \
    --setenv XDG_RUNTIME_DIR /run/tester --setenv USER "$(id -un)" \
    -- dbus-run-session -- /bin/sh -eu <<'DESKTOP'
test "$(id -u)" != 0
chmod 700 "$XDG_RUNTIME_DIR"
mkdir -p /var/tmp
export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"
export WAYLAND_DISPLAY=koi-test XDG_CURRENT_DESKTOP=Cutefish QT_QPA_PLATFORM=wayland
dpkg-deb -x /candidate.deb /tmp/image
store=/tmp/image/usr/bin/koi-store
cutefish-compositor --no-drm --headless-outputs 1 --socket "$WAYLAND_DISPLAY" >/tmp/compositor.log 2>&1 &
compositor=$!
for attempt in $(seq 1 100); do
    if test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"; then break; fi
    sleep 0.1
done
test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" || { tail -25 /tmp/compositor.log; exit 1; }
WAYLAND_DEBUG=client "$store" >/tmp/store.log 2>&1 &
app=$!
for attempt in $(seq 1 150); do
    if grep -q 'wl_surface.*attach(.*wl_buffer' /tmp/store.log; then break; fi
    if ! kill -0 "$app" 2>/dev/null; then break; fi
    sleep 0.1
done
grep -q 'xdg_toplevel.*set_title' /tmp/store.log &&
    grep -q 'wl_surface.*attach(.*wl_buffer' /tmp/store.log ||
    { tail -30 /tmp/store.log; exit 1; }
gdbus wait --session --timeout 5 org.koi.Store
timeout 6 "$store" -- appstream://org.example.Fixture
kill -0 "$app" "$compositor"
echo "Cutefish Wayland window and second launch passed"
kill "$app"
wait "$app" 2>/dev/null || true
timeout 90 /flatpak-tests
kill -0 "$compositor"
echo "Flatpak lifecycle passed"
DESKTOP

# Optional offline Homebrew check. Copy the manager without the developer's taps.
test -n "${KOI_BREW_REPOSITORY:-}" || exit 0
repo=$(realpath "$KOI_BREW_REPOSITORY")
helper=$(dirname "$flatpak")/homebrew-tests
test -x "$repo/bin/brew" && test -x "$helper" || { echo "Missing Homebrew or homebrew-tests" >&2; exit 1; }
compiler=$(realpath "${KOI_TEST_GCC:-/usr/bin/gcc}")
sandbox --ro-bind "$repo" /brew-source --ro-bind "$helper" /koi-offline \
    --ro-bind "$compiler" /tools/gcc --setenv USER "$(id -un)" -- /bin/sh -eu <<'BREW'
# Homebrew resolves the account's passwd entry as well as HOME.
account=$(getent passwd "$(id -u)" | cut -d: -f6)
case "$account" in
    /home/tester) ;;
    /home/*) ln -s "$HOME" "$account" ;;
    *) exit 2 ;;
esac
mkdir -p "$HOME/.linuxbrew/bin" "$HOME/.linuxbrew/Homebrew" /var/tmp
tar -C /brew-source --exclude=./Library/Taps -cf /tmp/manager.tar .
tar -C "$HOME/.linuxbrew/Homebrew" -xf /tmp/manager.tar
ln -s ../Homebrew/bin/brew "$HOME/.linuxbrew/bin/brew"
ln -s /tools/gcc "$HOME/.linuxbrew/bin/gcc"
export PATH="$HOME/.linuxbrew/bin:$PATH"
export HOMEBREW_NO_AUTO_UPDATE=1 HOMEBREW_NO_ANALYTICS=1 HOMEBREW_NO_ENV_HINTS=1
export HOMEBREW_NO_INSTALL_FROM_API=1 HOMEBREW_NO_INSTALL_CLEANUP=1 HOMEBREW_NO_BOOTSNAP=1
export HOMEBREW_NO_GITHUB_API=1
tap="$HOME/.linuxbrew/Homebrew/Library/Taps/homebrew/homebrew-core"
mkdir -p "$tap/Formula"
git init -q "$tap"
for version in 1.0 2.0; do
    folder=koi-check-$version
    mkdir "$folder"
    printf '#!/bin/sh\necho "%s"\n' "$version" > "$folder/koi-check"
    chmod 755 "$folder/koi-check"
    tar czf "/tmp/$folder.tar.gz" "$folder"
    digest=$(sha256sum "/tmp/$folder.tar.gz" | cut -d' ' -f1)
    cat >"$tap/Formula/koi-check.rb" <<FORMULA
class KoiCheck < Formula
  desc "Check local upgrades"
  homepage "https://example.org/"
  url "file:///tmp/$folder.tar.gz"
  sha256 "$digest"
  license "MIT"
  def install
    bin.install "koi-check"
  end
end
FORMULA
    git -C "$tap" add Formula
    git -C "$tap" -c user.name=Tester -c user.email=test@example.org commit -qm "Version $version"
    /koi-offline "$version"
    brew list --versions koi-check
    test "$(koi-check)" = "$version"
done
/koi-offline remove
test ! -e "$HOME/.linuxbrew/bin/koi-check"
echo "Homebrew lifecycle passed"
BREW
