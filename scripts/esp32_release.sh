#!/usr/bin/env bash
# Makes an ESP32 release from a clean checkout, in a folder of its own:
#   PSIPro-qtpys3-<commit>.bin        for updates over the mesh
#   PSIPro-qtpys3-<commit>-full.bin   bootloader, slots and firmware in one, for the first flash over USB
#   manifest.json                     what they are, for a sender of updates to check before it sends anything
#   NOTICES-ESP32.txt                 the licence notices: they go with either image
#
# The manifest has the keys of the FlthyHPs fork's (tools/release_esp32.py there), so that one sender reads both:
# tools/mesh_ota_send.py in DroidNetSignalBooster. Do not rename a key or change what it means; more may be added.
# firmware/manifest.json is the Pro Micro's and is never touched.
#
# It commits nothing. DO NOT COMMIT AN IMAGE BEFORE docs/BENCH_ESP32.md HAS PASSED. Until then, name a folder outside
# the repository. When it has passed, change STATUS and TESTED below.
#
# The environment is fixed: the rollback test image ([env:PSIPro-qtpys3-rollbacktest]) cannot be released with this.
#
# usage: scripts/esp32_release.sh [folder]      default: firmware/esp32/      PIO=/path/to/pio overrides the PlatformIO lookup
# Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
set -euo pipefail
STATUS="Use at your own risk: we run this firmware in our own droid, but your mileage may vary and there is no warranty. First install: docs/BENCH_ESP32.md."
TESTED=false                                     # tested_on_hardware in the manifest: true or false
ENV_NAME=PSIPro-qtpys3

