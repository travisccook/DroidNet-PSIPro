#!/usr/bin/env bash
# Part of the DroidNet Driveable-Animation Contract test harness — an additive layer
# bolted onto Neil Hutchison's PSI Pro firmware. Copyright (c) 2026 Travis Cook.
# SPDX-License-Identifier: MIT
#
# Host checks for the PSI Pro contract fork (stages 1-8 need no hardware and no toolchain; stage 9 is the real cross-compile,
# stage 10 runs AVR code in simavr):
#   1. contract_core.h parser unit tests
#   1f. contract_core.h v1.3 unit tests (safety limits, clock rules, lifecycle, score, query)
#   1g. the same, built with stand-ins for this fork's flash-string hooks (PSTR / pgm_read_byte)
#   1j. every shared look by itself, on strands of 6 to 28 positions: no part of a strand lights more
#       than three times a second (shared with the RSeries and Flthy forks; core CA1.7)
#   1h. the shared core files are the commit in src/contract/CORE_PIN (when that checkout is here)
#   1i. no floating point in the core or in the contract layer (and, stage 9b, none in the linked image)
#   1b. wdp_announce_core.h WDP device announce unit tests (shared with the RSeries and Flthy forks)
#   1c. wdp_fork.h: this fork's real WDP identity builds its line, front and rear, for each build
#   1d. the WDP announce in the firmware: main.cpp + mocks (TX room, the Q reply, the jumper, the seed),
#       with the contract layer and without it
#   1e. the ESP32 build's saved settings, role and brightness (PSI_MESH, the Preferences mock)
#   1k. the mesh command path: the line queue, and main.cpp (PSI_MESH) behind the WCB_Client mock
#   1m. the ESP32's LED frames: the wire bytes, the S9 gate, the low time between frames (a recording sink)
#   1n. the board's own settings and commands: the USB console and #PS over the mesh; the copied HoloLifter files are
#       its commit 42d351a (when that checkout is here)
#   1p. the ESP32 adapters over stand-ins for the chip: the mesh (WCB_Client mock), the saved settings, updates and the
#       trial of a new image, the LED sink's errors
#   1q. the update receiver: a WCB relay's packets against a fake flash, every loss and every refusal
#   1r. scripts/relay_update.py against a fake WCB: losses, repeats, delays, every refusal, and no claim without proof
#   2. psi_vm.h decode-walk test (every VM program: known ops, in-bounds arities, reaches OP_END)
#   3. (retired: the firmware-layer guards are timeline scenarios now, stage 6c, on the real main.cpp)
#   4. command-buffer width guard (the longest v1.3 scored line is 102 chars)
#   5. parser fuzz + differential (ASan/UBSan)
#   6. golden-frame parity against the committed captures (test/host/golden/), on both builds
#   6b. the upstream differential: upstream v1.7 and both builds of the fork, the same timelines
#   6c. timeline scenarios: scripted wire lines, assertions on the frames (every build)
#   6d. the six stand-in looks draw scan, sparkle and solid, frame for frame
#   6e. contract S9 as a property of the firmware: hostile and random line streams, frames measured
#   6f. the R2 fix's flash recoveries held to the code they replaced (test_r2fix_recoveries.cpp)
#   7. scale-math oracle: the clean-room driver's scalers == FastLED 3.5.0 == the mock
#   8. HSV oracle: CE_RAINBOW (CHSV->CRGB) == FastLED 3.5.0 hsv2rgb_rainbow (full cube)
#   9. REAL cross-compile for the ATmega32U4 (optional; needs PlatformIO)
#   9c. both Pro Micro images byte-identical to avr_baseline.sha256 (optional; needs PlatformIO)
#   11. the ESP32 build (PSI_MESH, 32 sections, every look) against the same goldens and scenarios
#   12. the ESP32 image itself: built, esp32_checks.sh, and sent through our own update receiver (optional; needs
#       PlatformIO and its ESP32 platform)
#   R2 review (last): the independent review's findings on the R2 line; fails while one is open
set -e
cd "$(dirname "$0")"

# Where the build products go, and which compilers build them. Nothing is written to a fixed path:
# PSI_TMP overrides the directory, CXX_SAN the sanitizer compiler.
T="${PSI_TMP:-$(mktemp -d "${TMPDIR:-/tmp}/psi-host.XXXXXX")}"
mkdir -p "$T"
# A compiler that can LINK the sanitizers: clang++ where its runtime is installed, else g++.
pick_san_cxx() {
  for c in ${CXX_SAN:-} clang++ g++ c++; do
    command -v "$c" >/dev/null 2>&1 || continue
    echo 'int main(){return 0;}' > "$T/san.cpp"
    if "$c" -fsanitize=address,undefined "$T/san.cpp" -o "$T/san" >/dev/null 2>&1; then echo "$c"; return 0; fi
  done
  return 1
}
# run_for <seconds> <command...>: run the command for at most that long (exit 124 on the limit, as timeout does).
# macOS has no `timeout`: use coreutils' (timeout, or gtimeout), else a python3 subprocess.
run_for() {
  if command -v timeout >/dev/null 2>&1; then timeout "$@"
  elif command -v gtimeout >/dev/null 2>&1; then gtimeout "$@"
  else
    python3 -I -c '
import subprocess, sys
try:
    sys.exit(subprocess.run(sys.argv[2:], timeout=float(sys.argv[1])).returncode)
except subprocess.TimeoutExpired:
    sys.exit(124)' "$@"
  fi
}
CXX_SAN="$(pick_san_cxx)" || { echo "FAIL: no compiler here links -fsanitize=address,undefined"; exit 1; }
export CXX_SAN
CXX_HOST="$(command -v clang++ || command -v g++)"
echo "host compiler: $CXX_HOST   sanitizer compiler: $CXX_SAN   temp: $T"
echo "[1/9] contract_core parser unit tests"
"$CXX_HOST" -std=c++17 -Wall -Wextra -O0 test_contract_core.cpp -o "$T/psi_contract_test"
"$T/psi_contract_test"
echo "[1f] contract_core v1.3 unit tests"
# Shared with the RSeries and Flthy forks, like stage 1. -std=c++11: avr-gcc builds the core as gnu++11.
"$CXX_HOST" -std=c++11 -Wall -Wextra -O0 test_contract_v13.cpp -o "$T/psi_contract_v13"
"$T/psi_contract_v13"
echo "[1g] contract_core v1.3 unit tests, flash-string hooks on"
# ContractPSI.h defines CONTRACT_PSTR / CONTRACT_READ_BYTE as PSTR() / pgm_read_byte() on the AVR.
# This build stands in for that: every read of a name table must go through CONTRACT_READ_BYTE, or
# it faults here instead of reading garbage from RAM on the board.
"$CXX_HOST" -std=c++11 -Wall -Wextra -O0 -DCONTRACT_TEST_FLASH_HOOKS test_contract_v13.cpp -o "$T/psi_contract_v13_hooks"
"$T/psi_contract_v13_hooks"
echo "[1j] every shared look by itself: no part of a strand lights more than three times a second"
# Pure core, shared like stages 1 and 1f: every look the core times (chase, scan, comet, pulse,
# wipe, flash, twinkle, gradient, colorcycle), alone, at every speed, on every strand length. The
# PSI draws scan, pulse and flash from it in R1, on 10 columns.
"$CXX_HOST" -std=c++11 -Wall -Wextra -O2 test_fx_regions.cpp -o "$T/psi_fx_regions"
"$T/psi_fx_regions"
echo "[1h] shared core files match src/contract/CORE_PIN"
# The core lives in the RSeries fork; this repo carries a byte-identical copy of every file in that
# repo's test/host/core-files.txt at the pinned commit. Checked when that checkout is on this
# machine (CORE_REPO, default ../DroidNet-RSeriesLogics beside this repo) and has the commit.
CORE_REPO="${CORE_REPO:-../../../DroidNet-RSeriesLogics}"
CORE_PIN="$(cat ../../src/contract/CORE_PIN)"
if git -C "$CORE_REPO" cat-file -e "$CORE_PIN^{commit}" 2>/dev/null; then
  core_files="$(git -C "$CORE_REPO" show "$CORE_PIN:test/host/core-files.txt")"
  [ -n "$core_files" ] || { echo "FAIL: $CORE_PIN lists no core files"; exit 1; }
  for f in $core_files; do
    git -C "$CORE_REPO" show "$CORE_PIN:$f" | cmp -s - "../../$f" || { echo "FAIL: $f differs from $CORE_PIN"; exit 1; }
  done
  echo "    identical to ${CORE_PIN:0:7}"
