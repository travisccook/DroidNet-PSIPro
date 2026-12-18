# Bench record: the ESP32 PSI on the WCB mesh

**Status: started 2026-12-17.** A #5426 is in the droid's front PSI. Rows 1.2, 3.1, 3.2, 3.4 to 3.6, 6.1 and 6.1a passed; parts 1 and
2 on the panel itself are still open. No Pro Micro image of this fork has run on a PSI Pro (`docs/BENCH_R1.md` and
`docs/BENCH_R2.md` are not run either), so step 2 tests the fork as well as the port. Until every row has a result, the
rest of what is said about the ESP32 build comes from tests on a computer and the compiler. **No ESP32 image is released
before this list has passed.**

Work from top to bottom. Stop at a failure that the later rows depend on.

## What you need

- A bare PSI Pro, not in a droid. A 5 V supply rated for 3 A, a voltmeter, a phone for videos.
- A QT Py ESP32-S3 #5426. The #5700 is not being tested (decided 2026-12-18): see row 7.1.
- For each: a Schottky diode of 1 A or more, for example a 1N5817, in the wire from the PSI's +5 pin. The band
  points to the QT Py. This is Adafruit's instruction for a supply on that pin; it is not tested here. The jumper on the back of
  the QT Py stays open.
- A mesh with at least one WCB, firmware 7.1.2, and its USB port. A second WCB for row 5.1.
- For row 2.2, a PSI with Neil Hutchison's original firmware to compare with.
- `docs/ESP32_SETUP.md` for the wiring, the flash and the settings. `docs/MESH_UPDATES.md` for the updates.

The images, from a clean checkout:

```bash
pio run -e PSIPro-qtpys3 -e PSIPro-qtpys3-rollbacktest
```

They are `.pio/build/PSIPro-qtpys3/firmware.bin` and `.pio/build/PSIPro-qtpys3-rollbacktest/firmware.bin`. The second is for rows
6.2 and 6.8 only. Never ship it.

For an update the version has to change, so that you can tell the two apart. Build the second good image from another
commit. `mesh` shows the version after `fw=` and the slot after `slot=`.

In the rows, `5` is the PSI's number. Lines that start with `;` or `?` go to the WCB's USB port, all others to the PSI's own
USB port.

**Power.** This list is for the wiring **with the diode**. Do not work through it without one: USB and the PSI's supply are
connected together in many rows.

- The LEDs run on the PSI's supply only. On USB alone the QT Py runs and the panel is dark. That is right.
- Switch on the PSI's supply first, then plug in USB. Unplug USB before you switch the supply off.
- Where a row says **cut the PSI's power**, its USB cable has to be out. With USB in, the QT Py runs on.

**Brightness:** 20, as a fresh board has it, until part 1 has passed. Anything brighter only on the 3 A supply.

Record for each row: pass or fail, what was seen, the commit (`fw=`) and which QT Py. A short video helps.

