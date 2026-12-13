#!/usr/bin/env python3
"""Sends new firmware to an ESP32 PSI over the WCB mesh, through the USB port of any WCB on that mesh.

  python3 scripts/relay_update.py <port> <number> <image.bin>
  python3 scripts/relay_update.py /dev/cu.usbserial-0001 5 PSIPro-qtpys3-1a2b3c4.bin

Needs Python 3 and pyserial (python3 -m pip install pyserial). Close every other program that uses the port first.
It never needs the mesh password: the WCB adds it. The protocol is in docs/MESH_UPDATES.md.

Exit code: 0 the new firmware runs and is past its trial; 1 no, the board runs its old firmware (or goes back to it);
2 wrong use, or a file that is not an update; 3 not known, look at the board."""
# Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
import argparse
import base64
import collections
import hashlib
import random
import re
import struct
import sys
import time
import zlib

DONE, FAILED, USAGE, UNKNOWN = 0, 1, 2, 3

MARKER = "DROIDNET-IMAGE:PSI:qtpys3"     # IMAGE_MARKER in src/mesh/update_core.h
CHIP_ID = 9                              # ESP32-S3 in an image header...
CHIP_FAMILY = 1                          # ...and in a BEGIN line
APP_DESCRIPTOR = 0xABCD5432
SLOT_BYTES = 1920 * 1024
ROLLBACK_TEST = b"ROLLBACK TEST IMAGE"   # [env:PSIPro-qtpys3-rollbacktest] prints it

PIECE = 192                              # firmware bytes in a DATA line
WINDOW = 8                               # pieces on their way
PACE_S = 0.025                           # between two DATA lines: what 115200 baud carries
ANSWER_S = 2.0                           # with nothing more to send and no answer for so long, something was lost
QUIET_S = 0.25                           # after a loss: go back once no answer has come for so long
LOSSES = 8                               # in a row, with no progress: under the board's own 30 s of silence
BEGIN_S, BEGIN_TRIES = 8.0, 3
END_S, END_TRIES = 8.0, 3
TIME_LIMIT_S = 20 * 60                   # for the pieces, however slowly they go
INFO_EVERY_S = 3.0
BEFORE_S = 12.0                          # the first #PSI: opening the port restarts some WCBs
AFTER_S = 60.0                           # the board restarts, and may go back after 30 s
TRIAL_S = 35.0                           # a new image has 30 s to hear the mesh

REFUSED_TO_START = """The board refused to start. Its answer does not say why; its own USB port does. The causes:
  - a show is loaded or running: it counts until the board gets M:v=idle, even after a stop (X);
  - the firmware it runs is itself still on trial: wait 30 s after an update;
  - the image is too big for its slot, or is not for an ESP32-S3;
  - it could not prepare its flash."""


class NotAnUpdate(Exception):
    """The file is not one to send."""


class Failed(Exception):
    """The board runs its old firmware."""


class NotKnown(Exception):
    """No claim either way."""


Ack = collections.namedtuple("Ack", "position status")
Info = collections.namedtuple("Info", "version slot")


def check_image(data, marker):
    """Raises NotAnUpdate unless `data` is a whole ESP32-S3 app image that holds `marker`."""
    if len(data) < 288 or data[0] != 0xE9:
        raise NotAnUpdate("this is not an ESP32 image")
    chip, = struct.unpack_from("<H", data, 12)
    if chip != CHIP_ID:
        raise NotAnUpdate("this image is not for an ESP32-S3")
    descriptor, = struct.unpack_from("<I", data, 32)
    if descriptor != APP_DESCRIPTOR:
        raise NotAnUpdate("this is not an app image. firmware.factory.bin and the -full.bin are for the first flash "
                          "over USB; an update is firmware.bin, or the PSIPro-qtpys3-<commit>.bin without -full")
    if len(data) > SLOT_BYTES:
        raise NotAnUpdate(f"this image is too big: {len(data)} bytes, and a slot holds {SLOT_BYTES}")
    if marker not in data:
        raise NotAnUpdate(f"this is other firmware: it does not hold {marker.decode('ascii')}")
    if data[23] == 1 and hashlib.sha256(data[:-32]).digest() != data[-32:]:
        raise NotAnUpdate("this file is cut off or damaged: its checksum is wrong")


