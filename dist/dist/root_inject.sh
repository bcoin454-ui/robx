#!/system/bin/sh
# Root launcher: no Magisk module, no repackaged APK.
# Run from Termux as:  su -c sh scripts/root_inject.sh
set -e

PKG="com.roblox.client"
STAGE="/data/local/tmp/robx"
HERE="$(cd "$(dirname "$0")" && pwd)"

mkdir -p "$STAGE"

# Locate the library next to this script first, then a local build tree.
LIB="$HERE/librobx.so"
[ -f "$LIB" ] || LIB="$HERE/build/android-arm64/librobx.so"
INJ="$HERE/robx-inject"
[ -f "$INJ" ] || INJ="$(find "$HERE/build/android-arm64" -name robx-inject -type f 2>/dev/null | head -1)"

[ -f "$LIB" ] || { echo "[!] librobx.so not found next to this script"; exit 1; }
[ -f "$INJ" ] || { echo "[!] robx-inject not found next to this script"; exit 1; }

# Make sure both are executable/loadable from a path the app can map.
cp -f "$LIB" "$STAGE/librobx.so"
cp -f "$INJ" "$STAGE/robx-inject"
chmod 755 "$STAGE/robx-inject"
chmod 644 "$STAGE/librobx.so"
chcon u:object_r:apk_data_file:s0 "$STAGE/librobx.so" 2>/dev/null || true

# Start Roblox if it is not already up; it must be running to attach.
if ! pidof "$PKG" >/dev/null 2>&1; then
    echo "[*] starting $PKG"
    monkey -p "$PKG" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || \
        am start -n "$PKG/com.roblox.client.startup.ActivitySplash" >/dev/null 2>&1 || true
    sleep 6
fi

PID="$(pidof "$PKG" | awk '{print $1}')"
[ -n "$PID" ] || { echo "[!] $PKG is not running"; exit 1; }

echo "[*] injecting into $PKG (pid $PID)"
"$STAGE/robx-inject" "$PID" "$STAGE/librobx.so"