else
  echo "    (skipped: no core checkout with $CORE_PIN at $CORE_REPO)"
fi
echo "[1i] no float in the core or the layer"
# Core CA1.3: no float in the shared core, nor in the layer that calls it every frame. On this board
# one float expression links the compiler's soft-float library, about 1.3 KB of a 28 KB part, and
# a float in the beat maths is a rounding Studio's mirror cannot reproduce to the bit. Comments are
# stripped first; the word is fine in prose. Stage 9b checks the linked image as well.
for f in ../../src/contract/contract_core.h ../../src/contract/ContractPSI.h; do
  if sed 's://.*::' "$f" | grep -nE '\b(float|double)\b|[0-9]\.[0-9]+f\b|<math\.h>|<cmath>|\b(floorf?|ceilf?|roundf?|fabsf?|sqrtf?|powf?)[[:space:]]*\('; then
    echo "FAIL: $f uses floating point (the lines above). The core and the per-frame path are integer only."; exit 1
  fi
done
echo "OK  contract_core.h and ContractPSI.h are integer only"
echo "[1b/9] wdp_announce_core WDP device announce unit tests"
# Shared byte-identically with the RSeries and Flthy forks (src/wdp/wdp_announce_core.h and this
# test both). -std=c++11: avr-gcc builds the same header as gnu++11.
"$CXX_HOST" -std=c++11 -Wall -Wextra -Werror -O0 test_wdp_announce_core.cpp -o "$T/psi_wdp_test"
"$T/psi_wdp_test"
echo "[1c/9] wdp_fork PSI Front / PSI Rear identity"
# Fork-local. The header's own types and caps, with the longest fw git gives a build
# ("<sha>-dirty"), must build a valid line for both roles in the fork's WDP_LINE_MAX, which is
# sized to exactly the front line (93 B here) rather than the core's 128. Twice: as R1 is built
# (without the strip looks: "contract.1.4s"), and with every look ("contract.1.4").
"$CXX_HOST" -std=c++11 -Wall -Wextra -Werror -O0 -DPSI_NO_STRIP_LOOKS test_wdp_fork.cpp -o "$T/psi_wdp_fork_test"
"$T/psi_wdp_fork_test"
"$CXX_HOST" -std=c++11 -Wall -Wextra -Werror -O0 test_wdp_fork.cpp -o "$T/psi_wdp_fork_test_all"
"$T/psi_wdp_fork_test_all"
# ...and as the PSIPro-i2c environment is built, without the contract layer: no caps.
"$CXX_HOST" -std=c++11 -Wall -Wextra -Werror -O0 -DPSI_NO_STRIP_LOOKS -DPSI_NO_CONTRACT test_wdp_fork.cpp -o "$T/psi_wdp_fork_test_i2c"
"$T/psi_wdp_fork_test_i2c"
echo "[1d/9] WDP announce in the firmware (main.cpp + mocks)"
# src/main.cpp verbatim against the golden harness's mocks, Serial1 modelled as a 63-byte TX
# buffer draining at 9600 baud: pieces never exceed the room, a Q that arrives mid-line is
# answered after the line and only when the whole reply fits (contractReplyTick() in
# ContractPSI.h; nothing waits on the port), the jumper picks the type at each announce, and the seed
# differs front vs rear. -std=gnu++17: the mocks use inline variables. -Wno-macro-redefined:
# config.h redefines preamble.h's DEBUG_PRINT/UNUSED/FALL_THROUGH (upstream; stage 6 shows them).
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Wno-macro-redefined -DPSI_NO_STRIP_LOOKS -I native_mocks -I ../../include '-DWDP_FW="abcdef0-dirty"' \
    test_wdp_firmware.cpp -o "$T/psi_wdp_firmware"
"$T/psi_wdp_firmware"
# The PSIPro-i2c build: the same announce with no caps, and a Q that is never answered.
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Wno-macro-redefined -DPSI_NO_STRIP_LOOKS -DPSI_ENABLE_I2C -DPSI_NO_CONTRACT -I native_mocks -I ../../include \
    '-DWDP_FW="abcdef0-dirty"' test_wdp_firmware.cpp -o "$T/psi_wdp_firmware_i2c"
"$T/psi_wdp_firmware_i2c"
# The one other source file of a PSI_MESH build's firmware: main.cpp includes its header through src/mesh/psi_node.h.
NODE_CONFIG=../../src/esp32/shared/NodeConfig.cpp
echo "[1e/9] ESP32 saved settings, role and brightness (PSI_MESH, Preferences mock)"
# src/main.cpp verbatim with -DPSI_MESH against mesh_mocks/Preferences.h: the blank-chip defaults, the clamp, the role
# across a restart, no write of a value already stored, brightness 20 on every frame, "1P0" refused, "2P250" kept.
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Wno-macro-redefined -DPSI_NO_STRIP_LOOKS -DPSI_MESH -I native_mocks -I mesh_mocks -I ../../include \
    '-DWDP_FW="abcdef0"' test_psi_settings.cpp "$NODE_CONFIG" -o "$T/psi_settings"
