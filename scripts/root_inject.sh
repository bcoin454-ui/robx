#!/system/bin/sh
# Root launcher, module-free, stealth staging inside the Roblox data dir.
# Run from Termux:  su -c sh scripts/root_inject.sh
set -e

PKG="com.roblox.client"
HERE="$(cd "$(dirname "$0")" && pwd)"

LIB_SRC="$HERE/librobx.so"
[ -f "$LIB_SRC" ] || LIB_SRC="$HERE/build/android-arm64/librobx.so"
INJ_SRC="$HERE/robx-inject"
[ -f "$INJ_SRC" ] || INJ_SRC="$(find "$HERE/build/android-arm64" -name robx-inject -type f 2>/dev/null | head -1)"
BL_SRC="$HERE/blocklist.txt"
[ -f "$BL_SRC" ] || BL_SRC="$HERE/scripts/blocklist.txt"

[ -f "$LIB_SRC" ] || { echo "[!] librobx.so not found"; exit 1; }
[ -f "$INJ_SRC" ] || { echo "[!] robx-inject not found"; exit 1; }

APP="/data/user/0/$PKG"
[ -d "$APP" ] || APP="/data/data/$PKG"
[ -d "$APP" ] || { echo "[!] $PKG data dir not found (is it installed?)"; exit 1; }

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

if ! pidof "$PKG" >/dev/null 2>&1; then
    echo "[*] starting $PKG"
    monkey -p "$PKG" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || true
    sleep 6
fi

PID="$(pidof "$PKG" | awk '{print $1}')"
[ -n "$PID" ] || { echo "[!] $PKG is not running"; exit 1; }

echo "[*] injecting into $PKG (pid $PID)"
"$INJ" "$PID" "$LIB"

# Footprint scrub: mapping persists, files do not.
rm -f "$LIB" "$INJ"
echo "[+] injected · staging scrubbed"