class Relay:
    """Lines to and from the WCB. All waiting is reading, so nothing it says is missed."""

    def __init__(self, port, say, now):
        self._port, self._say, self.now = port, say, now
        self._part = b""
        self._acks = collections.deque()         # (board, session, Ack)
        self.info = None                         # the last answer to #PSI
        self.unreachable = False                 # the WCB does not know the board
        self._said = set()

    def send(self, line):
        self._port.write(line.encode("ascii") + b"\r")

    def listen(self, seconds):
        end = self.now() + seconds
        while True:
            self._part += self._port.read(max(1, self._port.in_waiting))
            *lines, self._part = self._part.split(b"\n")
            self._part = self._part[-4096:]      # a port at another speed sends no line end
            for line in lines:
                self._take(line.decode("utf-8", "replace").strip())
            if self.now() >= end:
                return

    def _take(self, line):
        ack = re.search(r"\[OTA:ACK,(\d+),(\d+),(\d+),(\d+)\]", line)
        info = re.search(r"#PS:INFO ver=(\S+) board=\S+ slot=(\S+)", line)
        if ack:
            board, session, position, status = map(int, ack.groups())
            self._acks.append((board, session, Ack(position, status)))
        elif info:
            self.info = Info(*info.groups())
        elif "not a reachable target" in line:
            self.unreachable = True
        elif line.startswith("[OTA]"):           # only these: a WCB can print the mesh password in others
            kind = re.sub(r"\d+|\b[0-9A-F]{8}\b", "#", line)
            if kind not in self._said:
                self._said.add(kind)
                self._say(f"the WCB says: {line}")

    def ack(self, board, session, seconds=0.0):
        """The next answer of this update, or None after `seconds`."""
        end = self.now() + seconds
        while True:
            while self._acks:
                who, number, ack = self._acks.popleft()
                if who == board and number == session:
                    return ack
            if self.now() >= end:
                return None
            self.listen(0)


