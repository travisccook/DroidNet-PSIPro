# Setting up the ESP32 PSI

**Not tested on a PSI yet.** The image has been flashed to a #5426 and its console answers (2026-12-17). Everything else here comes from the source, the
data sheets and tests on a computer. `docs/BENCH_ESP32.md` is the list of what has to be tried, and the place to record it.

This is for a PSI Pro whose Pro Micro is replaced by an **Adafruit QT Py ESP32-S3**. The PSI is then a node of the WCB
mesh by itself, with no serial wire. If you keep the Pro Micro, you need nothing on this page.

## What you need

- A QT Py ESP32-S3: **#5426** (8 MB flash) or **#5700** (4 MB flash, 2 MB PSRAM). One image is meant for both; only the #5426 has been tried on hardware.
- A **Schottky diode of 1 A or more**, for example a 1N5817, for the 5 V wire.
- A USB-C cable that carries data, and a computer.
- A voltmeter, for one check before you fit it.
- A wire for the 5 V, with a Dupont socket on one end for the PSI's +5 pin.
- At least one WCB on the mesh, switched on and in range. This was written against WCB firmware 7.1.2.

## Two socket pins and a 5 V wire

![The QT Py in the PSI Pro's Pro Micro socket](images/psi-qtpy-socket.png)

The board needs these two. Four more may be fitted to hold it (below). The USB connector is at the same end as the Pro Micro's.

| PSI Pro socket | QT Py pin |
| --- | --- |
| GND, beside RAW | GND |
| 4 (LED data) | TX (GPIO 5) |

The 5 V comes by a wire, from a pin on the back of the PSI that is marked **+5**:

| PSI Pro header | QT Py |
| --- | --- |
| A spare **+5** pin: the middle column of SERIAL, or the +5 row of I2C | 5V **through a diode, the band toward the QT Py** |

These are the pins the PSI's own instructions power it by. Its supply can stay on one of them, and the wire goes on another.
On many boards the +5 pins are red. Go by the printed +5, not by the colour.

**Do not take the 5 V from RAW, and fit no header pin in the QT Py's 5V hole:** it would go into RAW. In the first draft of
the PSI's back board, the 5 V goes to VCC and nothing visible joins RAW
([MaxStang's build log](https://astromech.net/forums/showthread.php?19970-x&p=539528#post539528)). The boards that were sold
were not checked.

**Four more pins may be fitted, only to hold the board.** That makes three on each side:

| PSI Pro socket | QT Py pin |
| --- | --- |
| GND and GND, above 2 | A2 and A3 |
| A3 | MI |
| A2 | SCK |

- Flash this firmware before the board goes into the socket. It never drives these four. Another program might, and A2 and A3
  are joined to ground here: take the board out before you load one.
- Neither PSI firmware uses the socket's A2 and A3. Measure them first (below), because the boards that were sold were not checked.
- MI is next to MO, which must not touch VCC. Look for a solder bridge between the two.

**Leave all the others off: 5V, 3V, MO, RX, SDA, SCL, A0 and A1.** MO would land on VCC, which can be 5 V, and RX on the
brightness pot, which can reach 5 V. SDA and SCL would land on the I2C pins, A0 and A1 on the serial pins: these can carry 5 V
too. The ESP32 takes 3.3 V. 3V is a supply output and would land on reset.

**The 5 V goes to the 5V pin, through a diode in the wire.** The owner chose this on 2026-12-17, with a #5426 in hand. The
board also has BAT and GND pads on its back, a 3 V to 6 V input with its own diode, but they are awkward to reach once the
board sits in the socket. They are not used here.

**Do not leave the diode out.** It goes in the wire. This is Adafruit's instruction for this board,
not something tested here: a supply on the 5V pin needs a diode, with the band (the cathode) on the pin's side
([pinouts page](https://learn.adafruit.com/adafruit-qt-py-esp32-s3/pinouts)). The 5V pin is also an output. Without the diode, a
connected USB cable feeds the PSI's 5 V and all that shares it, such as the droid's 5 V wiring.

The QT Py has a diode of its own that keeps the PSI's 5 V away from the computer's USB port. Leave the jumper on the
back of the QT Py open: bridged, it takes that protection away.

The QT Py has no mounting holes, and two pins alone do not hold it well. Even with the four extra pins, add a clip or tape.

The serial and I2C data pins, the brightness pot and the front/rear jumper do nothing with this board. The role and
the brightness are settings instead (below).

## Check the +5 pin before you fit it

1. Take the Pro Micro out. Power the PSI as in the droid.
2. Measure from a GND pin to the **+5** pin you will use. It has to be about 5 V.
3. Anything else, or more than 5.5 V: stop, and find out why.
4. If you fit MI and SCK: measure the socket's **A3** and **A2** to GND. Both have to be about 0 V. If not, leave those two off.
5. Switch the supply off before you fit the QT Py and its wire.

After fitting, with **no USB cable in**, switch on the PSI's supply. Measure from GND to the QT Py's 5V pin: a few tenths
of a volt below 5 V. If it is 0 V, the diode is probably the wrong way round, or the wire has no contact.

## USB and the PSI's supply

**With the diode**, both may be connected at once:

- Switch on the PSI's supply first, then plug in USB. Unplug USB before you switch the supply off. Otherwise the QT Py's
  data pin drives a panel that has no power.
- USB alone powers the QT Py and not the LEDs. **A dark panel on USB alone is right**, not a fault.
- To restart the QT Py by cutting the power, take both away. With USB in, it runs on.

**Without the diode, never connect both at once:**

- Disconnect the PSI from the droid's supply before you plug in USB, and unplug USB before you connect it again.
- USB then powers the panel too, and the panel can draw more than a USB port supplies. **Stay at 20 or less.** If you
  saved a higher value, send `2P20` over the mesh before you disconnect the supply.

## Brightness

A fresh board starts at 20 of 255. Keep that until the panel has run well on the supply you will use. For
anything brighter use a 5 V supply rated for 3 A.

| Command | What it does |
| --- | --- |
| `2P20` | Brightness 20, saved. 200 is the most it takes |
| `3P20` | Brightness 20 until the next restart, not saved. `3P0` goes back to the saved one |
| `1P0` | Nothing: there is no pot on this board |

## The first flash, over USB

Flash the QT Py before you fit it. If it is fitted already, read "USB and the PSI's supply" above first.

1. Put the QT Py into its boot loader: hold **BOOT**, press and release **Reset**, let go of BOOT.
2. Flash it, in one of two ways:

   With a released image, the one that ends in `-full.bin`, and esptool 5 (`python3 -m pip install esptool`):

   ```bash
   python3 -m esptool --chip esp32s3 --port <port> write-flash 0x0 PSIPro-qtpys3-<commit>-full.bin
   ```

   Or from the source, with PlatformIO:

   ```bash
   pio run -e PSIPro-qtpys3 -t upload --upload-port <port>
   ```

3. Press Reset once.

There is no released image yet. One comes after the bench.

`-full.bin` writes over the whole start of the flash, **the mesh settings too**. Use it for a first flash, or to start
over. The other file, without `-full`, is only for updates over the mesh. The PlatformIO way leaves the settings alone.

## The console

On a fitted board, switch on the PSI's supply before you plug in USB ("USB and the PSI's supply", above).

Open the QT Py's USB port in any serial terminal, at 115200 baud. Each line ends with Enter. What was printed at start-up
is gone if no terminal was open then. Type `mesh` to see the state at any time:

```text
mesh: off, it needs a password: mesh pw <password>
  id=0 name=PSIFront role=front
  ch=1 q=3 oct=00:00 crc=on pw=none
  fw=1a2b3c4 board=qtpys3 slot=app0
  lost: lines=0 answers=0
  (changes to these, except the role, apply after: mesh restart)
```

The first line is one of these:

- `mesh: up`: the mesh runs. It stays so after a change, with the old settings, until the restart.
- `mesh: off, it needs ...`: a setting is missing.
- `mesh: not started`: nothing is missing, but the mesh was not up and the last setting waits for a restart; or the radio did
  not start.

The settings shown are the saved ones. When one of them waits for a restart, the last line says so, and what the board still
runs as: `WAITING for mesh restart. Until then it runs as id=5 name=PSIFront`.

The mesh settings have to be those of your WCBs. On a WCB's own USB port, `?CONFIG` shows most of them and `?BACKUP` all.
**Both also print the mesh password**, so do not post their output anywhere.

| Command | Range | What it is | On a WCB |
| --- | --- | --- | --- |
| `mesh` or `mesh show` | | Shows the state | |
| `mesh pw <password>` | 1 to 39 characters, no `^` `,` `;` | The mesh password. The mesh is off until it is set | `?EPASS` |
| `mesh oct <hh> <hh>` | two hex bytes | MAC octets 2 and 3 | `?MAC,2` and `?MAC,3` |
| `mesh ch <n>` | 1 to 11, default 1 | The radio channel. The board follows the mesh when it moves, and saves that | `?WCBCH` |
| `mesh q <n>` | 0 to 20, default 3 | The number of WCBs | `?WCBQ` |
| `mesh crc on\|off` | default on | The packet checksum: the same on every board | `?ETM,CHKSM` |
| `mesh id <n>` | 1 to 19 | This board's number. The mesh is off until it is set | |
| `mesh name <name>` | 1 to 24 of `A-Z a-z 0-9 _ . -`, not a digit first | Its name on the mesh, default `PSIFront` or `PSIRear` | |
| `mesh off` | | Forgets the password, so the mesh is off after a restart | |
| `mesh restart` | | Restarts the board. All of the above apply then | |
| `psi role front\|rear` | default front | Which PSI it is. Applies at once | |

- The password is never shown: `mesh` says only `pw=set` or `pw=none`.
- Spaces at the start or the end of a password are dropped when it is typed. If your mesh password starts or ends with a
  space, change it on the WCBs.
- `psi role` changes the default name with the role. A name of your own stays.
- The front PSI answers to address 4 and `!PF`, the rear one to 5 and `!PR`, both to 0 and `!P*`.
- A typed line that starts with a digit or `!` runs as a PSI command, such as `4T5`. It has no answer.
- The board does not repeat what you type, in case it is a password. Turn on local echo if you want to see it.

A front PSI, in order:

```text
mesh pw <password>
mesh oct <hh> <hh>
mesh q <number of WCBs>
mesh id <free number>
psi role front
mesh restart
```

The restart closes the USB port for a moment. Open it again and type `mesh`.

## Choosing a number

Every node needs its own number: two with the same one get the same radio address, and neither works properly. There is
no default for that reason. Give each PSI a number that no WCB and no other device uses.

A number **above** the WCB count is fine, such as 5 on a mesh of three WCBs. The WCBs learn the board when they hear it.
They do that by default (`?WDP,AUTOJOIN` on a WCB shows the setting). Number 20 is kept for a controller.

## Is it on the mesh?

On a WCB's USB port:

| Type | Expect |
| --- | --- |
| `?WDP,LIST` | A row with the board's number and name, platform `client`. It can take a minute |
| `;wPSIFront,4T5` | The front PSI shows mode 5 |
| `;w5,#PSI` (5: its number) | `#PS:INFO ver=1a2b3c4 board=qtpys3 slot=app0` |
| `;w5,#PSZQ` | `#PS:NODE id=5 name=PSIFront role=front ch=1 q=3` |
| `;w5,#PSR` | The board restarts |

`#PSZQ` gives the number, name, channel and WCB count the board runs with now. The role is always the saved one, as it applies
at once. With a change that waits for a restart it ends in `waiting=restart`. So after `mesh id 7` the board still answers
to 5, and says `id=5 ... waiting=restart`.

The answers come back to the WCB that asked and out of its USB port. They begin with `;S0`, so a WCB whose command
character was changed from `;` does not show them. Number, name, role and password cannot be set over the mesh: a
broadcast would give both PSIs the same ones.

If it does not join, compare the password, the two octets, the channel and the checksum setting. All four have to match.

## Did it take the command? (the trace)

The mesh tells a WCB only that a board received a command. To see what the board then did with it, turn on its trace:

| Type | Expect |
| --- | --- |
| `;w5,#PSL1` | `#PS:TRACE on 30 min`. Then every command the board takes is answered, see below |
| `;w5,#PSL0` | `#PS:TRACE off` |
| `;w5,#PSL` | `#PS:TRACE on 12 min` or `#PS:TRACE off` |
| `;w5,#PSS` | `#PS:STAT mode=1 bright=20 rx=12 ran=10 other=1 held=0 no-mode=0 bad=1 contract=0 dropped=0 lost=0 trace=on` |

While it is on, each command is answered to the WCB that sent it, the way `#PSI` is: `#PS:ACK 4T5 ran q=3`. The words:

- `ran`: it ran, or a setting was taken.
- `other`: a T for the other PSI, which this one leaves alone, as it should.
- `held`: a D that a contract show kept off its panel.
- `no-mode`: a T for a mode this firmware does not have.
- `bad`: the parser refused it.
- `contract`: a `!` line, which the contract layer answers itself.

`q` is how long the command waited on the board, in milliseconds, from its arrival on the radio. The command shows up to
its first space and at most 40 characters.

The trace is never saved: a restart turns it off, and so do 30 minutes. `#PSS` works with it off too. Its counts are
since the start, or since the trace was last turned on. `dropped` counts commands lost because the board's queue of 48
was full. `lost` counts answers the radio would not take. On the USB console the same switch is `trace on`,
`trace off` and `trace`.

With the Signal Booster, the answers are in its log, not in the reply of `/api/wcb/command`.

## Updates

After the first flash the board can stay in the dome. An update goes from a computer into the USB port of **any WCB that
is on and in range of the PSI**, and that WCB sends it over the mesh:

```bash
python3 -m pip install pyserial
python3 scripts/relay_update.py <port of the WCB> <number of the PSI> PSIPro-qtpys3-<commit>.bin
```

- It needs no Wi-Fi network and no Wi-Fi password, no WCB firmware change and no other program.
- The script ends a show that is loaded on the PSI. The panel is dark during the update, which should take about 3 minutes.
- Any failure on the way leaves the old firmware running. Start again.
- The new firmware has **30 seconds to hear a WCB**. If it does not, the board goes back to the old firmware by itself.
  Until it has heard one, a restart or a power cut also brings the old one back. After that the new one stays. So leave the
  droid on, and wait for `DONE`.
- What counts as hearing a WCB: a command from any board of the mesh, or a heartbeat from a WCB the PSI knows (the numbers up
  to `mesh q`, and those it has learned). The script asks the new firmware a question, and that is a command.
- If a good image goes back every time, look at the WCBs' ETM setting. **A WCB with `?ETM,OFF` sends no heartbeat at all**, and the
  PSI does not take its commands either. Switch ETM on (`?ETM,ON`). The heartbeat (`?ETM,HB`) is every 10 s by default.
- `mesh off` without a restart, and then an update: the old firmware comes back, because the new one has no password.
- New firmware that freezes before it has heard a WCB stays until the power is cut, and the next start brings the old one
  back. If it freezes or crashes **later**, the old one does not come back: the new one starts again after a power cut, and
  may have to be replaced over USB.

How it works, and what each answer means, is in `docs/MESH_UPDATES.md`.

## Going back

Take the QT Py out, take its 5 V wire off the +5 pin, put the Pro Micro back in. The socket is not changed.
