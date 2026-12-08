#!/usr/bin/env python3
"""Build roblox/version.json from a downloaded APK + extracted engine."""
import hashlib
import json
import os
import subprocess
import sys
import time


def sha256(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def build_id(path: str) -> str:
    try:
        out = subprocess.check_output(["readelf", "-n", path],
                                      stderr=subprocess.DEVNULL,
                                      text=True)
    except Exception:
        return ""
    for line in out.splitlines():
        if "Build ID:" in line:
            return line.split("Build ID:")[1].strip()
    return ""


def main() -> None:
    lib, apk, version = sys.argv[1], sys.argv[2], sys.argv[3]
    manifest = {
        "version": version,
        "generated": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "apk": {
            "size": os.path.getsize(apk),
            "sha256": sha256(apk),
        },
        "engine": {
            "abi": "arm64-v8a",
            "size": os.path.getsize(lib),
            "sha256": sha256(lib),
            "buildId": build_id(lib),
        },
    }
    json.dump(manifest, sys.stdout, indent=2)
    sys.stdout.write("\n")


if __name__ == "__main__":
    main()