class Updater:
    def __init__(self, port, board, image, function_char="?", command_char=";", now=time.monotonic, out=sys.stdout,
                 rng=random):
        self.board, self.image, self._out, self._rng = board, image, out, rng
        self._function, self._command = function_char, command_char
        self.relay = Relay(port, self.say, now)
        self.now = now
        self._session = 0
        self._open = False                       # the board may be in an update of ours
        self._ended = False                      # END was sent: the board may have switched

    def say(self, text):
        print(text, file=self._out, flush=True)

    def run(self):
        try:
            self._update()
            return DONE
        except Failed as e:
            self._abort()
            self.say(f"FAILED: {e}")
            return FAILED
        except NotKnown as e:
            self.say(f"NOT KNOWN: {e}")
            return UNKNOWN
        except (KeyboardInterrupt, OSError) as e:   # pyserial's errors are OSErrors
            why = "stopped" if isinstance(e, KeyboardInterrupt) else f"the port failed ({e})"
            ended = self._ended
            self._abort()
            if ended:
                self.say(f"NOT KNOWN: {why} after the whole image was sent. The board may run the new firmware.")
                return UNKNOWN
            self.say(f"FAILED: {why}. The board keeps its old firmware; its panel comes back within 30 s.")
            return FAILED

    def _update(self):
        if ROLLBACK_TEST in self.image:
            self.say("This is the rollback test image. It never joins the mesh, so the board has to go back by itself.")
        before = self._ask(BEFORE_S)
        if before:
            self.say(f"Board {self.board} runs {before.version} from slot {before.slot}.")
        else:
            self.say(f"Board {self.board} did not answer #PSI. Going on, but without that the result cannot be proven.")
        self._idle()
        if self.relay.unreachable:
            self.say(f"The WCB does not know board {self.board} as a mesh member, so M:v=idle could not be sent. If a "
                     "show is loaded or running there, the board will refuse: send it M:v=idle another way.")
        else:
            self.say("Sent M:v=idle: a show on this board ends now.")
        self._begin()
        self._stream()
        refused = self._finish()
        self._confirm(before, refused)

    def _ota(self, kind, *rest):
        self.relay.send(",".join([f"{self._function}OTA", kind, str(self.board), str(self._session), *map(str, rest)]))

    def _to_board(self, text):
        self.relay.send(f"{self._command}w{self.board},{text}")

    def _ask(self, seconds):
        """Which firmware runs, and from which slot. None when no answer comes."""
        self.relay.listen(0)
        self.relay.info = None
        end = self.now() + seconds
        while self.relay.info is None and self.now() < end:
            self._to_board("#PSI")
            again = self.now() + INFO_EVERY_S
            while self.relay.info is None and self.now() < again:
                self.relay.listen(0)
        return self.relay.info

    def _idle(self):
        self.relay.listen(0)
        self.relay.unreachable = False           # for this line alone: the WCB may have learned the board since
        self._to_board("!**M:v=idle")
        self.relay.listen(1.0)

    def _begin(self):
        refusals = 0
        for _ in range(BEGIN_TRIES):
            # A number of its own for every try: a late answer to the one before cannot be taken for this one's.
            self._session = self._session % 65535 + 1 if self._session else self._rng.randrange(1, 65536)
            self._open = True
            self._ota("BEGIN", len(self.image), CHIP_FAMILY)
            ack = self.relay.ack(self.board, self._session, BEGIN_S)
            if ack and ack.status == 0:
                return
            if ack:
                refusals += 1
                if refusals == 2:
                    raise Failed(REFUSED_TO_START)
                self._idle()                     # the line may have been lost
        raise Failed(REFUSED_TO_START if refusals else
                     f"no answer from board {self.board}. Is it on, in range and on this mesh, is the number right, "
                     "and does the WCB's firmware have ?OTA?")

    def _stream(self):
        size, start = len(self.image), self.now()
        self._position = self._told = 0          # how far the board is, and what its last answer said
        sent = again = losses = stuck = 0
        shown = -1
        while self._position < size:
            if self.now() - start > TIME_LIMIT_S:
                raise Failed(f"still not done after {TIME_LIMIT_S // 60} minutes")
            if sent < size and sent - self._position < WINDOW * PIECE:
                self._piece(sent)
                sent = min(sent + PIECE, size)
                self.relay.listen(PACE_S)
                ack, lost = self._answer(0), False
            else:
                ack = self._answer(ANSWER_S)
                lost = ack is None
            while ack:
                if ack.position > self._position:
                    self._position, losses, stuck = ack.position, 0, 0
                elif ack.position == self._position:
                    stuck += 1                   # a piece came that is not the next one: there is a gap, or a repeat
                ack = self._answer(0)
            sent = max(sent, self._position)
            if lost or (stuck >= 2 and self._position < size):
                losses += 1
                again += 1
                if losses > LOSSES:
                    raise Failed(f"the board got {self._position} of {size} bytes and then no further")
                # Wait until what is on its way has been answered, or its answers would be taken for new losses. The
                # last of them says where the board is, be it further back.
                until = self.now() + 5
                while self._answer(QUIET_S * min(losses, 4)) and self.now() < until:
                    pass
                self._position = sent = min(self._told, size)
                stuck = 0
            percent = self._position * 100 // size
            if percent // 5 > shown // 5:
                self.say(f"  {percent} %")
                shown = percent
        seconds = round(self.now() - start)
        self.say(f"Sent {size} bytes in {seconds // 60} min {seconds % 60:02d} s; went back {again} times.")

    def _piece(self, offset):
        text = base64.b64encode(self.image[offset:offset + PIECE]).decode("ascii")
        # The WCB drops a line whose CRC-32 (over "<offset>,<base64>") is wrong: part of it was lost on the way in.
        self._ota("DATA", f"{offset}:{zlib.crc32(f'{offset},{text}'.encode('ascii')):08X}", text)

    def _answer(self, seconds):
        ack = self.relay.ack(self.board, self._session, seconds)
        if ack and ack.status != 0:
            self._open = False
            raise Failed(f"the board ended the update near byte {self._position}: no packet for 30 s, a flash error, "
                         "or a first piece that is no app image")
        if ack:
            self._told = ack.position
        return ack

    def _finish(self):
        """Sends END. True: the board said no. False: it said yes, or no answer came, and only #PSI can tell."""
        self._ended = True
        for _ in range(END_TRIES):
            self._ota("END")
            end = self.now() + END_S
            while self.now() < end:
                ack = self.relay.ack(self.board, self._session, end - self.now())
                # Status 0 with a position is a late answer to DATA. END's own is 0 and 0.
                if ack and (ack.status or ack.position == 0):
                    self._open = False
                    return ack.status != 0
        self.say("No answer to the end of the update. Asking the board which firmware it runs.")
        self._abort()                            # if END never arrived, the board need not wait out its 30 s
        return False

    def _confirm(self, before, refused):
        no_answer = (f"board {self.board} does not answer #PSI. Look at it: if its panel runs, ask again later with "
                     f"{self._command}w{self.board},#PSI, or type mesh on its USB port.")
        if not refused:
            self.say("The whole image is there. Waiting for the board to restart.")
            self.relay.listen(INFO_EVERY_S)
        info = self._ask(AFTER_S)
        if info and before and info.slot == before.slot:
            if refused:
                raise Failed("the board refused the image at the end: not whole, damaged, or without this firmware's "
                             f"marker. It still runs {info.version}.")
            raise Failed(f"the board runs {info.version} from slot {info.slot}, as before. It never switched, or it "
                         "went back: the new firmware crashed, or heard no WCB within 30 s.")
        if not info:
            raise NotKnown(no_answer)
        self.say(f"It runs {info.version} from slot {info.slot}. It may still be on trial: asking again in "
                 f"{TRIAL_S:.0f} s.")
        self.relay.listen(TRIAL_S)
        info = self._ask(AFTER_S)
        if not info:
            raise NotKnown(no_answer)
        if not before:
            raise NotKnown(f"board {self.board} runs {info.version} from slot {info.slot}, but which slot it ran from "
                           "before was never seen.")
        if info.slot == before.slot:
            # It answered #PSI before, so it had heard the mesh.
            raise Failed(f"the board went back to {info.version}: the new firmware crashed or lost power before it was "
                         "confirmed, or the flash did not take the confirmation and the board restarted.")
        if info.version.encode("ascii", "replace") not in self.image:
            raise NotKnown(f"the board switched to slot {info.slot}, but says {info.version}, which is not in this "
                           "image.")
        self.say(f"DONE: board {self.board} runs {info.version} from slot {info.slot}, and the trial is over.")

    def _abort(self):
        """Ends an update that may still be open: the board is dark until then. Harmless when there is none."""
        if not self._open:
            return
        self._open = False
        try:
            self._ota("ABORT")
            self.relay.ack(self.board, self._session, 2.0)
        except OSError:
            pass                                 # the board ends it by itself after 30 s