"$T/psi_settings"
echo "[1k] commands from the mesh, replies to one WCB (PSI_MESH, WCB_Client mock)"
# src/mesh/line_queue.h (from the Flthy port) carries each line from WCB_Client's Wi-Fi-task callback to loop(): order,
# the newest refused and counted when full, the cut at LEN-1 and at CR/LF.
"$CXX_SAN" -std=c++17 -Wall -Wextra -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    test_line_queue.cpp -o "$T/psi_line_queue"
"$T/psi_line_queue"
# src/mesh/mesh_lines.h in the firmware: one line a pass, a 32-section show in one burst, 103 characters at most, the
# front and rear addresses, and the Q reply to the WCB that asked, to the one r= names, or to the USB console.
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra \
    -Wno-macro-redefined -DPSI_MESH -DPSI_SCORE_CAP=32 -I native_mocks -I mesh_mocks -I ../../include \
    '-DWDP_FW="abcdef0"' test_mesh_lines.cpp "$NODE_CONFIG" -o "$T/psi_mesh_lines"
"$T/psi_mesh_lines"
echo "[1m] the ESP32's LED frames: wire bytes, frame gate, low time between frames"
# include/led_frame.h over a recording sink and a fake clock: every (value, scale) pair staged as scale8() has it, a held
# frame not sent, at least 300 us of low between two frames across the clock's wrap, the bytes left alone while they are
# on the wire. Twice: with the S9 gate, and without it, as a build without the contract layer has it.
for gate in "" -DLED_TEST_NO_GATE; do
  "$CXX_SAN" -std=c++17 -Wall -Wextra -O1 -fsanitize=address,undefined -fno-sanitize-recover=all $gate \
      test_led_frame.cpp -o "$T/psi_led_frame"
  "$T/psi_led_frame"
done
echo "[1n] the board's own settings and commands (PSI_MESH, fake hooks)"
# src/mesh/psi_node.h in the firmware: setup on the USB console, #PSI / #PSZQ / #PSR from the mesh and every refusal, the
# default name that follows the role, a restart refused on trial, and the mesh password in nothing the board says.
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra \
    -Wno-macro-redefined -DPSI_MESH -DPSI_SCORE_CAP=32 -I native_mocks -I mesh_mocks -I ../../include \
    '-DWDP_FW="abcdef0"' test_psi_node.cpp "$NODE_CONFIG" -o "$T/psi_node"
"$T/psi_node"
# src/esp32/shared/ is copied from the HoloLifter and not edited here. Checked when that checkout is on this machine
# (HOLO_REPO, default ../DroidNet-HoloLifter beside this repo) and has the commit.
HOLO_REPO="${HOLO_REPO:-../../../DroidNet-HoloLifter}"
HOLO_PIN=42d351a
if git -C "$HOLO_REPO" cat-file -e "$HOLO_PIN^{commit}" 2>/dev/null; then
  for f in NodeConfig/NodeConfig.h NodeConfig/NodeConfig.cpp MaintCore/ValidityGate.h MaintCore/ValidityGate.cpp; do
    git -C "$HOLO_REPO" show "$HOLO_PIN:lib/$f" | cmp -s - "../../src/esp32/shared/${f##*/}" \
      || { echo "FAIL: src/esp32/shared/${f##*/} differs from the HoloLifter's $HOLO_PIN"; exit 1; }
  done
  echo "    src/esp32/shared/ identical to the HoloLifter's $HOLO_PIN"
else
  echo "    (skipped: no HoloLifter checkout with $HOLO_PIN at $HOLO_REPO)"
fi
echo "[1p] the ESP32 adapters over stand-ins for the chip (PSI_MESH)"
# src/esp32/mesh_glue.h in the firmware: off until it has a password and a number, what the library is given before
# begin(), the channel saved when the mesh moves, another node heard; an update from the relay's packets to the switched
# slot, the dark panel and the waiting lines; the 30 s trial. Again with PSI_ROLLBACK_TEST: the image that has to go back.
# src/esp32/rmt_sink.h: the LED sink when the RMT driver fails (a latch after a cut frame, each kind of failure said
# once). Stage 12 builds all of it for the chip.
for t in test_mesh_glue "test_mesh_glue -DPSI_ROLLBACK_TEST" test_rmt_sink; do
  read -r t def <<<"$t"
  "$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra \
      -Wno-macro-redefined -DPSI_MESH -DPSI_SCORE_CAP=32 $def -I native_mocks -I mesh_mocks -I ../../include \
      '-DWDP_FW="abcdef0"' "$t.cpp" "$NODE_CONFIG" ../../src/esp32/shared/ValidityGate.cpp -o "$T/psi_$t"
  "$T/psi_$t"
done
echo "[1q] new firmware through a WCB relay: the receiver (fake flash)"
# src/mesh/update_core.h: the packet layout of WCB_OTA.h, lost and repeated packets, every refusal (and that it leaves
# the flash and the boot slot alone), the 30 s limit, the marker at every place across two packets.
"$CXX_SAN" -std=gnu++17 -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra \
    test_update_core.cpp -o "$T/psi_update_core"
"$T/psi_update_core"
echo "[1r] the sender of an update, scripts/relay_update.py (a fake WCB, fake time)"
# Python's standard library only: the script imports pyserial when it opens a port, and nothing here does.
python3 -B test_relay_update.py > "$T/relay_update.out" 2>&1 || { cat "$T/relay_update.out"; echo "FAIL: relay_update.py"; exit 1; }
sed -n 's/^Ran \([0-9]* tests\).*/OK  \1/p' "$T/relay_update.out"
echo "[2/9] psi_vm.h decode-walk test"
# Structural check of every VM program (test/host/test_psi_vm.cpp): ops are known,
# arities consume in-bounds bytes, every program reaches OP_END within its array. Built
# in PSI_VM_TABLES_ONLY mode (defined by the test file itself) — no firmware globals, no
# dispatch, so this passes independent of whether vmPlay() is wired into runPattern() yet.
"$CXX_SAN" -std=c++17 -O1 -fsigned-char -fsanitize=address,undefined \
        -I . -I native_mocks test_psi_vm.cpp -o "$T/psi_vm_decode"
