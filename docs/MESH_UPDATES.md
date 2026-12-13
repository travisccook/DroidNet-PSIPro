# Updating a board over the WCB mesh

How new firmware gets into the ESP32 PSI through a WCB, as the board in this repository answers it. Written for whoever
writes a sender. The FlthyHPs fork's ESP32 board takes the same protocol. What is special to the PSI is marked **PSI**.

There are two senders:

| Tool | Where it runs | What it takes |
| --- | --- | --- |
| `scripts/relay_update.py`, here | On a computer whose USB cable is in a WCB | The image |
| `tools/mesh_ota_send.py` | On the Signal Booster, through the WCB that is wired to it | The release's `manifest.json`, with the image beside it |

The second is in another repository, DroidNetSignalBooster, on a branch. It is **not released yet**.

**Not tested on hardware.** The source is `src/mesh/update_core.h` and `src/esp32/update_flash.h`. The protocol is the WCB
firmware's own (`WCB_OTA.h`, read at version 7.1.2). WCBs need no change. It uses no Wi-Fi network, and nothing
outside the sender, one WCB and the board.

```text
sender --USB--> WCB (the relay) --mesh--> board, which writes its spare slot
sender <--USB-- WCB             <--mesh-- board: how far it is
```

## The lines

To the WCB's USB port, 115200 baud, each ended by a carriage return. The WCB adds the mesh password: a sender never
needs it.

```text
?OTA,BEGIN,<id>,<session>,<size>,<family>
?OTA,DATA,<id>,<session>,<offset>:<crc32>,<base64>
?OTA,END,<id>,<session>
?OTA,ABORT,<id>,<session>
```

| Field | What it is |
| --- | --- |
| `id` | The board's number on the mesh, 1 to 19 |
| `session` | A number from 1 to 65535 that the sender picks. Take a new one for every BEGIN |
| `size` | The size of the image in bytes |
| `family` | 1, for the ESP32-S3 |
| `offset` | Where this piece starts in the image, in bytes |
| `crc32` | CRC-32 (the zlib one) of the text `<offset>,<base64>`, as 8 hex digits |
| `base64` | 192 bytes of the image. The last piece may be shorter |

Every answer of the board comes out of the WCB's USB port as one line:

```text
[OTA:ACK,<id>,<session>,<position>,<status>]
```

`position` is how many bytes the board has written: the offset it wants next. `status` is 0 for good and 1 for refused
or over. There is no reason with a 1, on the mesh or on the WCB. The board prints the reason for a refused BEGIN, for a first
piece that is no app image and for a flash error on its own USB port: `update: refused, ...` or `update: ... failed (...)`.

`?` and `;` are the WCB's default characters. An owner can change them (`?FUNCCHAR`, `?CMDCHAR`).

The WCB drops a DATA line with a wrong CRC and says `[OTA] relay DATA @<offset> DROPPED: ...`. For the sender that is a lost
piece like any other. Without the CRC a line that lost characters on the USB port would go through damaged.

## What the board answers

| Line | Good | Refused or over |
| --- | --- | --- |
| BEGIN | position 0, status 0 | status 1 |
| DATA | the position after it, status 0 | status 1: this update is over |
| END | position 0, status 0, **four times**, then it restarts | status 1, once |
| ABORT | position 0, status 0, always | |

With status 1 do not use the position. A wrong password or another board's number gets **no answer**.

**BEGIN** is refused for any of these, and nothing is written:

- A show is armed. **PSI:** a show counts from `M:v=show` until `M:v=idle`, even after a stop (`X`). A show's own watchdog, a
  failed check (`V`), or a native `T`, `A` or `D` command to this PSI ends it too.
- The running firmware is still on trial (below).
- The family is not 1.
- The size is 0, or more than a slot holds: 1,966,080 bytes.
- The spare slot could not be opened.

So before BEGIN, send idle to that board through the WCB: `;w<id>,!**M:v=idle`. This ends a show that is playing. If the
WCB answers `WCB <id> is not a reachable target`, it does not know the board and the line did not go out.

A BEGIN also ends an update that was running, even when the BEGIN itself is refused.

**DATA** is written only when its offset is the board's position. Anything else is dropped, and the answer gives the
position all the same. These end the update with status 1: a length over 192, more bytes than BEGIN announced, a
write that failed, and a first piece that does not show an app image. That one has to be at least 36 bytes long and to hold
`32 54 CD AB` at byte 32. `firmware.factory.bin` fails there, before anything is written.

