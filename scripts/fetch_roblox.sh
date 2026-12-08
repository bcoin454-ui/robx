#!/usr/bin/env bash
# Download the current Roblox Android APK, extract the arm64 engine, and write
# roblox/version.json describing exactly what we are targeting.
set -euo pipefail
cd "$(dirname "$0")/.."

OUT="roblox"
mkdir -p "$OUT"
APK="$OUT/roblox.apk"
LIB="$OUT/libroblox.so"

URL="${ROBLOX_APK_URL:-https://d.apkpure.com/b/APK/com.roblox.client?version=latest}"

echo "[*] downloading Roblox APK"
curl -sL --max-time 600 \
    -H 'User-Agent: Mozilla/5.0 (Linux; Android 13)' \
    "$URL" -o "$APK" -w '    http=%{http_code} size=%{size_download}\n'

[ -s "$APK" ] || { echo "[!] empty APK"; exit 1; }

echo "[*] extracting lib/arm64-v8a/libroblox.so"
unzip -o -j "$APK" 'lib/arm64-v8a/libroblox.so' -d "$OUT" >/dev/null
[ -s "$LIB" ] || { echo "[!] libroblox.so missing in APK"; exit 1; }

AAPT="$(command -v aapt 2>/dev/null || true)"
if [ -z "$AAPT" ]; then
    ROOT="${ANDROID_SDK_ROOT:-$ANDROID_HOME}"
    AAPT="$(ls -d "$ROOT"/build-tools/*/aapt 2>/dev/null | sort -V | tail -1)"
fi

VER=""
if [ -n "$AAPT" ] && [ -x "$AAPT" ]; then
    VER="$("$AAPT" dump badging "$APK" 2>/dev/null | sed -n "s/^package: name='com.roblox.client' versionCode='[0-9]*' versionName='\([^']*\)'.*/\1/p" | head -1)"
fi
[ -n "$VER" ] || VER="${ROBLOX_VERSION:-unknown}"

python3 scripts/make_manifest.py "$LIB" "$APK" "$VER" > "$OUT/version.json"
cat "$OUT/version.json"