"$T/psi_vm_decode"
echo "[4/9] command-buffer width guard"
# buildCommand() (src/main.cpp) DROPS every byte past CMD_MAX_LENGTH-1 and terminates
# there — an over-long line is SILENTLY TRUNCATED and then parsed as if complete. The
# longest scored line the Studio emitter can produce must therefore fit, with its NUL.
# CMD_MAX_LENGTH is defined TWICE (preamble.h, then config.h, which wins by redefinition);
# both must be >= that length + 1, or the value that reaches buildCommand() is the wrong one.
# v1.3: every key a scored line can carry, each at its longest, at= to five digits (99,999 beats).
worst='!P*A:i=colorcycle,c=3b82f6,s=255,b=255,at=99999,am=2,m=255,an=16,ap=15,ae=colorcycle,ac=ffffff,ad=2550'
need=$(( ${#worst} + 1 ))
for f in ../../include/preamble.h ../../include/config.h; do
  val=$(sed -n 's/^#define[[:space:]]\{1,\}CMD_MAX_LENGTH[[:space:]]\{1,\}\([0-9]\{1,\}\).*/\1/p' "$f" | tail -1)
  if [ -z "$val" ]; then
    echo "FAIL: no CMD_MAX_LENGTH definition found in $f"; exit 1
  fi
  if [ "$val" -lt "$need" ]; then
    echo "FAIL: $f defines CMD_MAX_LENGTH $val, but the longest v1.3 scored line is"
    echo "      ${#worst} chars and needs $need (line + NUL). It would be silently truncated:"
    echo "      $worst"
    exit 1
  fi
done
echo "CMD_MAX_LENGTH >= $need in preamble.h + config.h (worst v1.3 line ${#worst} chars) OK"

# --- STATIC GUARD: the I2C ISR must not parse or render -------------------------------------
# receiveEvent() (src/main.cpp) is the Wire onReceive callback and runs in TWI INTERRUPT context.
# FastLED's show() ends with an unconditional `sei` while the I2C slave is already re-armed, so
# anything that renders from in there lets the ISR re-enter itself and walk the stack down into
# .bss (~190-230 B a level against 1,076 B of headroom; three levels overflow). The contract path
# is therefore DEFERRED: the ISR calls contractQueueFromISR() and loop() calls
# contractServicePending().
# The timeline scenario an_i2c_contract_line_is_applied_by_loop (stage 6c, I2C build) proves the
# BEHAVIOUR of the queue, but it cannot see someone
# "simplifying" main.cpp's ISR back to a direct parseContract() call — the queue would still pass
# its own test while the hazard quietly returned. So pin the call site itself. (Comments are
# stripped first: the ISR's comment block legitimately explains why parseContract is NOT there.)
if sed 's://.*::' ../../src/main.cpp | awk '/^void receiveEvent/,/^}/' | grep -q 'parseContract'; then
  echo "FAIL: receiveEvent() names parseContract(). That is the I2C ISR — parsing (and the render"
  echo "      it triggers) must NOT happen in interrupt context. FastLED's show() re-enables"
  echo "      interrupts mid-render with the slave re-armed, so the ISR re-enters itself and the"
  echo "      stack walks into .bss. Queue with contractQueueFromISR(); loop() services it."
  exit 1
fi
if ! grep -q 'contractServicePending()' ../../src/main.cpp; then
  echo "FAIL: loop() never calls contractServicePending(), so any '!' line the I2C ISR queued is"
  echo "      never parsed — contract commands over I2C would silently do nothing."
  exit 1
fi
echo "I2C deferral: the ISR queues, loop() services (no parse/render in interrupt context) OK"

echo "[5/9] parser fuzz + differential (ASan/UBSan, deterministic)"
# The parsers are the one place this project eats bytes off a shared, noisy serial bus, and to
# save 1,008 B of flash on the PSI they were hand-rolled instead of using strtol/strtoul. This
# stage is the differential that keeps them honest: ~1.55M checks against an INDEPENDENT model
# and a true 32-BIT strtol/strtoul oracle (the host's own is 64-bit and would disagree on
# overflow -- which is the whole trap), plus hostile/whole-byte-range lines through
# contractParse() under AddressSanitizer + UndefinedBehaviorSanitizer.
# Fixed seed: deterministic and reproducible, not a slot machine.
"$CXX_SAN" -std=c++17 -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
        fuzz_parsers.cpp -o "$T/psipro_fuzz"
"$T/psipro_fuzz"

echo "[6/9] golden-frame parity: mocks + Neil's animation code must reproduce"
echo "      the committed goldens bit-for-bit (test/host/golden/)."
# The FULL-variant binary (built via mk_full_config.sh's shadowed config.h — a
# historical CONTRACT_SLIM strip that is now a documented no-op, see that script) is
# the ground truth. golden_matrix.txt's first 30 rows are not 30 modes: 28 of them are captures of
# the 23 upstream modes' (0-21 and 92) native ground truth (several modes get more than one row —
# front/rear jumper, alwaysOn); one more (contract_sparkle) is the contract CE_SPARKLE look
# captured from the pre-shim native (DiscoBall at 9502cad), which the VM shim must reproduce.
# Its line is fed at 1000 ms, not at boot: a live look in the first 170 ms of uptime is held (S4),
# and the swipe that runs meanwhile draws from the same PRNG
# (contract scan is not a capture any more: v1.3 defines it by fxScanPos() in the core, and the
# timeline scenario scan_is_the_shared_ping_pong checks the panel against that function);
# the last, mode22_process, has "ground truth" from the
# VM program itself (see vmc_process's comment, include/psi_vm.h) rather than any native code.
# golden_matrix.txt drives the same capture
# command line that produced the committed .psig files; any regenerated capture
# that doesn't cmp byte-identical to its committed twin means the mocks or Neil's
# unmodified main.cpp no longer reproduce what we locked in as ground truth.
# A <cmd> holding '@' is a script, "<ms>@<line>;<ms>@<line>...": the seq_* and timing_* rows are
# sequences and |timing commands, each also a `same` row of the upstream differential (stage 6b).
# Matrix columns: <name> <cmd> <ms> <jumper> <eeprom> <pot> [at_ms] — the optional
# 7th column delays the command feed so buffer-transforming modes (FadeOut) get a
# painted default-swipe buffer to work on instead of dimming an all-black one.
BUILD="$T/psi-host"
GOLD="$BUILD/golden"
mkdir -p "$GOLD"
./mk_full_config.sh "$BUILD"
while read -r name cmd ms jumper ee pot at; do
  [ -z "$name" ] && continue
  "$BUILD/golden_full" --cmd "$cmd" --ms "$ms" --jumper "$jumper" \
    --eeprom "$ee" --pot "$pot" --at "${at:-0}" --out "$GOLD/$name.psig" 2>/dev/null
  if ! cmp -s "golden/$name.psig" "$GOLD/$name.psig"; then
    echo "GOLDEN MISMATCH: $name"
    python3 golden_compare.py "golden/$name.psig" "$GOLD/$name.psig" || true
    exit 1
  fi
done < golden_matrix.txt
echo "      $(wc -l < golden_matrix.txt | tr -d ' ') captures identical."
# The PSIPro-i2c environment (the I2C intake, no contract layer) is upstream's firmware with this
# fork's fixes: every native capture must come out of that build byte for byte as well. (The one
# row that is a contract line, contract_sparkle, is nothing to it.)
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -w -DPSI_NO_STRIP_LOOKS -DPSI_ENABLE_I2C -DPSI_NO_CONTRACT \
    -I native_mocks -I "$BUILD/config_full" -I ../../include -o "$BUILD/golden_i2c" golden_native.cpp
ni2c=0
while read -r name cmd ms jumper ee pot at; do
  [ -z "$name" ] && continue
  case "$cmd" in *'!'*) continue ;; esac
  "$BUILD/golden_i2c" --cmd "$cmd" --ms "$ms" --jumper "$jumper" \
    --eeprom "$ee" --pot "$pot" --at "${at:-0}" --out "$GOLD/i2c_$name.psig" 2>/dev/null
  if ! cmp -s "golden/$name.psig" "$GOLD/i2c_$name.psig"; then
    echo "GOLDEN MISMATCH on the PSIPro-i2c build: $name"
    python3 golden_compare.py "golden/$name.psig" "$GOLD/i2c_$name.psig" || true
    exit 1
  fi
  ni2c=$((ni2c + 1))
done < golden_matrix.txt
echo "      $ni2c native captures identical on the build without the contract layer."

# Set equality, both directions, between golden_matrix.txt's row names and
# test/host/golden/*.psig's basenames: the loop above only proves that every
# NAMED row's regenerated capture matches its committed twin — it says
# nothing about a matrix row with no committed golden (silently never
# diffed) or a committed .psig nothing in the matrix drives (a stale capture
# left behind by a renamed/deleted row, never regenerated or checked again).
matrix_names="$(awk 'NF{print $1}' golden_matrix.txt | sort -u)"
golden_names="$(cd golden && ls -1 *.psig | sed 's/\.psig$//' | sort -u)"
if [ "$matrix_names" != "$golden_names" ]; then
  echo "MATRIX/GOLDEN NAME MISMATCH (golden_matrix.txt rows vs test/host/golden/*.psig):"
  diff <(echo "$matrix_names") <(echo "$golden_names") || true
  exit 1
fi

echo "[6d] the stand-in looks"
# R1 is built without the six strip and hue looks (PSI_NO_STRIP_LOOKS, platformio.ini). A line
# naming one must draw the nearest look the build has, frame for frame: comet, chase and wipe are
# scan, twinkle is sparkle, gradient and colorcycle are solid in c=. Contract v1.4's three ids (core
# CA2): logic and projector are sparkle, and vu not pumped is meter (pumped, the beat moves its
# level: stage 6c's a_pumped_vu_* scenarios).
# (The golden binary, built above, is that build.)
frames() { python3 -c 'import sys; d=open(sys.argv[1],"rb").read(); sys.stdout.buffer.write(d[d.index(b"\nFRAMES\n"):])' "$1"; }
standin() {  # <look named on the wire> <look drawn> [committed golden of the look drawn]
  "$BUILD/golden_full" --cmd "!P*A:i=$1,c=ff0000" --ms 12000 --jumper front --eeprom 00,01,14 --pot 512 \
      --out "$GOLD/standin_$1.psig" 2>/dev/null
  if [ -n "${3:-}" ]; then want="golden/$3.psig"; else
    want="$GOLD/standin_$2.psig"
    "$BUILD/golden_full" --cmd "!P*A:i=$2,c=ff0000" --ms 12000 --jumper front --eeprom 00,01,14 --pot 512 \
        --out "$want" 2>/dev/null
  fi
  cmp -s <(frames "$want") <(frames "$GOLD/standin_$1.psig") || { echo "FAIL: i=$1 is not i=$2"; exit 1; }
}
standin comet scan; standin chase scan; standin wipe scan
standin twinkle sparkle
standin gradient solid; standin colorcycle solid
standin logic sparkle; standin projector sparkle; standin vu meter
# ...and the build still has the looks it keeps: rainbow is not solid there.
standin rainbow rainbow
if cmp -s <(frames "$GOLD/standin_rainbow.psig") <(frames "$GOLD/standin_solid.psig"); then echo "FAIL: rainbow drew as solid"; exit 1; fi
echo "      9 stand-ins identical to the looks they draw."

echo "[6b] upstream differential: Neil's PSIPro v1.7 and the fork on the same mocks"
# 102 scripted timelines (mode after mode, |timing, alwaysOn, rear jumper, brightness commands)
# through test/host/upstream-v1.7/PSIPro.ino and through src/main.cpp as each of the two
# environments builds it (with the contract layer; with the I2C intake and without it), and 447
# more through upstream and the I2C build, with an I2C command that lands inside a show() (every
# pair of modes). Each row states whether every show() must be identical or is a known,
# explained difference; either way a row that changes sides fails. The goldens above are captured
# from the fork itself; this is the stage that ties them to upstream.
bash diff_upstream.sh "$T" "$CXX_SAN"

echo "[6c] timeline scenarios: the firmware on the mocks, scripted wire timelines"
# src/main.cpp verbatim, a scripted timeline of wire lines, assertions on the frames show() latched
# and on the bytes written to Serial1. One scenario per process (the firmware keeps static state).
# Four builds. psi_timeline: the default environment (serial-only, the contract layer, no strip
# looks). psi_timeline_nocontract: the PSIPro-i2c environment (the I2C intake, no contract layer),
# with its own short scenario file. And two builds no environment links in R1, kept running here so
# that they can come back: psi_timeline_all (every look) and psi_timeline_i2c (the contract layer
# with the I2C intake, whose run adds the scenarios that feed a line through the TWI receive callback).
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    -DPSI_NO_STRIP_LOOKS \
    -I . -I native_mocks -I ../../include '-DWDP_FW="abcdef0"' test_timeline.cpp -o "$T/psi_timeline"
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    -DPSI_ENABLE_I2C -DPSI_NO_STRIP_LOOKS \
    -I . -I native_mocks -I ../../include '-DWDP_FW="abcdef0"' test_timeline.cpp -o "$T/psi_timeline_i2c"
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    -I . -I native_mocks -I ../../include '-DWDP_FW="abcdef0"' test_timeline.cpp -o "$T/psi_timeline_all"
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -w \
    -DPSI_NO_STRIP_LOOKS -DPSI_ENABLE_I2C -DPSI_NO_CONTRACT '-DTIMELINE_SCENARIOS="timeline_nocontract.inc"' \
    -I . -I native_mocks -I ../../include '-DWDP_FW="abcdef0"' test_timeline.cpp -o "$T/psi_timeline_nocontract"
for bin in psi_timeline psi_timeline_nocontract psi_timeline_all psi_timeline_i2c; do
  n=0
  list="$("$T/$bin" --list)"   # its own statement: set -e does not see a failure inside a for's word list
  for s in $list; do
    "$T/$bin" "$s" > "$T/scenario.out" 2>&1 || { cat "$T/scenario.out"; echo "FAIL: $bin $s"; exit 1; }
    n=$((n + 1))
  done
  [ "$n" -gt 0 ] || { echo "FAIL: $bin listed no scenarios"; exit 1; }
  echo "      $bin: $n scenarios ok"
done

echo "[6e] contract S9 as a property: hostile and random line streams, the frames measured"
# test_property.cpp: 50 hostile profiles x 8 rounds and 1500 random streams, each in a fresh copy
# of the firmware, as the default environment builds it (the one with the contract layer).
# Dark-to-lit onsets (at most 3 a second, never two inside 340 ms; on a native look's frames, the
# ones a contract edge led to), counted by seven observers of the brightest channel and three of
# luminance, and by the spec's own two-measure rule written out; changes of colour (never two
# inside 170 ms), by six, one of them at the core's own line (an LED at 4 levels); the regions of
# the panel (the whole, halves, quarters, bands: asserted in the profiles, measured in the random
# streams); nothing above the owner's brightness, dark after X, native after idle, a native command
# keeps the panel, no line writes into a native look, and the contract's light never stays on a
# panel it has given back.
for cfg in "-DPSI_NO_STRIP_LOOKS"; do
  # shellcheck disable=SC2086
  "$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -w $cfg \
      -I . -I native_mocks -I ../../include '-DWDP_FW="abcdef0"' test_property.cpp -o "$T/psi_property"
  "$T/psi_property" > "$T/property.out" 2>&1 || { cat "$T/property.out"; echo "FAIL: the S9 property does not hold"; exit 1; }
  sed 's/^/      /' "$T/property.out"
done

echo "[6f] the R2 fix's flash recoveries held to the code they replaced"
# test_r2fix_recoveries.cpp: each recovery drops the test of a ContractParams flag whose value is the
# default without it (v=, wd=, i=). The parser's side for every line, and L and M:v=show end to end.
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -w -DPSI_NO_STRIP_LOOKS \
    -I . -I native_mocks -I ../../include '-DWDP_FW="abcdef0"' test_r2fix_recoveries.cpp -o "$T/psi_r2fix_recoveries"
"$T/psi_r2fix_recoveries" | sed 's/^/      /'
test "${PIPESTATUS[0]}" -eq 0 || { echo "FAIL: a flash recovery of the R2 fix behaves unlike the code it replaced"; exit 1; }

echo "[7/9] scale-math oracle: the clean-room driver's scalers == FastLED 3.5.0 == the mock"
# include/FastLED.h replaced FastLED with a from-scratch WS2812 driver. The 31 goldens
# gate the firmware's STAGING against native_mocks/FastLED.h, NOT against that driver, so
# on their own they say nothing about the swap. This oracle is the bridge: it holds the
# driver's scale8 / scale8_video / nscale8x3_video / qmul8 to BOTH references over all
# 256*256 inputs -- equal to the mock means every golden transfers to the driver, equal
# to FastLED 3.5.0 means the panel sees what stock FastLED drew. Self-contained.
"$CXX_HOST" -std=c++17 -O1 -fsigned-char -Wall -Wextra test_scale_oracle.cpp -o "$T/psi_scale_oracle"
"$T/psi_scale_oracle"

echo "[8/9] HSV oracle: CE_RAINBOW (CHSV->CRGB) == FastLED 3.5.0 hsv2rgb_rainbow"
# The firmware's one CHSV call site (CE_RAINBOW, ContractPSI.h:216) is covered by no
# golden. If the driver's rainbow drifted from FastLED's, CE_RAINBOW's hue mapping -- and
# the Studio visualiser's JS parity vectors -- would drift with it. Full 256^3 cube plus
# the s=v=255 call-site sweep; a nonzero diff fails the suite (set -e).
"$CXX_HOST" -std=c++17 -O2 -fsigned-char -Wall -Wextra test_hsv_oracle.cpp -o "$T/psi_hsv_oracle"
"$T/psi_hsv_oracle"

echo "[9/9] REAL cross-compile (ATmega32U4 (SparkFun Pro Micro)) -- optional"
# THIS is the stage that makes "it compiles" a claim about the FIRMWARE rather than a claim
# about our mock. Stages 1-6 are host checks: they prove the contract logic, fuzz the
# parsers, gate the golden frames, and pin the board API against a HAND-WRITTEN MOCK -- and
# a mock is only ever as honest as its author.
# This one was not honest. The first real avr-gcc/xtensa build caught two things stages 1-3
# could never see, by construction:
#   * FastLED declares RGB as an ENUMERATOR of fl::EOrder, which name-hides a `struct RGB`.
#     Our shared core defined exactly that struct. Every plain use of the type failed to
#     compile on both FastLED boards. The mocks never modelled EOrder, so the type-check
#     passed happily.
#   * fill_column() is DEFINED in the PSI firmware but declared in no header, and our include
#     point sits above the definition. The mock DEFINED it, so the name was always in scope.
# (Both are fixed. The lesson is why this stage exists.)
#
# OPTIONAL because it needs PlatformIO and a ~200 MB toolchain. Skipped cleanly without it:
# stages 1-6 still run and still mean something -- just strictly less than they appear to.
PIO="${PIO:-$HOME/.platformio/penv/bin/pio}"
[ -x "$PIO" ] || PIO="$(command -v pio 2>/dev/null || true)"
if [ -z "$PIO" ] || [ ! -x "$PIO" ]; then
  echo "SKIP: PlatformIO not found, so NOTHING here was compiled for the real MCU."
  echo "      Stages 1-6 passed, but they only run against our host mocks."
  echo "      Install it and re-run for the real check:  pip install platformio"
  echo "      Or point this at an existing install:      PIO=/path/to/pio $0"
  PIO=""
fi
if [ -n "$PIO" ]; then
echo "using $PIO"
( cd ../.. && "$PIO" run -e PSIPro -e PSIPro-i2c )
echo "cross-compiles for the real MCU (ATmega32U4 (SparkFun Pro Micro)) OK"
echo "    BOTH configs built: PSIPro (serial-only, the contract layer) and PSIPro-i2c (the I2C"
echo "    intake, no contract layer) — sizes below."
echo "    (a successful LINK is not a bench test: this firmware has never been flashed.)"
echo
echo "    NOTE: this board's flash budget is the tight one — 28,672 B usable, and the"
echo "    stock upstream firmware already used 87.6% of it. The linker enforces the"
echo "    ceiling, so if this stage passes, both configs FIT — THAT is the invariant this"
echo "    stage exists to hold, not any specific byte count, which will keep moving as"
echo "    animations are added (stage 9b prints the sizes and holds them to their gates)."
echo "    The default build fits because of the codegen flags in platformio.ini, the"
echo "    PSI_NOINLINE outlining in src/contract/ContractPSI.h and PSI_NO_STRIP_LOOKS; the"
echo "    contract layer and the I2C intake do not fit together, so PSIPro-i2c is built"
echo "    without the contract layer (PSI_NO_CONTRACT). All 23 upstream modes ship in both."

echo "[9b] flash and stack gates"
# Flash: what the linker placed (text + data) against a ceiling below the board's 28,672 B, so the
# next change has room. Stack: the SOUND worst-case bound from stack_report.py (the linked ELF, not
# -fstack-usage) must leave this many bytes below the static data. A change that fails a gate needs
# a decision, not a smaller gate.
AVR_BIN="${AVR_BIN:-$HOME/.platformio/packages/toolchain-atmelavr/bin}"
gate() {  # <env> <max flash B> <min stack headroom B>
  elf="../../.pio/build/$1/firmware.elf"
  flash=$("$AVR_BIN/avr-size" "$elf" | awk 'NR==2 {print $1 + $2}')
  [ -n "$flash" ] || { echo "FAIL: no size for $1 (avr-size $elf)"; exit 1; }
  head=$(python3 stack_report.py --elf "$elf" --objdump "$AVR_BIN/avr-objdump" \
         | sed -n 's/^ *HEADROOM *\(-\{0,1\}[0-9]*\) B.*/\1/p')
  echo "    $1: flash $flash B (limit $2), sound stack headroom ${head:-none} B (floor $3)"
  if [ "$flash" -gt "$2" ] || [ -z "$head" ] || [ "$head" -lt "$3" ]; then echo "FAIL: $1 is over a gate"; exit 1; fi
  # No soft-float in the image (core CA1.3). One float expression anywhere in the firmware links
  # about 1.3 KB of it; this is the check on what was actually linked.
  syms="$("$AVR_BIN/avr-nm" "$elf")"
  [ -n "$syms" ] || { echo "FAIL: no symbols for $1 (avr-nm $elf)"; exit 1; }
  if echo "$syms" | grep -E ' (__(add|sub|mul|div|cmp|ge|le|gt|lt|eq|ne|unord)[sd]f[23]x?|__float(un)?[sd]i[sd]f|__fix(uns)?[sd]f[sd]i|__fp_[a-zA-Z0-9]+|floorf?|ceilf?)$'; then
    echo "FAIL: $1 links soft-float routines (above): something in the firmware uses floating point"; exit 1
  fi
}
gate PSIPro 28416 256
gate PSIPro-i2c 28160 128
fi   # PlatformIO present

echo "[9c] the Pro Micro images are byte-identical to the baseline (avr_identity.sh) -- optional"
if [ -n "$PIO" ]; then
  PIO="$PIO" ./avr_identity.sh
else
  echo "SKIP: needs PlatformIO"
fi

echo "[10] simavr: millis() rate per look, the show lifecycle, S9 on the wire, WS2812 waveform, CPU cost -- optional"
# The host mocks have an ideal clock and a free show(). These five probes run real AVR code in
# simavr (test/simavr/README.md): the firmware's millis() against Timer1 for each contract look,
# the firmware through a show, X, idle, a native take-over, a pulse, a watchdog expiry and a failed V (what the panel returns to
# depends on when upstream's loop samples its pattern state, so it is checked on the real timer
# too), the firmware under two hostile line streams with every frame decoded off the LED pin and
# its dark-to-lit onsets counted (the S9 gate sits in the real driver's show(), which the host
# suite only has a mock of), the WS2812 waveform on PD4, and the cost of the per-frame math.
# Each probe halts the simulated CPU when it is done; the timeouts are only an upper bound.
SIMAVR="${SIMAVR:-$HOME/.platformio/packages/tool-simavr/bin/simavr}"
if [ -n "$PIO" ] && [ -x "$SIMAVR" ]; then
  simrun() {  # <project> <seconds> <log> [simavr args...]: build, run until the timeout, clean the log
    p=$1; secs=$2; log=$3; shift 3
    ( cd "../simavr/$p" && "$PIO" run -s ) > "$log.build" 2>&1 || { cat "$log.build"; echo "FAIL: the $p probe did not build"; exit 1; }
    run_for "$secs" "$SIMAVR" -m atmega32u4 -f 16000000 "$@" "../simavr/$p/.pio/build/${SIMENV:-$p}/firmware.elf" \
      > "$log.raw" 2>&1 || true
    sed 's/\x1b\[[0-9;]*m//g; s/\.\.$//' "$log.raw" > "$log"
  }
  simrun millis 300 "$T/millis.txt"
  # 16 s a look, so 1 ms of millis() is 62 ppm and reading it twice is worth up to 125. The exact
  # credit measures inside that; 300 ppm is the gate (the contract's clock budget is 5000).
  # Section 11 (a 400-byte burst with no gap at 9600 baud loses no line): nothing reads the port
  # while a pass of loop() runs, and the 64-byte RX ring holds 66 ms of such a burst. The longest
  # pass in any look must stay under 20 ms.
  # (14 looks: v1.4's vu pumped at 120 BPM, redrawn every pass, is the fourteenth.)
  python3 ../simavr/check_millis.py "$T/millis.txt" --limit-ppm 300 --max-pass-us 20000 --looks 14
  # The same on the PSIPro-i2c build (the I2C intake, no contract layer): ten native modes.
  SIMENV=millis_i2c simrun millis 300 "$T/millis_i2c.txt"
  python3 ../simavr/check_millis.py "$T/millis_i2c.txt" --limit-ppm 300 --max-pass-us 20000 --looks 10
  simrun lifecycle 45 "$T/lifecycle.txt"
  python3 ../simavr/check_lifecycle.py "$T/lifecycle.txt"
  simrun gate 60 "$T/gate.txt" -o "$T/gate.vcd" -at "led=trace@0x2b/0x10"
  python3 ../simavr/check_gate.py "$T/gate.vcd" "$T/gate.txt"
  simrun wave 8 "$T/wave.txt" -o "$T/wave.vcd" -at "led=trace@0x2b/0x10"
  # 280 us: the latch time of the later WS2812B revisions, between frames sent in the same tick.
  python3 ../simavr/check_wave.py "$T/wave.vcd" --min-gap-us 280
  simrun bench 30 "$T/bench.txt"
  grep -q ' us=' "$T/bench.txt" || { echo "FAIL: the bench probe reported nothing"; exit 1; }
  grep ' us=' "$T/bench.txt" | sed 's/^/    /'
else
  echo "SKIP: needs PlatformIO and its simavr package:"
  echo "      pip install platformio && pio pkg install -g --tool platformio/tool-simavr"
fi

echo "[11] the ESP32 build against the same goldens and scenarios (PSI_MESH, 32 sections, every look)"
# The harnesses of stages 6 and 6c, built as the ESP32 image is: settings in the Preferences mock, lines through
# meshPush(), replies from meshSend. The goldens are the committed ones. What is left out is listed here by name, and
# only for needing the pot, the Pro Micro's serial port or its 16-section limit: anything else that differs is a bug.
MESH_FLAGS="-std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -w
    -DPSI_MESH -DPSI_SCORE_CAP=32 -I . -I native_mocks -I mesh_mocks -I ../../include"
# shellcheck disable=SC2086
"$CXX_SAN" $MESH_FLAGS '-DWDP_FW="abcdef0"' golden_native.cpp "$NODE_CONFIG" -o "$T/psi_golden_mesh"
# shellcheck disable=SC2086
"$CXX_SAN" $MESH_FLAGS '-DWDP_FW="abcdef0"' test_timeline.cpp "$NODE_CONFIG" -o "$T/psi_timeline_mesh"
cat > "$T/mesh_left_out.txt" <<'LEFT_OUT'
golden   mode15_alwayson                  the pot: a blank EEPROM (ff) takes the brightness from it
golden   mode02_alwayson                  the pot: a blank EEPROM (ff) takes the brightness from it
golden   mode19_alwayson                  the pot: a blank EEPROM (ff) takes the brightness from it
scenario the_pot_turned_mid_show_is_kept  the pot: the owner turns it during a show
LEFT_OUT
left_out() { awk -v k="$1" -v n="$2" '$1 == k && $2 == n {f = 1} END {exit !f}' "$T/mesh_left_out.txt"; }
ngold=0; nscen=0; nleft=0
while read -r name cmd ms jumper ee pot at; do
  [ -z "$name" ] && continue
  if left_out golden "$name"; then nleft=$((nleft + 1)); continue; fi
  "$T/psi_golden_mesh" --cmd "$cmd" --ms "$ms" --jumper "$jumper" \
    --eeprom "$ee" --pot "$pot" --at "${at:-0}" --out "$T/mesh.psig" 2>"$T/mesh.out" || { cat "$T/mesh.out"; echo "FAIL: $name"; exit 1; }
  if ! cmp -s "golden/$name.psig" "$T/mesh.psig"; then
    echo "GOLDEN MISMATCH on the ESP32 build: $name"
    python3 golden_compare.py "golden/$name.psig" "$T/mesh.psig" || true
    exit 1
  fi
  ngold=$((ngold + 1))
done < golden_matrix.txt
list="$("$T/psi_timeline_mesh" --list)"
[ -n "$list" ] || { echo "FAIL: psi_timeline_mesh listed no scenarios"; exit 1; }
for s in $list; do
  if left_out scenario "$s"; then nleft=$((nleft + 1)); continue; fi
  "$T/psi_timeline_mesh" "$s" > "$T/scenario.out" 2>&1 || { cat "$T/scenario.out"; echo "FAIL: psi_timeline_mesh $s"; exit 1; }
  nscen=$((nscen + 1))
done
echo "      $ngold captures identical, $nscen scenarios ok, $nleft left out:"
sed 's/^/        /' "$T/mesh_left_out.txt"
if [ "$nleft" -ne "$(wc -l < "$T/mesh_left_out.txt")" ]; then echo "FAIL: the list names a row or scenario that does not exist"; exit 1; fi

echo "[11b] the ESP32 build's own looks, modes 23 to 35 (looks_checks.py)"
# Not goldens: random() seeds most of them, so the checks are behaviours (each look draws and moves, events end on
# time, |seconds and always-on, addressing, the rear colours) rather than frames. PSI_MODE_LOG adds the firmware's mode
# changes on stderr, for the end times.
# shellcheck disable=SC2086
"$CXX_SAN" $MESH_FLAGS -DPSI_MODE_LOG '-DWDP_FW="abcdef0"' golden_native.cpp "$NODE_CONFIG" -o "$T/psi_mode_log_mesh"
python3 looks_checks.py "$T/psi_golden_mesh" "$T/psi_mode_log_mesh" "$T" > "$T/looks.out" 2>&1 \
  || { cat "$T/looks.out"; echo "FAIL: looks_checks.py"; exit 1; }
tail -1 "$T/looks.out"

echo "[12] the ESP32 image: PSIPro-qtpys3 built and checked (esp32_checks.sh) -- optional"
# Skipped, not downloaded, where the platform platformio.ini names is not installed: it and its tools are a few GB.
ESP32_PLATFORM="$(sed -n 's:^platform = .*/platform-espressif32/releases/download/\([0-9.]*\)/.*:\1:p' ../../platformio.ini)"
if [ -z "$ESP32_PLATFORM" ]; then echo "FAIL: platformio.ini names no ESP32 platform release"; exit 1; fi
esp32_installed() {
  for f in "${PLATFORMIO_CORE_DIR:-$HOME/.platformio}"/platforms/espressif32*/platform.json; do
    grep -qsF "\"version\": \"$ESP32_PLATFORM\"" "$f" && return 0
  done
  return 1
}
if [ -n "$PIO" ] && esp32_installed; then
  ( cd ../.. && "$PIO" run -e PSIPro-qtpys3 ) > "$T/esp32_build.log" 2>&1 || { cat "$T/esp32_build.log"; echo "FAIL: PSIPro-qtpys3 did not build"; exit 1; }
  grep -E '^(RAM|Flash):' "$T/esp32_build.log" | sed 's/^/      /'
  # The build goes by what is in a source and leaves the image alone when only its date changed; esp32_checks.sh goes by
  # dates. The build above has just said that the image is this tree's.
  touch ../../.pio/build/PSIPro-qtpys3/firmware.bin
  ./esp32_checks.sh
  "$T/psi_update_core" ../../.pio/build/PSIPro-qtpys3/firmware.bin
  "$T/psi_update_core" ../../.pio/build/PSIPro-qtpys3/firmware.factory.bin refused
else
  echo "SKIP: needs PlatformIO and the ESP32 platform $ESP32_PLATFORM: pio pkg install -e PSIPro-qtpys3"
fi

echo "[R2 review] the independent review of the R2 line (0e87a91..be6e9d2), 2026-11-21"
# REVIEW FINDINGS, not the layer's own tests. Last, so that every stage above has run first. The
# differential (review_r2_differential.cpp) holds the two flash recoveries to R1's code and passes.
# The scenarios (review_r2.inc, through test_timeline.cpp) and the profiles (review_r2_profiles.inc,
# through test_property.cpp's observers) each FAIL until the finding they name is fixed; the
# controls among them (R1's looks under the same lines) pass. The suite fails here while any
# finding is open.
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -w -DPSI_NO_STRIP_LOOKS \
    -I . -I native_mocks -I ../../include '-DWDP_FW="abcdef0"' review_r2_differential.cpp -o "$T/psi_review_diff"
"$T/psi_review_diff" > "$T/review_diff.out" 2>&1 || { cat "$T/review_diff.out"; echo "FAIL: a flash recovery behaves unlike R1"; exit 1; }
sed 's/^/      /' "$T/review_diff.out"
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -w -DPSI_NO_STRIP_LOOKS \
    -I . -I native_mocks -I ../../include '-DWDP_FW="abcdef0"' '-DTIMELINE_SCENARIOS="review_r2.inc"' test_timeline.cpp \
    -o "$T/psi_review_timeline"
"$CXX_SAN" -std=gnu++17 -O1 -fsigned-char -fsanitize=address,undefined -fno-sanitize-recover=all -w -DPSI_NO_STRIP_LOOKS \
    -I . -I native_mocks -I ../../include '-DWDP_FW="abcdef0"' '-DPROPERTY_PROFILES="review_r2_profiles.inc"' test_property.cpp \
    -o "$T/psi_review_property"
open_findings=0
list="$("$T/psi_review_timeline" --list)"
[ -n "$list" ] || { echo "FAIL: psi_review_timeline listed no scenarios"; exit 1; }
for s in $list; do
  if "$T/psi_review_timeline" "$s" > "$T/review.out" 2>&1; then echo "      ok    $s"
  else sed 's/^/      /' "$T/review.out"; open_findings=$((open_findings + 1)); fi
done
if PROPERTY_STREAMS=0 "$T/psi_review_property" > "$T/review_property.out" 2>&1; then echo "      ok    the review's profiles"
else sed 's/^/      /' "$T/review_property.out"; open_findings=$((open_findings + 1)); fi
if [ "$open_findings" -ne 0 ]; then echo "FAIL: $open_findings R2 review check(s) fail: open findings (test/host/review_r2.inc)"; exit 1; fi
echo "      every R2 review finding is closed"