**END** switches to the new image only when all of it arrived, it carries the marker, and the chip's own check of the
image (its checksum and SHA-256) passes. If one of these fails, the update is over and the old firmware
stays. An END with another session, or from another WCB, gets status 1 and changes nothing.

The good answer is sent four times, 80 ms apart: after the restart nobody can ask for it again. The WCB keeps no account of
answers and prints each one it gets as the same line. Take the first and pass over the rest.

**30 seconds** without a DATA packet of this update end it. The next DATA then gets status 1.

While an update runs, the panel is dark. Commands from the mesh wait in a queue of 48 lines. That includes `#PSI`: there is
no answer to it during an update. The waiting lines run after an update that comes to nothing, and are **lost at the restart**
after a good one. The mesh library has acknowledged them by then, so whoever sent one gets no sign of either. A 49th line is
dropped, acknowledged as well.

## The marker

An image for this board holds this text, once:

```text
DROIDNET-IMAGE:PSI:qtpys3
```

The FlthyHPs board has the same chip, so the chip number alone would let its firmware into a PSI. A sender should look for
the marker before it sends anything. Its file check should be:

| Where | Must be | Otherwise |
| --- | --- | --- |
| Byte 0 | `E9` | Not an ESP32 image |
| Bytes 12 and 13 | `09 00` | Another chip |
| Bytes 32 to 35 | `32 54 CD AB` (0xABCD5432) | Not an app image |
| Anywhere | the marker | Other firmware |
| The last 32 bytes, if byte 23 is 1 | the SHA-256 of all before them | Cut off or damaged |

`firmware.factory.bin` and the `-full.bin` fail at bytes 32 to 35: they begin with the boot loader. They are for the first flash
over USB.

The FlthyHPs firmware has no marker of this kind yet. When it gets one, its sender needs that one instead:
`relay_update.py --marker <text>`.

The bench image `PSIPro-qtpys3-rollbacktest` carries the PSI's marker too, so a PSI accepts it. It never joins the mesh and has
to be replaced by the old firmware after 30 s. It is for one bench step and is never released.

## How to send

This is what `relay_update.py` does. The window and the pace are those of the WCB's own Wizard.

1. Check the file. Ask `;w<id>,#PSI` and note the version and the slot. Send idle.
2. BEGIN. Wait up to 8 s. No answer: again, with a new session, three times at most.
3. DATA: at most **8 pieces** unanswered, **25 ms** apart. That is as fast as 115200 baud carries them, and the board has
   room for 12 packets.
4. Follow the position in the answers. Two answers that do not move it, or 2 s with none, mean a loss. Wait until no more
   answers come, then go on from the position in the last one.
5. Give up after several losses in a row with no progress, and after a total time. Then send ABORT.
6. END. Status 0 with a position other than 0 is a late answer to DATA, not the verdict.
7. Confirm, as below.

An image of 1,076,224 bytes is 5,606 pieces, so at least 2 min 20 s. The real time is not measured.

On Ctrl-C or an error, send ABORT. Otherwise the panel stays dark until the 30 s are over.

## The trial, and when an update is done

The board restarts 0.4 s after a good END. The new firmware is then on trial: **within 30 s it has to hear another node
of the mesh.** If it does not, or if it crashes, restarts or loses power before that, the board starts the old firmware
again. This holds for every update, whatever the settings are.

- **A command line counts**, whatever it says, from any number from 1 to 20 but the board's own. So asking `#PSI` ends the
  trial of an image that can answer it. A line typed on the board's USB port does not count.
- A heartbeat or a start-up announcement counts when it comes from a number up to `mesh q`, or from a board this one has
  learned. So a controller at 20 does not count by its heartbeat, but it does by a command.
- The packets of an update do not count, and neither does a WDP advert.
- WCBs send a heartbeat every 10 s by default (`?ETM,HB`), but can be set to as much as 3600 s. With every WCB far above
  30 s, a good image goes back unless a command reaches it first.
- A WCB with ETM off (`?ETM,OFF`) sends **no heartbeat and no announcement at all**. Its commands do not count either: it
  sends them in another packet, which the board's mesh library does not take. It does pass on an update. So when every WCB
  has ETM off, every update goes back, unless another board with ETM on is heard. Switch ETM on before an update.
