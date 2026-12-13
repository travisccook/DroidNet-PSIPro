# Prebuilt firmware — DroidNet PSI Pro fork

Ready-to-flash images built from this repo at commit `ddcaf71`, for flashing through the
DroidNet **Flash** tab. Details (sha256, sizes) are in [`manifest.json`](manifest.json).

> **NEVER FLASHED TO HARDWARE.** Compiles cleanly; same format and flash path as the earlier
> images, which were verified against DroidNet's flasher logic. Bench-test before field use.

Target: SparkFun Pro Micro — **ATmega32U4 @ 16 MHz**.

| File | Variant |
| ---- | ------- |
| `DroidNet-PSIPro-atmega32u4-serial-ddcaf71.hex` | Serial-only (default, recommended) |
| `DroidNet-PSIPro-atmega32u4-i2c-ddcaf71.hex` | I2C intake enabled (opt-in) |

- **Serial-only** is the default. The upstream I2C intake is disabled because the TWI
  interrupt renders from interrupt context and, with stock FastLED, could re-enter itself.
- **I2C** restores upstream I2C/JawaLite intake with an interrupt-safe (SREG-masked) render.
  Flash it only if you drive the PSI over I2C.
- Both send the **WDP device announce** to the WCB every 25-30 s:
  `@WDP1 {"type":"PSI Front","fw":"ddcaf71","caps":["droidnet.contract"]}` (`PSI Rear` with the
  jumper fitted). See the fork README, "WDP device announce".

## The ESP32 board

There is **no ESP32 image here yet**. One is released after `docs/BENCH_ESP32.md` has passed. It gets a folder of its own,
`firmware/esp32/`, which `scripts/esp32_release.sh` makes:

| File | For |
| ---- | --- |
| `PSIPro-qtpys3-<commit>-full.bin` | The first flash over USB |
| `PSIPro-qtpys3-<commit>.bin` | Updates through a WCB |
| `manifest.json` | What a sender of updates checks. Another format than the `manifest.json` in this folder, which is the Pro Micro's alone |
| `NOTICES-ESP32.txt` | The licence notices, copied from this folder. They go with both images |

Neither image is for a Pro Micro, and the `.hex` files above are not for an ESP32. See `docs/ESP32_SETUP.md`.

## Flashing via DroidNet

Upload the `.hex`. DroidNet reads the ATmega32U4 signature, performs the 1200-baud
Pro-Micro bootloader reset automatically, and flashes with `avrdude` (avr109 @ 57600).
No manual board selection needed.

## Rebuild

```bash
~/.platformio/penv/bin/pio run -e PSIPro        # serial-only
~/.platformio/penv/bin/pio run -e PSIPro-i2c    # + I2C
```

Build from a clean checkout of the source commit: `scripts/wdp_fw.py` stamps the commit into
the image (`fw`), with `-dirty` if the tree has any change or untracked file. With the same
toolchain, a clean build of `ddcaf71` reproduces these images byte for byte.
