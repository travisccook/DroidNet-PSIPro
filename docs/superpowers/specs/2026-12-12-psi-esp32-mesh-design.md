# PSI Pro on an ESP32-S3, on the WCB mesh: stage 1 design

Date: 2026-12-12 · Status: approved by the owner 2026-12-12, with updates through the WCB relay, as on the
Flthy, not over Wi-Fi

## Why

The Pro Micro is full: the default image is 28,372 B against a gate of 28,416 B. Lighting features have been cut or
shrunk to fit it: six looks draw as stand-ins and a show holds 16 sections where the other boards hold 32. An
ESP32-S3 in the same socket removes that limit and lets each PSI join the WCB mesh by itself, with no serial line.

Two images are maintained from here on:

| Image | For | Promise |
| --- | --- | --- |
| **Pro Micro** (`PSIPro`, `PSIPro-i2c`) | Owners who keep the original controller | What it does today. Fixes, and shared-core updates that fit. No new looks |
| **ESP32** (`PSIPro-qtpys3`) | Owners who convert | Everything the contract offers, the mesh, updates over the mesh |

## Goals

1. Everything the PSI does today works on the ESP32: all native modes, the `<addr>T` / `D` / `A` / `xPy` commands,
   contract v1.4.
2. Commands arrive over the WCB mesh. Each PSI is its own node.
3. The six cut looks (comet, chase, wipe, gradient, colorcycle, twinkle) draw as themselves, and a show holds 32
   sections.
4. Firmware updates over the mesh, through a WCB, in a form DroidNet Signal Booster can drive, with automatic rollback.
5. One prebuilt image that anybody can flash and set up without compiling.
6. The Pro Micro images do not change by a byte in this work.

## Not in stage 1

- Real `logic` and `projector` looks, a safety gate for each region, coloured swipe or cylon (stage 2; the last two
  need a contract change on all three boards).
- Commands over the socket's serial or I2C pins. They carry 5 V logic and the ESP32 takes 3.3 V.
- The brightness pot and the front/rear jumper. Both become settings. (A pot needs a divider and a wire.)
- Signal Booster's own changes. They are listed under "Signal Booster" and get their own spec in that repository.

## What would make this a failure

- A fix that reaches one image and not the other without anybody noticing.
- A bad update that leaves a PSI dead inside a closed dome.
- A panel that comes up at full brightness on a fresh board, or on USB power.

## Approaches considered

1. **One codebase, two builds. Chosen by the owner.** Shared animations, contract and tests; the parts tied to a
   chip are switched by target. Cost: every change is checked against both.
2. **A separate ESP32 repository.** Cleaner to start; every fix is then made twice.

## Hardware

Adafruit QT Py ESP32-S3: **#5426** (8 MB flash) or **#5700** (4 MB flash, 2 MB PSRAM). Same size and pins.

| PSI Pro | QT Py pin | GPIO |
| --- | --- | --- |
| A +5 pin of the SERIAL or I2C header, by a wire | 5V through a Schottky diode, or the BAT pad (below) | - |
| Socket: GND, beside RAW | GND | - |
| Socket: 4 (LED data) | TX | 5 |

Four more header pins may be fitted only to hold the board: A2 and A3 (on ground), MI and SCK (on the socket's A3 and A2,
unused). The firmware must never drive GPIO 9, 8, 37 or 36. No other pin is fitted: MO would land on VCC, 3V on reset.

- **Open, 2026-12-12:** the 5 V can go to the BAT pad on the back instead, which has a diode on the board. The owner
  decides with the board in hand. Both ways are in `docs/ESP32_SETUP.md`.
- **Added after the Task 8 review, 2026-12-12:** a Schottky diode of 1 A or more (a 1N5817, for example) in the 5 V wire
  to the 5V pin, band toward the QT Py, because that pin is also USB's 5 V output and would otherwise feed the
  PSI and the droid's 5 V wiring. This is Adafruit's instruction, not tested here. The jumper on the QT Py's back stays
  open.
- **Changed 2026-12-12:** the 5 V comes by a wire from a +5 pin of the PSI's SERIAL or I2C header, not from RAW. The first
  draft of the PSI's back board joins +5 to VCC and shows nothing on RAW (MaxStang's build log on astromech.net, post
  539528). The boards that were sold were not checked. The firmware is the same either way.
- LED data is 3.3 V into 5 V LEDs, slightly under the WS2812 spec. If the bench shows flicker, add a level shifter
  (SN74LV1T34 or 74AHCT1G125) in the data line.
- The QT Py has no mounting holes and two pins do not hold it well, so it gets the four extra pins and a clip or tape.

## Code structure

Chip-specific code moves behind small functions, each with an AVR and an ESP32 body. The AVR bodies are the code
there today.

