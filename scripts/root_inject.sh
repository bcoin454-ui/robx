#!/system/bin/sh
# Root launcher, module-free, stealth staging inside the Roblox data dir.
# Run from Termux:  su -c sh scripts/root_inject.sh
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"

LIB_SRC="$HERE/librobx.so"
[ -f "$LIB_SRC" ] || LIB_SRC="$HERE/build/android-arm64/librobx.so"
INJ_SRC="$HERE/robx-inject"
[ -f "$INJ_SRC" ] || INJ_SRC="$(find "$HERE/build/android-arm64" -name robx-inject -type f 2>/dev/null | head -1)"
BL_SRC="$HERE/blocklist.txt"
[ -f "$BL_SRC" ] || BL_SRC="$HERE/scripts/blocklist.txt"

[ -f "$LIB_SRC" ] || { echo "[!] librobx.so not found"; exit 1; }
[ -f "$INJ_SRC" ] || { echo "[!] robx-inject not found"; exit 1; }

PM="$(command -v pm 2>/dev/null || echo /system/bin/pm)"
PIDOF="$(command -v pidof 2>/dev/null || echo /system/bin/pidof)"
PKG="$("$PM" list packages 2>/dev/null | sed 's/^package://' | grep -i roblox | grep -i client | head -1)"
[ -n "$PKG" ] || PKG="$("$PM" list packages 2>/dev/null | sed 's/^package://' | grep -i roblox | head -1)"
[ -n "$PKG" ] || PKG="com.roblox.client"
DUMPSYS="$(command -v dumpsys 2>/dev/null || echo /system/bin/dumpsys)"
DATA="$("$DUMPSYS" package "$PKG" 2>/dev/null | sed -n 's/.*dataDir=\([^ ]*\).*/\1/p' | head -1)"
if [ -z "$DATA" ] || [ ! -d "$DATA" ]; then
    DATA=""
    for d in /data/user/*/"$PKG" /data/data/"$PKG"; do
        [ -d "$d" ] && DATA="$d" && break
    done
fi
APP="$DATA"
if [ -z "$APP" ] || [ ! -d "$APP" ]; then
    echo "[!] Roblox data dir not found for '$PKG'; probing:"
    ls -d /data/user/*/"$PKG" /data/data/"$PKG" 2>/dev/null
    "$PM" list packages 2>/dev/null | sed 's/^package://' | grep -i roblox
    exit 1
fi
echo "[*] target $PKG @ $APP"

APPUID="$(stat -c %u "$APP")"
IPC="$APP/robx"
mkdir -p "$IPC/queue" "$IPC/done"
R="$(cat /proc/sys/kernel/random/uuid 2>/dev/null | tr -d '-')"
LIB="$APP/robx_$R.so"
INJ="$APP/robx_i_$R"

cp -f "$LIB_SRC" "$LIB"
cp -f "$INJ_SRC" "$INJ"
[ -n "$BL_SRC" ] && [ -f "$BL_SRC" ] && cp -f "$BL_SRC" "$IPC/blocklist.txt"

chown "$APPUID:$APPUID" "$LIB" "$IPC/blocklist.txt" "$IPC" "$IPC/queue" "$IPC/done" 2>/dev/null || true
chmod 700 "$INJ"
chmod 600 "$LIB"
chmod 777 "$IPC" "$IPC/queue" "$IPC/done"
chmod 600 "$IPC/blocklist.txt" 2>/dev/null || true
restorecon "$LIB" "$IPC" 2>/dev/null || true
rm -f "$IPC/alive" "$IPC/exec.log"

if ! "$PIDOF" "$PKG" >/dev/null 2>&1; then
    echo "[*] starting $PKG"
    monkey -p "$PKG" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || true
    sleep 6
fi

PID="$("$PIDOF" "$PKG" | awk '{print $1}')"
[ -n "$PID" ] || { echo "[!] $PKG is not running"; exit 1; }

echo "[*] injecting into $PKG (pid $PID)"
"$INJ" "$PID" "$LIB"

# Footprint scrub: mapping persists, files do not.
rm -f "$LIB" "$INJ"
echo "[+] injected · staging scrubbed"