| | |
| --- | --- |
| Date | 2026-12-17 |
| Commit | db231d9 |
| QT Py (#5426 or #5700) | #5426 |
| WCB firmware | |

## 1. Power, first flash, colours

| # | Step | Expect | Result |
| --- | --- | --- | --- |
| 1.1 | Pro Micro out, PSI powered as in the droid. Measure the +5 header pin you will use to GND. For the record, also the socket's RAW and VCC to GND | The +5 pin is about 5 V, and not above 5.5 V. VCC is probably the same and RAW probably dead; the wiring needs neither | +5: &nbsp; RAW: &nbsp; VCC: |
| 1.1a | Only if the four extra pins are fitted: measure the socket's A3 and A2 to GND, and check with the meter that the QT Py's MI and MO are not joined | Both about 0 V, and no bridge. If not, leave MI and SCK off | A3: &nbsp; A2: |
| 1.2 | Flash the QT Py over USB, outside the PSI. Press Reset, open the USB port, type `mesh` | `mesh: off, it needs a password: mesh pw <password>`, then `name=PSIFront role=front`, the commit, `slot=app0` | Pass, #5426, 2026-12-17: `fw=db231d9 board=qtpys3 slot=app0`, the rest as expected |
| 1.3 | Before the first power-up, all power off: look at the diode, or use the meter's diode test. Then fit the QT Py, **no USB**, switch on the PSI's supply, and measure GND to the QT Py's 5V pin | The band is toward the QT Py. The pin is a few tenths of a volt below 5 V. **0 V: switch off. The diode is the wrong way round, or the wire has no contact** | 5V pin: |
| 1.4 | The PSI's supply on, still no USB | The swipe runs, dim: 20 of 255 | |
| 1.5 | Plug in USB, with the supply still on. `!P*A:i=solid,c=ff0000`, then `c=00ff00`, then `c=0000ff`, then `!**M:v=idle` | Red, green, blue, in that order. All 48 LEDs lit, none wrong. Then the swipe | |
| 1.6 | Look closely at the swipe and at each solid colour for a minute | No flicker, no stray pixel. If there is: the data line is 3.3 V into 5 V LEDs, so add a level shifter (SN74LV1T34 or 74AHCT1G125) and repeat | |
| 1.7 | `2P10`. Unplug USB, switch the PSI's supply off and on, plug USB in. Then `2P20` | Still at 10 after the restart. Then 20 | |
| 1.8 | Scope, if there is one: the data line | At least 280 µs low between two frames | |

## 2. Native modes

| # | Step | Expect | Result |
| --- | --- | --- | --- |
| 2.1 | `0T1` to `0T21`, `0T92` and `0T22`, one by one | Each mode draws, none stops or crashes the board | |
| 2.2 | The same beside the original firmware, without `0T22` (a mode of this fork) | The same pictures at the same speed, front colours. The README lists the few differences that are meant | |
| 2.3 | `psi role rear`, then `0T9` and `5T5`, then `4T1` | Rear colours at once. Address 5 works, address 4 does nothing | |
| 2.4 | `psi role front`. A mode is running: **close the terminal**, then **pull the USB cable**. The PSI's supply stays on | The animation goes on both times, without a stop or a stutter | |
| 2.5 | Start it on the PSI's supply, with no USB at all. Leave it for 10 minutes | It starts by itself and runs | |

## 3. The mesh

| # | Step | Expect | Result |
| --- | --- | --- | --- |
| 3.1 | `mesh pw`, `mesh oct`, `mesh q`, `mesh id 5`, `mesh restart`; then `mesh`. Use a number above the WCB count | `mesh: up`, `pw=set`. The password is nowhere on the screen | Pass, 2026-12-17, #5426 in the droid's front PSI, number 4: `mesh: up`, `pw=set`, `oct=22:55`. The password went in by script and was not shown |
| 3.2 | `?WDP,LIST` after a minute, then `?WDP,5` | `PSIFront`, platform `client`. The detail shows the commit, `qtpys3` and `droidnet.contract contract.1.4 psi.front` | Pass: in the WDP list as 4 `PSIFront`, `db231d9`, `qtpys3`, caps `droidnet.contract contract.1.4 psi.front`, under a minute after the restart |
| 3.3 | `;wPSIFront,4T5`, then `;wPSIFront,4T1` | Mode 5, then the swipe | |
| 3.4 | `;w5,#PSI`, then `;w5,#PSZQ` | `#PS:INFO ver=... board=qtpys3 slot=app0`, then `#PS:NODE id=5 name=PSIFront role=front ...` | Pass (board 4): `#PS:INFO ver=db231d9 board=qtpys3 slot=app0`, then `#PS:NODE id=4 name=PSIFront role=front ch=1 q=3`, each within 20 ms. The Signal Booster's `/api/wcb/command` does not take them as answers and reports a timeout; they are in its log |
| 3.5 | `;w5,#PSR` | The board restarts and is back on the mesh | Pass (board 4): the QT Py's USB port dropped and came back; it answered `#PSI` again 15 s later |
| 3.6 | `;w5,!PFQ:r=0` | `!PFq:ver=1.4,rel=2,cap=32,n=0,ok=0,bpm=0` | Pass (board 4): `!PFq:ver=1.4,rel=2,cap=32,n=0,ok=0,bpm=0` |
| 3.7 | `mesh name MyPSI`, then `psi role rear`, then `mesh` | `name=MyPSI role=rear`: **a name of your own stays when the role changes** | |
| 3.8 | `mesh name PSIRear`, then `psi role front`, then `mesh` | `name=PSIFront role=front`: a default name goes with the role | |
| 3.9 | Two PSIs on one mesh, front and rear, each with its own number: `0T5`, `4T6`, `5T1` sent to all from a WCB | Both, then only the front, then only the rear | |

## 4. Looks and shows

Make the lines of a 32-section show, for board 5:

```bash
python3 - <<'PY'
from binascii import crc_hqx
k = 0
print(";w5,!**M:v=show")
for n in range(32):
    line = f"P*A:i=solid,c={('ff0000', '00ff00', '0000ff', 'ffffff')[n % 4]},at={n * 4}"
    k ^= crc_hqx(line.encode(), 0xFFFF)
    print(";w5,!" + line)
print(f";w5,!P*V:n=32,k={k:04x}")
print(";w5,!PFQ:r=0")
PY
```

| # | Step | Expect | Result |
| --- | --- | --- | --- |
| 4.1 | Live looks, each as `;w5,!P*A:i=<look>,c=00ff00`: `solid`, `pulse`, `scan`, `sparkle`, `rainbow`, `meter`. Then `;w5,!**M:v=idle` | Each look draws. Then the swipe | |
| 4.2 | Paste the 35 lines into the WCB's terminal in one go | The swipe stays. The answer: `cap=32,n=32,ok=1` | |
| 4.3 | `;w5,!**C:bpm=120,bpb=4,beat=0` | Red, green, blue, white by turns, a new colour every 2 s, for 64 s | |
| 4.4 | `;w5,!P*X`, then `;w5,!**M:v=idle` | Dark, and it stays dark. Then the swipe | |
| 4.5 | 4.2 again with one colour line left out | `n=0,ok=2`: refused, and the swipe stays | |
| 4.6 | The six looks the Pro Micro image has no room for, as in 4.1: `comet`, `chase`, `wipe`, `gradient`, `colorcycle`, `twinkle` | Each draws as itself. None looks like `scan`, `sparkle` or `solid` | |

## 5. An hour under traffic

| # | Step | Expect | Result |
| --- | --- | --- | --- |
| 5.1 | An animated mode for an hour, with heartbeats and commands between two WCBs all the time. Then `mesh` | No flicker, no stop, no restart. `lost: lines=0 answers=0`. The mesh is still up | |
| 5.2 | During that hour, the PSI's supply on all the time: close its USB port, unplug the cable, plug it in and open the port again | The animation never stops | |

## 6. Updates over the mesh

`U` is `python3 scripts/relay_update.py <port of the WCB> 5 <image>`. Write down what it prints.

| # | Step | Expect | Result |
| --- | --- | --- | --- |
| 6.1 | `U` with a good image of another commit | The panel goes dark. `Sent ... in ... min ... s`. Then `DONE`, the new version and the other slot. All settings are kept. **Write down the time** and how often it went back | Pass, 2026-12-17, board 4 (#5426), from `db231d9` (app0) to `49285b0` (app1), sent with the Signal Booster's `tools/mesh_ota_send.py` on c2-body through WCB 1. Time: **437 s** in all, the data 389 s, about 11 losses resent between 300 and 460 KB. It did not go back. Settings kept: `mesh: up`, id 4, `oct=22:55`, `pw=set` |
| 6.1a | During 6.1, the PSI's own USB port open in a terminal that connects again by itself after the restart (`pio device monitor`) | `update: new firmware confirmed`. **Write down how many seconds after the script's `It runs ...` it comes.** Expected: 0, or before it, because the script's `#PSI` ends the trial. A line printed before the terminal was back is lost: write that down | Pass: `update: started` 16:33:03, `update: complete, restarting` 16:39:28, `update: new firmware confirmed` 16:39:36. Seconds: **8 after the restart**. The sender was `mesh_ota_send.py`, which prints no `It runs` |
| 6.2 | A restart during the trial: `U` with the rollbacktest image, whose trial lasts the whole 30 s (the first command from the mesh ends a good image's). After the restart, open the PSI's USB port at once and type `mesh restart` | Refused: `ERROR new firmware is on trial, try again in 30 s`. After the 30 s the old version is back | |
| 6.3 | Other firmware: `U` with the `firmware.bin` of any other ESP32-S3 program, and `--marker` with a text that is in that file | Without `--marker` the script refuses the file. With it, the image is sent, the board refuses it at the end, and the old version runs on | |
| 6.4 | Load a show (4.2), then `;w5,!P*X`. Then `U` with a good image | The script sends idle first, so the update works | |
| 6.5 | `U`, and press Ctrl-C at about 50 %. Then `U` with the same image again, to the end | The old firmware runs on and the panel comes back. **The second try works** | |
| 6.6 | The PSI's USB cable out. `U`, and cut the PSI's power at about 50 %. Power on, then `U` again | The old firmware starts. The second try works | |
| 6.7 | The PSI's USB cable out. `U`. Right after the script says `The whole image is there`, cut the power of every WCB. 10 to 20 s later cut the PSI's power too. Switch everything on, ask `;w5,#PSI` | The old version runs. If the new one does, it had heard a WCB before they were off: try again | |
| 6.8 | The PSI's supply on, then its USB plugged in and open in a terminal. `U` with the rollbacktest image | The new image never joins the mesh. After 30 s the old version is back by itself. The script says `FAILED` | |
| 6.9 | Right after the script says `The whole image is there`, cut the power of every WCB, the one on USB too. Wait a minute, switch them on, ask `;w5,#PSI` | The old version runs. If the new one does, it had heard a WCB before they were off: try again. The script has lost its WCB by then and says `NOT KNOWN` | |
| 6.10 | Unplug the WCB's USB cable at about 50 % | The script says the port failed. The panel comes back within about 30 s, with the old version | |

## 7. The other board, then the dome

| # | Step | Expect | Result |
| --- | --- | --- | --- |
| 7.1 | The other QT Py: rows 1.2 to 1.7, 2.1, 3.1 to 3.4, 4.2, 4.3, 6.1 and 6.8 | The same, with the same image | Not tested: only #5426 boards are used (decided 2026-12-18) |
| 7.2 | Both PSIs in the closed dome, on the droid's power, no USB: `;w<number>,#PSI` to each, 20 times | An answer every time. Note the distance to the nearest WCB | |
| 7.3 | One update to each, dome closed | `DONE` both times. Note the time | Time: |
| 7.4 | An hour of a show or animated modes, dome closed | No stop, no flicker. Feel the board, or measure it: warm is fine, too hot to touch is not. Nothing has worked loose | |

## When it has all passed

Change the status at the top of this file and of `docs/ESP32_SETUP.md`, `docs/MESH_UPDATES.md`, `README.md` and
`DROIDNET_FORK.md`. Change `STATUS` and `TESTED` in `scripts/esp32_release.sh`, commit, and then make the release images with it.