- When it was heard but the flash does not take the confirmation, the board tries again every 5 s and stays on trial until
  it has worked.
- Firmware that freezes before it has heard the mesh goes back at the next power cycle. Once it has heard the mesh it is
  confirmed: if it freezes or crashes later, the same firmware starts again, and it may take a USB cable to replace it.
- `#PSR` and a new BEGIN are refused during the trial. Either would bring the old firmware back.

**A good answer to END is not a success yet, and a missing one is not a failure.** The last answer can be lost while the
board restarts into the new firmware. After that, a repeated END gets status 1. So ask the board:

```text
;w<id>,#PSI      ->      #PS:INFO ver=<commit> board=qtpys3 slot=<app0 or app1>
```

| Answer | Meaning |
| --- | --- |
| The slot of before | The old firmware runs. It never switched, or it went back |
| The other slot, in the first 30 s | The new firmware runs, and this question has ended its trial, if the flash took it. **Ask again after 30 s**: it may still have crashed |
| The other slot, more than 30 s after the first such answer | Done |
| None | Not known. Say so, and claim neither |

Take the version as a second check: the text has to be in the image that was sent. The answer comes only to the WCB that
asked, and only if its command character is `;`.

`#PSI` is the **PSI**'s command.

## Where this board is stricter than a WCB

A sender that works with a WCB works here too, if it keeps to one relay and one session for an update.

1. An update belongs to the WCB that began it as well as to its session number. A WCB looks at the number only.
2. ABORT with another session, or from another WCB, does not stop the update. It is still answered 0, 0. On a WCB any
   ABORT stops whatever runs.
3. A length over 192 ends the update. A WCB cuts it to 192 and writes that.
4. A packet from number 0, from a number over 20, or from the board's own number is ignored.
5. A packet whose password field has no end is refused. A WCB sets the last byte to an end first.
6. The first piece has to show an app image, so it has to be 36 bytes or more. A WCB leaves that to the check at the end.

The marker comes on top of these, and so do the two refusals of BEGIN for a show and for a trial.

## The packets

For a sender with a radio of its own. All numbers are little-endian, with no gaps. Types: BEGIN 20, DATA 21, ACK 22,
END 23, ABORT 24.

| Control packet, 55 bytes | Bytes |  | Data packet, 243 bytes | Bytes |
| --- | --- | --- | --- | --- |
| password | 40 | | password | 40 |
| type | 1 | | type | 1 |
| target | 1 | | target | 1 |
| source | 1 | | source | 1 |
| chip family | 1 | | session | 2 |
| status | 1 | | length | 2 |
| session | 2 | | offset | 4 |
| image size | 4 | | data | 192 |
| position | 4 | | | |

## The manifest

`scripts/esp32_release.sh` writes a `manifest.json` beside the images. Its shared keys are those of the FlthyHPs fork
(`tools/release_esp32.py` there), so one sender reads both: `node`, `version`, `built_from_commit`, `env`, `board`,
`chip_family`, `tested_on_hardware`, `ota_requires`, `ota` and `files.ota` (`file`, `size`, `sha256`). **PSI:** `version` is the
commit, which is what the board says after `ver=`. `mesh_ota_send.py` also uses these, when they are there:

| Key | In the PSI's manifest |
| --- | --- |
| `image_marker` | The marker, above |
| `before` | `;w{target},!**M:v=idle`: ends a show, or BEGIN is refused |
| `confirm` | Ask `;w{target},#PSI` 45 s after END, and look for `ver={version} board=qtpys3` |

The 45 s are on purpose: the right answer inside the trial does not show that the new firmware stays. That sender therefore
sends nothing to the board during the trial, and the board has to hear a heartbeat or a command from somebody else.
`relay_update.py` asks at once, and so ends the trial itself.

`files.full` is the image for the first flash over USB, never for an update.

## relay_update.py

```text
python3 scripts/relay_update.py <port> <id> <image.bin>
```

| Exit code | Meaning |
| --- | --- |
| 0 | The new firmware runs and its trial is over |
| 1 | It failed: refused, stopped, not reached, or gone back. The board runs its old firmware |
| 2 | Wrong use, or a file that is not an update. Nothing was sent |
| 3 | Not known. Look at the board |

It needs the port to itself: close Signal Booster and every terminal on that WCB first. It never prints or asks for the
mesh password.