def open_port(name):
    try:
        import serial                            # here, so --help and the tests do without it
    except ImportError:
        raise NotAnUpdate("pyserial is missing. Install it with: python3 -m pip install pyserial") from None
    return serial.Serial(name, 115200, timeout=0.005, write_timeout=5, exclusive=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("port", help="the WCB's USB port, such as /dev/cu.usbserial-0001 or COM5")
    parser.add_argument("number", type=int, help="the board's number on the mesh (its 'mesh id'), 1 to 19")
    parser.add_argument("image", help="firmware.bin, or a released PSIPro-qtpys3-<commit>.bin (not the -full.bin)")
    parser.add_argument("--marker", default=MARKER, help="the text the image has to hold (default: %(default)s)")
    parser.add_argument("--function-char", default="?", help="the WCB's ?FUNCCHAR, if it was changed")
    parser.add_argument("--command-char", default=";", help="the WCB's ?CMDCHAR, if it was changed")
    args = parser.parse_args()
    if not 1 <= args.number <= 19:
        parser.error("the number is 1 to 19")
    try:
        with open(args.image, "rb") as f:
            image = f.read()
        check_image(image, args.marker.encode("ascii"))
        port = open_port(args.port)
    except (NotAnUpdate, OSError, UnicodeError) as e:
        parser.error(str(e))
    try:
        return Updater(port, args.number, image, args.function_char, args.command_char).run()
    finally:
        port.close()


if __name__ == "__main__":
    sys.exit(main())