fail() { echo "FAIL: $*" >&2; exit 1; }
root="$(cd "$(dirname "$0")/.." && pwd)"
[ $# -le 1 ] || fail "usage: esp32_release.sh [folder]"
out="${1:-$root/firmware/esp32}"
[ $# -eq 1 ] || mkdir -p "$out"
[ -d "$out" ] || fail "$out is not a folder"
out="$(cd "$out" && pwd)"
cd "$root"

clean() {
  local changed
  changed="$(git status --porcelain)" || fail "git status failed"
  [ -z "$changed" ] || { echo "$changed" >&2; fail "the tree has changes ($1). Commit them first: an image is named after its commit"; }
}
clean "before the build"
commit="$(git rev-parse --short=7 HEAD)"

PIO="${PIO:-$HOME/.platformio/penv/bin/pio}"
[ -x "$PIO" ] || PIO="$(command -v pio 2>/dev/null || true)"
[ -n "$PIO" ] || fail "PlatformIO not found (pip install platformio, or PIO=/path/to/pio $0)"

# The notices name what is linked: they have to follow a change of either version.
notices=firmware/NOTICES-ESP32.txt
pin="$(sed -n 's:.*/WCBClient\.git#\([0-9a-f]*\)$:\1:p' platformio.ini)"
platform="$(sed -n 's:^platform = .*/platform-espressif32/releases/download/\([0-9.]*\)/.*:\1:p' platformio.ini)"
core="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' \
        "${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages/framework-arduinoespressif32/package.json")"
[ -n "$pin" ] && grep -qF "commit $pin" "$notices" || fail "$notices is not about the WCB_Client in platformio.ini ($pin)"
grep -qE ", version ${core}\$" "$notices" || fail "$notices is not about the installed Arduino core ($core)"

build="$root/.pio/build/$ENV_NAME"
rm -f "$build/firmware.bin" "$build/firmware.factory.bin"
# Nothing from the caller's environment may change what is built or what it calls itself.
env -u PSI_WDP_FW -u PLATFORMIO_BUILD_FLAGS -u PLATFORMIO_BUILD_SRC_FLAGS -u PLATFORMIO_BUILD_UNFLAGS \
    -u PLATFORMIO_SRC_BUILD_FLAGS -u PLATFORMIO_BUILD_DIR "$PIO" run -e "$ENV_NAME"
touch "$build/firmware.bin"                      # esp32_checks.sh goes by dates; the build has just said it is current
test/host/esp32_checks.sh
clean "after the build"
[ "$(git rev-parse --short=7 HEAD)" = "$commit" ] || fail "the commit changed during the build"

python3 -B - "$build" "$out" "$commit" "$STATUS" "$TESTED" "$ENV_NAME" "$core" "$platform" <<'PY'
import datetime, hashlib, json, os, sys

build, out, commit, status, tested, env, core, platform = sys.argv[1:]
sys.path.insert(0, "scripts")
import relay_update as ru


def fail(why):
    sys.exit("FAIL: " + why)


def read(name):
    with open(os.path.join(build, name), "rb") as f:
        return f.read()


if tested not in ("true", "false"):
    fail("TESTED is true or false")
app, full = read("firmware.bin"), read("firmware.factory.bin")
try:
    ru.check_image(app, ru.MARKER.encode("ascii"))
except ru.NotAnUpdate as e:
    fail(f"firmware.bin: {e}")
if ru.ROLLBACK_TEST in app or ru.ROLLBACK_TEST in full:
    fail("this is the rollback test image. It is for the bench and never released")
if b"\0" + commit.encode("ascii") + b"\0" not in app:
    fail(f"firmware.bin does not say it is {commit}")
bootloader, partitions = read("bootloader.bin"), read("partitions.bin")
if not (full.startswith(bootloader) and full[0x8000:0x8000 + len(partitions)] == partitions and full[0x10000:] == app):
    fail("firmware.factory.bin is not this bootloader, these partitions and this firmware")
# A sender looks for this in the board's answer to #PSI (src/mesh/psi_node.h), with the version filled in.
answer = "ver={version} board=qtpys3"
if answer.replace("{version}", "%s").encode("ascii") not in app:
    fail(f"the answer to #PSI in firmware.bin does not read {answer}")

path = os.path.join(out, "manifest.json")
if os.path.exists(path):
    with open(path, encoding="utf-8") as f:
        node = json.load(f).get("node")
    if node != "PSIPro":
        fail(f"{path} is not an ESP32 manifest of the PSI. Name another folder")


def entry(name, data):
    with open(os.path.join(out, name), "wb") as f:
        f.write(data)
    print(f"{os.path.join(out, name)}  {len(data)} bytes")
    return {"file": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}


update, first = f"PSIPro-qtpys3-{commit}.bin", f"PSIPro-qtpys3-{commit}-full.bin"
manifest = {
    "node": "PSIPro",
    "version": commit,                           # the board says ver=<this> after the update
    "built_from_commit": commit,
    "env": env,
    "board": "psi_qtpy_s3",
    "chip_family": ru.CHIP_FAMILY,
    "tested_on_hardware": tested == "true",
    "ota_requires": "a WCB switched on and in range (the new image must hear the mesh within 30 s of booting, or it "
                    "rolls back)",
    "ota": {
        "method": "wcb-relay",
        "packet_types": {"begin": 20, "data": 21, "ack": 22, "end": 23, "abort": 24},
        "data_payload": ru.PIECE,
    },
    # Optional for the shared sender.
    "image_marker": ru.MARKER,
    "before": [";w{target},!**M:v=idle"],        # an armed show: BEGIN would be refused
    # 45 s: before the 30 s trial is over, the right answer does not show that the new image stays.
    "confirm": {"ask": ";w{target},#PSI", "expect": answer, "after_s": 45, "tries": 5, "every_s": 10},
    "files": {
        "ota": entry(update, app),
        "full": {**entry(first, full), "flash_address": "0x0",
                 "note": "The first flash, over USB with esptool (docs/ESP32_SETUP.md). It erases the board's mesh "
                         "settings. Never for an update."},
    },
    # For people.
    "status": status,
    "built": datetime.date.today().isoformat(),
    "hardware": "PSI Pro with an Adafruit QT Py ESP32-S3 (#5426 or #5700) in place of the Pro Micro",
    "toolchain": f"pioarduino platform-espressif32 {platform}, Arduino core {core}",
    "source_repo": "https://github.com/travisccook/DroidNet-PSIPro",
    "notices": "NOTICES-ESP32.txt",
}
with open(path + ".new", "w", encoding="utf-8") as f:
    f.write(json.dumps(manifest, indent=2) + "\n")
os.replace(path + ".new", path)
print(path)
for name in sorted(os.listdir(out)):
    if name.startswith("PSIPro-qtpys3-") and name not in (update, first):
        print(f"of an earlier release, and not in the manifest: {name}")
PY
cp "$notices" "$out/"
echo "$out/NOTICES-ESP32.txt: pass it on with either image."
echo "$STATUS"