| Part | Pro Micro | ESP32 |
| --- | --- | --- |
| LED output (`include/FastLED.h`) | The bit-bang driver, unchanged | ESP-IDF's RMT driver with DMA, so radio interrupts cannot corrupt a frame. Same `show()`, same gate hook, at least 280 us low between frames |
| Saved settings (the three `EEPROM` cells) | `EEPROM` | NVS |
| Front or rear (`psiJumperOpen()`) | The jumper | A saved setting |
| Brightness source | Pot or saved value | Saved value |
| Command intake | `Serial1` (or I2C) | The mesh queue, and the USB console |
| Announce and `Q` reply | WDP lines on the serial port | WDP advert and a command on the mesh |
| `cli()` / `SREG` in `contractFrameScale()` and `serialEvent()` | As today | Nothing: parsing and drawing all run on one task |

Animations and colour maths are shared, so the existing frame captures and maths tests cover both builds up to the
point where a frame is handed to the driver. They run on a mock and prove nothing about either driver, so the ESP32
driver gets its own tests (see "Checks"). The library named FastLED is not used.

**`contract_core.h` is not edited here.** It is shared byte for byte with the other two forks.

The ESP32 build leaves out `PSI_NO_STRIP_LOOKS`, sets `PSI_SCORE_CAP=32` and so announces `contract.1.4`.

## Behaviour on the ESP32

### Commands from the mesh

- Greg Hulette's **WCB_Client** library (1.20.0, pinned to a commit), as in the Flthy port. It follows the mesh when
  it changes channel, which the HoloLifter's own mesh library does not.
- Its callback runs on the Wi-Fi task. It copies the line into a queue and returns; `loop()` takes lines off the
  queue and gives each to the existing `parseContract()` or `parseCommand()`. The queue class comes from the Flthy
  port (`src/mesh/line_queue.h`).
- The queue holds **48 lines** of 104 bytes, so a full 32-section show sent in a burst fits. A full queue refuses the
  newest line and counts it. The contract's verify step (`V`) already catches a missing line.
- Front answers to address 4 and `!PF`, rear to 5 and `!PR`, both to 0 and `!P*`, as today.

### The `Q` reply

The board sends the reply it builds today as a mesh command, `;S0!PFq:...`, to one WCB, which passes it out of its
USB port to Signal Booster. `r=<n>` names that WCB. `r=0` meant "the WCB I am wired to"; here it is the sender of the
query. No reply is ever broadcast.

### Identity

The board advertises four things:

| Field | Value | Used for |
| --- | --- | --- |
| Type | The board's name, default `PSIFront` or `PSIRear` | `;wPSIFront,...`: a WCB matches this exactly, apart from case |
| Firmware | The commit | Showing the version |
| Hardware | `qtpys3` | Choosing the image, together with the tag below |
| Tags | `droidnet.contract contract.1.4 psi.front` (or `psi.rear`) | What it is, whatever the owner named it |

The wired Pro Micro keeps announcing `PSI Front` / `PSI Rear`. A mesh name cannot contain a space, so the two differ,
and Signal Booster must recognise a mesh PSI by its tag. The Flthy port also says `qtpys3`, so hardware alone never
selects an image.

### Brightness

A fresh board starts at **20 of 255**, the value the firmware already uses as its default. `2P<n>` sets and saves it
and `3P<n>` sets it for now, both capped at 200 as today. `1P0` ("use the pot") is ignored, because an unconnected
pin reads as noise. With the diode (Hardware, above) USB does not light the panel. Without it USB can, and then the
README's warning holds: 20 or less.

### Setup

Settings live in NVS, so one image serves everyone. The commands are the HoloLifter's, typed on the USB console
(115200 baud), plus one:

    mesh pw <password>      the mesh is off until this is set
    mesh oct <hh> <hh>      MAC octets 2 and 3
    mesh q <n>              number of WCBs
    mesh id <1-19>          this board's number; the mesh is off until this is set
    mesh name <alias>       default PSIFront or PSIRear
    psi role front|rear     default front; sets the default name

There is no default number, because two boards with the same number get the same radio address. The console says what
is missing. A number above the WCB count works once the WCBs have learned the board, which they do by default
(`?WDP,AUTOJOIN`); the README says so.

Any other line on the console that starts with a digit or `!` runs as a PSI command, for the bench. Passwords are
never printed back.

Over the mesh the board takes only what a closed dome needs, with the prefix `#PS` where the HoloLifter has `#HL`:
`#PSI` (firmware, board, slot), `#PSZQ` (node settings, no secrets) and `#PSR` (restart). The answers to `#PSI` and `#PSZQ` go to the WCB
that asked, wrapped in `;S0` like the `Q` reply. The HoloLifter broadcasts its answers; this board does not, so it
has no `mesh reply` setting. Number, name and role are USB only: a broadcast would give both
PSIs the same one.

