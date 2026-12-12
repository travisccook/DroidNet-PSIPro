#!/usr/bin/env bash
# Part of the DroidNet PSI Pro fork's test harness. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
#
# Checks on the BUILT ESP32 image that a successful link does not prove. Run after `pio run -e PSIPro-qtpys3`.
#   1. src/main.cpp.o has none of the Pro Micro's command intakes: lines come over the mesh or from the USB console
#      (src/mesh/psi_node.h). The object file and not the linked image: the linker drops a function nobody calls, and
#      the Arduino core calls a serialEvent() it finds, so there the check could pass for the wrong reason.
#   2. firmware.bin leaves 20% of its 1,920 KB slot free.
#   3. firmware.bin says 4 MB of flash, so the one image runs on both QT Py versions.
#   4. firmware.elf has the mesh, the console and the update receiver in it. The linker drops what nobody calls, so each
#      name below is gone when its call is gone from main.cpp or mesh_glue.h.
#   5. firmware.bin holds its own marker, once: without it a board that runs this firmware would refuse it as an update.
#   6. A new image is really on trial: the bootloader goes back (the framework's sdkconfig), and the verifyRollbackLater()
#      that was linked is ours. The core's is a weak symbol and has it confirm every image before setup().
# It fails at once when a source is newer than the image: it would pass on yesterday's.
#
# usage: esp32_checks.sh [build dir]       default: .pio/build/PSIPro-qtpys3
set -e
cd "$(dirname "$0")"
build="${1:-../../.pio/build/PSIPro-qtpys3}"
obj="$build/src/main.cpp.o"
bin="$build/firmware.bin"
elf="$build/firmware.elf"
pio_home="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}"
MAX_BYTES=1572864

for f in "$obj" "$bin" "$elf"; do
  [ -f "$f" ] || { echo "FAIL: $f is not there. Build it first: pio run -e PSIPro-qtpys3"; exit 1; }
done
newer="$(find ../../src ../../include ../../boards ../../scripts ../../platformio.ini -type f ! -name '*.pyc' -newer "$bin")"
if [ -n "$newer" ]; then
  echo "FAIL: newer than $bin:"; sed 's/^/        /' <<<"$newer"
  echo "      Build again: pio run -e PSIPro-qtpys3. If that changes nothing, touch the image."
  exit 1
fi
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

linked="$("$nm" -C --defined-only "$elf")"
for f in 'WCB_Client::begin()' 'WCB_Client::update()' 'WCB_Client::onRawPacket(' 'meshLinesTick()' 'psiConsoleChar(char)' \
         'UpdateReceiver::tick(' 'esp_ota_write' 'esp_ota_set_boot_partition' 'trialBegin(bool)' 'trialTick(bool)'; do
  grep -qF " $f" <<<"$linked" || { echo "FAIL: firmware.elf has no $f: nothing calls it"; bad=1; }
done
grep -qE ' T verifyRollbackLater$' <<<"$linked" \
  || { echo "FAIL: the linked verifyRollbackLater() is the core's weak one: a new image would never be on trial"; bad=1; }

copies="$(LC_ALL=C grep -aoF "DROIDNET-IMAGE:PSI:qtpys3" "$bin" | wc -l | tr -d ' ')"
[ "$copies" -eq 1 ] || { echo "FAIL: firmware.bin holds its marker $copies times, not once"; bad=1; }

sdk="$pio_home/packages/framework-arduinoespressif32-libs/esp32s3/sdkconfig"
grep -qx 'CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y' "$sdk" \
  || { echo "FAIL: $sdk does not have CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y"; bad=1; }

[ "$bad" -eq 0 ] || exit 1
echo "      no serial or I2C intake, $size bytes (limit $MAX_BYTES), 4 MB header"
echo "      mesh, console and update receiver linked, marker present once, rollback on and the trial ours"
