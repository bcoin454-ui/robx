#!/system/bin/sh
# Root launcher, module-free, stealth staging. Run from Termux:
#   su -c sh scripts/root_inject.sh
set -e

PKG="com.roblox.client"
STAGE="/data/local/tmp/robx"
HERE="$(cd "$(dirname "$0")" && pwd)"

LIB_SRC="$HERE/librobx.so"
[ -f "$LIB_SRC" ] || LIB_SRC="$HERE/build/android-arm64/librobx.so"
INJ_SRC="$HERE/robx-inject"
[ -f "$INJ_SRC" ] || INJ_SRC="$(find "$HERE/build/android-arm64" -name robx-inject -type f 2>/dev/null | head -1)"
BL_SRC="$HERE/blocklist.txt"
[ -f "$BL_SRC" ] || BL_SRC="$HERE/scripts/blocklist.txt"

[ -f "$LIB_SRC" ] || { echo "[!] librobx.so not found"; exit 1; }
[ -f "$INJ_SRC" ] || { echo "[!] robx-inject not found"; exit 1; }

mkdir -p "$STAGE/queue" "$STAGE/done"
chmod 777 "$STAGE" "$STAGE/queue" "$STAGE/done"
rm -f "$STAGE/alive" "$STAGE/exec.log"

R="$(cat /proc/sys/kernel/random/uuid 2>/dev/null | tr -d '-')"
LIB="$STAGE/.l$R"
INJ="$STAGE/.i$R"

cp -f "$LIB_SRC" "$LIB"
cp -f "$INJ_SRC" "$INJ"
[ -n "$BL_SRC" ] && [ -f "$BL_SRC" ] && cp -f "$BL_SRC" "$STAGE/blocklist.txt"
chmod 755 "$INJ"
chmod 644 "$LIB"
chcon u:object_r:apk_data_file:s0 "$LIB" 2>/dev/null || true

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