### Updates through the WCB relay

Signal Booster writes the new image to a WCB's USB port as `?OTA,BEGIN|DATA|END|ABORT` lines. That WCB passes it over the
mesh to the PSI, which writes its spare slot and answers with how far it has got. This is the WCB firmware's own
protocol, unchanged; WCBs need no new firmware. Greg's Wizard is not involved. The board never leaves the mesh and
stores no Wi-Fi details.

The board does the receiving side, as `WCB_OTA.cpp` (7.1.2) does:

- Packets: BEGIN 20, DATA 21, ACK 22, END 23, ABORT 24. A 55-byte control packet, and a 243-byte data packet with 192
  bytes of firmware. They arrive through WCB_Client's `onRawPacket` and are answered with `sendRawPacket`.
- The Wi-Fi task only queues a packet (12 slots). `loop()` writes the flash.
- Only the next expected piece is written. Every data packet is answered with the current position, so the sender can
  go back after a loss.
- BEGIN is refused, and nothing is written, for a wrong password, target or chip (it must be 1, ESP32-S3), an image too
  big for the slot, while a show is armed, or while the running image is still on trial.
- END switches images only if the whole image arrived, its built-in checksum is right, and it carries this firmware's
  marker. The Flthy image runs on the same chip, so the chip check alone would let it through.
- 30 seconds with no packet ends the session. Any failure leaves the running firmware in place.
- The panel is dark during an update, and shows and modes wait until it ends.

After the restart the new image must hear another mesh node **within 30 seconds**, as on the HoloLifter. If it does not,
or if it crashes before that, the board goes back to the previous image by itself. So a WCB must be on and in range.

A 1 MB image is about 5,500 packets. At the pace the WCB's USB port allows that is roughly 2 to 3 minutes, to be
measured.

**Not the HoloLifter's and HoloFan's route.** Those two join Wi-Fi and take the image over HTTP. Moving them to the relay
would be separate work in their repositories.

### Flash layout

Two app slots of 1,920 KB and the settings, inside 4 MB, with the standard ESP32 bootloader. One image then runs on
both QT Py versions. The board's default layout is not used: it brings Adafruit's own bootloader, and rollback
depends on a bootloader built for it. The current WCB test build is about 900 KB.

The first flash is over USB. Every later one can go through the relay.

## Signal Booster

Separate work in that repository, needed before an owner sees the benefit:

1. **Update a mesh node.** One feature for the PSI and the Flthy, as the Flthy design describes: a device number, a relay
   WCB, and an image with its manifest. It picks the image by the hardware name and the `psi.*` tag together.
2. **Route a show to a mesh node.** A route today is a WCB and one of its ports; a PSI on the mesh is neither. Find
   it by its `psi.front` / `psi.rear` tag.
3. **Offer the six looks and 32 sections** to a PSI that announces `contract.1.4`. `looks.js` now assumes no PSI has
   them.

Until 2 is done a show can still be sent by hand, or with `!P` lines broadcast on the mesh.

## Checks

Before hardware:

- `test/host/run.sh` stays green. The host suite already runs the all-looks build; the 32-section table is added.
- **Pro Micro images byte-identical** to `main` before this work, built with the same commit string. This runs after
  every task.
- The ESP32 image builds, fits its slot with 20% spare, and contains no serial or I2C command intake.
- ESP32 driver, on the host: the bytes sent for a frame (colour order, brightness scaling), a held frame sends
  nothing, and the low time between frames. The waveform itself is checked on the bench.
- New host tests: the queue, the settings commands, reply routing, role and brightness defaults, and the update
  receiver: lost, repeated and out-of-order packets, every refusal, and the marker.

On the bench, on a bare PSI, in this order:

1. 5 V path and diode measured. Board boots on USB; on the PSI's supply the panel is dim and the colours are right.
2. Native modes against the original firmware.
3. Joins the mesh and shows in `?WDP,LIST`; `;wPSIFront,4T5` runs.
4. Live looks, then a 32-section show with verify, then the six looks.
5. An hour of animation under mesh traffic with no flicker.
6. Update through a WCB, timed; then a wrong image (refused), power pulled mid-upload (old image runs), and an image that never
   joins the mesh (rolls back).
7. Both QT Py versions. Then in the closed dome: mesh range, heat.

No image from this fork has run on a real PSI yet, so step 2 tests the fork as well as the port.

## Left to the builder

File names, the order of tasks, how the marker is embedded, the RMT details, and how the board definition overrides
Adafruit's layout.
