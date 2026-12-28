#!/bin/sh
# Run with a private session bus. No package operation is requested.
set -eu
store=$1
home=$(mktemp -d "$PWD/activation.XXXXXXXX")
pid=
cleanup() {
    if test -n "$pid"; then
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    fi
    rm -rf -- "$home"
}
trap cleanup EXIT
export HOME="$home" XDG_CONFIG_HOME="$home/config" XDG_CACHE_HOME="$home/cache"
export XDG_RUNTIME_DIR="$home/run" XDG_DATA_HOME="$home/data"
export FLATPAK_USER_DIR="$home/user" FLATPAK_SYSTEM_DIR="$home/system" FLATPAK_CONFIG_DIR="$home/etc"
export QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME=
mkdir -m 700 -p "$XDG_CONFIG_HOME/Koi" "$XDG_RUNTIME_DIR" "$XDG_CACHE_HOME/Koi/koi-store"
printf '%s\n' '{"org.example.Fixture":{"star1":0,"star2":0,"star3":0,"star4":1,"star5":0,"total":1}}' > "$XDG_CACHE_HOME/Koi/koi-store/ratings.json"
# Track actual provider calls without using desktop repositories.
mkdir "$home/bin"
cat >"$home/bin/flatpak" <<'PROVIDER'
#!/bin/sh
echo "$*" >>"$HOME/flatpak.log"
case "$1" in
    list|remotes|remote-ls) exit 0 ;;
    *) exit 1 ;;
esac
PROVIDER
chmod +x "$home/bin/flatpak"
export PATH="$home/bin:$PATH"
timeout 4 "$store" --background
startup="$XDG_CONFIG_HOME/autostart/org.koi.Store.Monitor.desktop"
test ! -e "$startup"
printf '[privacy]\nonlineExtras=false\n[updates]\nmode=1\n' > "$XDG_CONFIG_HOME/Koi/koi-store.conf"
"$store" --background &
pid=$!
gdbus wait --session --timeout 5 org.koi.Store
# The bus name is acquired before the window finishes constructing its adaptor.
for attempt in $(seq 1 40); do
    api=$(gdbus introspect --session --dest org.koi.Store --object-path /org/koi/Store 2>/dev/null || true)
    if echo "$api" | grep -qF 'activateStore('; then break; fi
    sleep 0.1
done
echo "$api" | grep -F 'activateStore('
if echo "$api" | grep -E '(close|deleteLater|hide)\('; then exit 1; fi
grep -Fxq "Exec=koi-store --background" "$startup"
# An idle monitor waits for the scheduled check. Even then it only needs
# installed references and update rows. Opening the window enables browsing.
sleep 2
test ! -f "$home/flatpak.log" || { echo "Idle monitor loaded the catalog"; exit 1; }
for attempt in $(seq 1 220); do
    if grep -qs -- '--updates' "$home/flatpak.log"; then break; fi
    sleep 0.1
done
grep -q -- '--updates' "$home/flatpak.log"
if grep -F 'remote-ls' "$home/flatpak.log" | grep -v -- '--updates'; then exit 1; fi
timeout 4 "$store" -- appstream://org.example.Fixture
for attempt in $(seq 1 80); do
    if grep -q -- '--cached' "$home/flatpak.log"; then break; fi
    sleep 0.1
done
grep -q -- '--cached' "$home/flatpak.log"
kill -0 "$pid"
