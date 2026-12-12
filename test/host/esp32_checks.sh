#!/usr/bin/env bash
# Part of the DroidNet PSI Pro fork's test harness. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#
# Checks on the BUILT ESP32 image that a successful link does not prove. Run after `pio run -e PSIPro-qtpys3`.
#   1. src/main.cpp.o has none of the Pro Micro's command intakes: lines come over the mesh or from the USB console
#      (src/mesh/psi_node.h). The object file and not the linked image: the linker drops a function nobody calls, and
#      the Arduino core calls a serialEvent() it finds, so there the check could pass for the wrong reason.
#   2. firmware.bin leaves 20% of its 1,920 KB slot free.
#   3. firmware.bin says 4 MB of flash, so the one image runs on both QT Py versions.
#
# usage: esp32_checks.sh [build dir]       default: .pio/build/PSIPro-qtpys3
set -e
cd "$(dirname "$0")"
build="${1:-../../.pio/build/PSIPro-qtpys3}"
obj="$build/src/main.cpp.o"
bin="$build/firmware.bin"
pio_home="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}"
MAX_BYTES=1572864

for f in "$obj" "$bin"; do
  [ -f "$f" ] || { echo "FAIL: $f is not there. Build it first: pio run -e PSIPro-qtpys3"; exit 1; }
done
nm=""
for f in "$pio_home"/packages/toolchain-xtensa-esp*/bin/xtensa-esp*-elf-nm; do [ -x "$f" ] && nm="$f" && break; done
[ -n "$nm" ] || { echo "FAIL: no xtensa nm under $pio_home/packages"; exit 1; }

bad=0
symbols="$("$nm" -C --defined-only "$obj")"
# The list is the right one, read the right way: setup() is in it.
grep -qE ' T setup\(\)$' <<<"$symbols" || { echo "FAIL: $obj does not define setup(): wrong file, or nm cannot read it"; bad=1; }
for f in 'serialEvent()' 'serialEventRun()' 'receiveEvent(int)'; do
  if grep -qF " $f" <<<"$symbols"; then echo "FAIL: main.cpp.o defines $f, a Pro Micro command intake"; bad=1; fi
done

size=$(wc -c < "$bin" | tr -d ' ')
if [ "$size" -gt "$MAX_BYTES" ]; then echo "FAIL: firmware.bin is $size bytes, more than $MAX_BYTES (80% of a slot)"; bad=1; fi

# The image header: byte 0 is 0xE9, and the high half of byte 3 is the flash size (0 = 1 MB, 1 = 2, 2 = 4, 3 = 8).
header="$(od -An -tx1 -N4 "$bin" | tr -d ' \n')"
case "$header" in
  e9????2?) ;;
  *) echo "FAIL: firmware.bin's header ($header) does not say 4 MB of flash"; bad=1 ;;
esac

[ "$bad" -eq 0 ] || exit 1
echo "      no serial or I2C intake, $size bytes (limit $MAX_BYTES), 4 MB header"
