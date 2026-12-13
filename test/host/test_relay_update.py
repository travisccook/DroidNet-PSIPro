#!/usr/bin/env python3
# scripts/relay_update.py against a fake WCB on a fake serial port, in fake time: no hardware, no pyserial.
# The fake WCB reads the lines as WCB_OTA.cpp 7.1.2 does (the CRC included), and the fake board answers as
# src/mesh/update_core.h does. Between the two, packets and answers are lost, repeated and delayed.
# usage: python3 test_relay_update.py          (run.sh stage 1r)
# Part of the DroidNet PSI Pro fork. Copyright (c) 2026 Travis Cook. SPDX-License-Identifier: MIT
import base64
import hashlib
import heapq
import io
import os
import random
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

sys.dont_write_bytecode = True          # a __pycache__ in scripts/ would make the tree "-dirty"
SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "scripts", "relay_update.py")
sys.path.insert(0, os.path.dirname(SCRIPT))
import relay_update as ru  # noqa: E402

SECRET = "the-mesh-password"
MARKER = b"DROIDNET-IMAGE:PSI:qtpys3"


def make_image(pieces=60, marker=MARKER, chip=9, descriptor=0xABCD5432, version=b"new1234", size=None):
    """An app image as far as anyone here looks: header, app descriptor, version, marker, SHA-256 at the end."""
    body = bytearray(random.Random(1).randbytes(size - 32 if size else pieces * 192 - 50))
    body[0] = 0xE9
    body[12:14] = struct.pack("<H", chip)
    body[23] = 1
    body[32:36] = struct.pack("<I", descriptor)
    body[400:400 + len(version) + 2] = b"\0" + version + b"\0"
    body[500:500 + len(marker)] = marker
    return bytes(body) + hashlib.sha256(body).digest()


class Clock:
    def __init__(self):
        self.now, self.events, self.n = 0.0, [], 0

    def at(self, delay, what):
        self.n += 1
        heapq.heappush(self.events, (self.now + delay, self.n, what))

    def run(self, seconds):
        end = self.now + seconds
        while self.events and self.events[0][0] <= end:
            self.now, _, what = heapq.heappop(self.events)
            what()
        self.now = end


class Board:
    """The PSI: its update receiver, its trial, and #PSI."""

    def __init__(self, clock, number=5):
        self.clock, self.id = clock, number
        self.slot, self.version = "app0", "old1234"
        self.other = None                          # the previous firmware, while the new one is on trial
        self.armed = self.trial = False
        self.up = True
        self.hears_mesh = True                     # false: its new firmware crashes in the trial
        self.restarts = 0
        self.refuse_end = False
        self.image = None                          # a whole one that was taken
        self.session = self.relay_heard = None
        self.begins = 0
        self.dead_at = None                        # this many bytes, then silence for ever
        self.frozen_at = None                      # this many bytes, then it answers and never moves
        self.answers_info = True

    def tick(self):
        if self.session is not None and self.clock.now - self.relay_heard > 30:
            self.session = None

    def boot(self, slot, version, trial):
        self.restarts += 1
        self.up, self.session, self.armed = False, None, False

        def started():
            self.up, self.slot, self.version, self.trial = True, slot, version, trial
            if trial:
                self.clock.at(8 if self.hears_mesh else 30, self.trial_ends)
        self.clock.at(2.5, started)

    def trial_ends(self):
        self.trial = False
        if not self.hears_mesh:
            self.boot(*self.other, False)

    def packet(self, kind, session, answer, **p):
        self.tick()
        if not self.up:
            return
        if kind == "BEGIN":
            self.begins += 1
            self.session = None
            good = p["family"] == 1 and 0 < p["size"] <= 1966080 and not self.armed and not self.trial
            if good:
                self.session, self.size, self.data, self.relay_heard = session, p["size"], b"", self.clock.now
            answer(0, 0 if good else 1)
        elif kind == "DATA":
            if self.dead_at is not None and session == self.session and len(self.data) >= self.dead_at:
                return
            if session == self.session:
                self.relay_heard = self.clock.now
                stuck = self.frozen_at is not None and len(self.data) >= self.frozen_at
                if p["offset"] == len(self.data) and not stuck:
                    self.data += p["data"]
                answer(len(self.data), 0)
            else:
                answer(0, 1)
        elif kind == "END":
            good = session == self.session and len(self.data) == self.size and MARKER in self.data
            good = good and not self.refuse_end
            self.session = None
            answer(0, 0 if good else 1)
            if good:
                self.image = self.data
                self.other = (self.slot, self.version)
                version = self.image[401:self.image.index(b"\0", 401)].decode()
                self.boot("app1" if self.slot == "app0" else "app0", version, True)
        elif kind == "ABORT":
            if session == self.session:
                self.session = None
            answer(0, 0)

    def line(self, text, reply):
        self.tick()
        if not self.up or self.session is not None:     # lines wait during an update; none is needed here
            return
        if text == "!**M:v=idle":
            self.armed = False
        elif text == "#PSI" and self.answers_info:
            reply(f"#PS:INFO ver={self.version} board=qtpys3 slot={self.slot}")


class FakePort:
    """A WCB's USB port, the WCB, and the air between it and the board."""

    def __init__(self, seed=0, loss=0.0, repeat=0.0, delay=0.0, chars_lost=0.0, knows_board=True):
        self.clock = Clock()
        self.board = Board(self.clock)
        self.rng = random.Random(seed)
        self.loss, self.repeat, self.delay, self.chars_lost = loss, repeat, delay, chars_lost
        self.knows_board = knows_board
        self.out, self.inp, self.wire_free = b"", b"", 0.0
        self.lines, self.crc_drops, self.closed = [], 0, False
        self.lose_next = {}                        # "END" or "END answer" -> how many to lose for certain
        self.on_line = None                        # a test's own hook
        self.say(f"Password: {SECRET}")

    # -- what relay_update.py sees
    @property
    def in_waiting(self):
        return len(self.out)

    def read(self, n=1):
        if not self.out:
            self.clock.run(0.005)
        got, self.out = self.out[:n], self.out[n:]
        return got

    def write(self, data):
        self.inp += data
        while b"\r" in self.inp:
            line, self.inp = self.inp.split(b"\r", 1)
            line = line.decode("ascii")
            self.lines.append((self.clock.now, line))
            if self.on_line:
                self.on_line(line)
            if self.chars_lost and line.startswith("?OTA,DATA") and self.rng.random() < self.chars_lost:
                cut = self.rng.randrange(line.rindex(",") + 1, len(line) - 4)
                line = line[:cut] + line[cut + 4:]
            # 115200 baud: the line is there when its last character is
            self.wire_free = max(self.wire_free, self.clock.now) + (len(line) + 1) / 11520
            self.clock.at(self.wire_free - self.clock.now, lambda text=line: self.wcb(text))
        return len(data)

    def close(self):
        self.closed = True

    # -- the WCB
    def say(self, text):
        self.out += text.encode("utf-8") + b"\r\n"

    def air(self, what, deliver):
        if self.lose_next.get(what, 0) > 0:
            self.lose_next[what] -= 1
            return
        for _ in range(2 if self.rng.random() < self.repeat else 1):
            if self.rng.random() >= self.loss:
                self.clock.at(0.008 + self.rng.random() * self.delay, deliver)

    def wcb(self, line):
        if line.startswith(";w"):
            number, text = line[2:].split(",", 1)
            if not self.knows_board:
                self.say(f"WCB {number} is not a reachable target — it isn't a configured or learned peer.")
            elif int(number) == self.board.id:     # the WCB repeats a command until it is acknowledged
                if "idle" in text and self.lose_next.get("idle", 0) > 0:
                    self.lose_next["idle"] -= 1
                    return
                self.clock.at(0.01, lambda: self.board.line(text, lambda t: self.clock.at(0.02, lambda: self.say(t))))
            return
        assert line.startswith("?OTA,"), line
        kind, target, session, *rest = line[5:].split(",")
        p = {}
        if kind == "BEGIN":
            p = {"size": int(rest[0]), "family": int(rest[1])}
        elif kind == "DATA":
            offset, crc = rest[0].split(":")
            if zlib.crc32(f"{offset},{rest[1]}".encode()) != int(crc, 16):
                self.crc_drops += 1
                self.say(f"[OTA] relay DATA @{offset} DROPPED: crc 0 != {crc} (b64 {len(rest[1])} chars)")
                return
            p = {"offset": int(offset), "data": base64.b64decode(rest[1], validate=True)}
            assert len(p["data"]) <= 192
        else:
            assert kind in ("END", "ABORT") and not rest, line
        if int(target) != self.board.id:
            return
        session = int(session)
        assert 1 <= session <= 65535

        def answer(position, status):
            self.air(kind + " answer", lambda: self.say(f"[OTA:ACK,{target},{session},{position},{status}]"))
        self.air(kind, lambda: self.board.packet(kind, session, answer, **p))

    def sent(self, start):
        return [line for _, line in self.lines if line.startswith(start)]


class RelayUpdate(unittest.TestCase):
    def go(self, port, image=None, board=5):
        self.image = image or make_image()
        self.text = io.StringIO()
        updater = ru.Updater(port, board, self.image, now=lambda: port.clock.now, out=self.text, rng=random.Random(7))
        code = updater.run()
        self.assertNotIn(SECRET, self.text.getvalue())
        self.assertLess(port.clock.now, ru.TIME_LIMIT_S + 300, "it ran on and on")
        return code

    def test_a_clean_update(self):
        port = FakePort()
        port.board.armed = True
        self.assertEqual(self.go(port), ru.DONE, self.text.getvalue())
        self.assertEqual(port.board.image, self.image)
        self.assertEqual(port.board.slot, "app1")
        self.assertEqual(len(port.sent("?OTA,DATA")), 60)          # each piece once
        self.assertEqual(port.sent("?OTA,ABORT"), [])
        order = [line for _, line in port.lines]
        self.assertLess(order.index(";w5,!**M:v=idle"), order.index(port.sent("?OTA,BEGIN")[0]))
        times = [t for t, line in port.lines if line.startswith("?OTA,DATA")]
        self.assertGreaterEqual(min(b - a for a, b in zip(times, times[1:])), 0.0249)
        # It asked again after the trial, not only when the new firmware first spoke.
        asked = [t for t, line in port.lines if line == ";w5,#PSI"]
        self.assertGreater(asked[-1] - port.lines[order.index(port.sent("?OTA,END")[0])][0], 33)

    def test_the_lines_to_the_letter(self):
        port = FakePort()
        self.go(port)
        session = port.sent("?OTA,BEGIN")[0].split(",")[3]
        self.assertEqual(port.sent("?OTA,BEGIN"), [f"?OTA,BEGIN,5,{session},{len(self.image)},1"])
        b64 = base64.b64encode(self.image[192:384]).decode()
        crc = zlib.crc32(f"192,{b64}".encode())
        self.assertEqual(port.sent("?OTA,DATA")[1], f"?OTA,DATA,5,{session},192:{crc:08X},{b64}")
        self.assertEqual(port.sent("?OTA,END"), [f"?OTA,END,5,{session}"])
        for line in port.sent("?OTA,DATA"):
            self.assertRegex(line, r"^\?OTA,DATA,5,\d+,\d+:[0-9A-F]{8},[A-Za-z0-9+/=]+$")

    def test_at_most_eight_in_flight(self):
        port = FakePort(delay=0.0)
        port.board.dead_at = 0                                     # nothing is ever answered after BEGIN
        self.go(port)
        first = [t for t, line in port.lines if line.startswith("?OTA,DATA") and t < port.lines[0][0] + 12]
        offsets = [int(line.split(",")[4].split(":")[0]) for line in port.sent("?OTA,DATA")]
        self.assertTrue(first)
        self.assertEqual(max(offsets), 7 * 192)

    def test_losses_repeats_and_delays(self):
        drops = 0
        for seed in range(40):
            port = FakePort(seed, loss=0.03, repeat=0.05, delay=0.3, chars_lost=0.03)
            code = self.go(port)
            self.assertEqual(code, ru.DONE, f"seed {seed}: {self.text.getvalue()}")
            self.assertEqual(port.board.image, self.image, f"seed {seed}")
            drops += port.crc_drops
        self.assertGreater(drops, 20)

    def test_a_bad_link_never_lies_and_always_ends(self):
        seen = set()
        for seed in range(40):
            port = FakePort(seed, loss=0.35, repeat=0.2, delay=2.5)
            code = self.go(port)
            seen.add(code)
            if code == ru.DONE:
                self.assertEqual(port.board.image, self.image)
                self.assertEqual(port.board.slot, "app1")
            elif code == ru.FAILED:
                self.assertEqual(port.board.slot, "app0", f"seed {seed}: {self.text.getvalue()}")
        self.assertIn(ru.FAILED, seen)

    def test_one_loss_costs_one_window_at_most(self):
        def seconds(port):
            self.assertEqual(self.go(port), ru.DONE)
            return port.lines[-1][0]
        clean = seconds(FakePort())
        port = FakePort()
        port.lose_next = {"DATA": 1}
        self.assertLess(seconds(port), clean + 1.5)                # seen by the answers, not by the 2 s of silence
        self.assertLessEqual(len(port.sent("?OTA,DATA")), 60 + 8)

    def test_the_board_starts_over(self):
        """A BEGIN that the radio repeats late puts the board back at 0. Its position counts, not ours."""
        port = FakePort()

        def hook(line):
            if line.startswith("?OTA,DATA") and len(port.sent("?OTA,DATA")) == 30:
                port.board.data = b""
        port.on_line = hook
        self.assertEqual(self.go(port), ru.DONE, self.text.getvalue())

    def test_answers_of_another_update_do_not_count(self):
        port = FakePort()

        def hook(line):
            if line.startswith("?OTA,DATA"):
                session = int(line.split(",")[3])
                port.say(f"[OTA:ACK,5,{session + 1},0,1]")
                port.say(f"[OTA:ACK,6,{session},11000,0]")
        port.on_line = hook
        self.assertEqual(self.go(port), ru.DONE, self.text.getvalue())
        self.assertEqual(len(port.sent("?OTA,DATA")), 60)

    def test_a_late_answer_to_data_is_not_the_verdict(self):
        port = FakePort()
        port.board.refuse_end = True

        def hook(line):
            if line.startswith("?OTA,END"):
                port.say(f"[OTA:ACK,5,{line.split(',')[3]},{len(self.image)},0]")
        port.on_line = hook
        self.assertEqual(self.go(port), ru.FAILED)
        self.assertIn("refused the image", self.text.getvalue())

    def test_the_time_limit(self):
        limit, ru.TIME_LIMIT_S = ru.TIME_LIMIT_S, 1
        try:
            port = FakePort()
            self.assertEqual(self.go(port), ru.FAILED)
        finally:
            ru.TIME_LIMIT_S = limit
        self.assertEqual(len(port.sent("?OTA,ABORT")), 1)

    def test_the_idle_line_is_lost(self):
        port = FakePort()
        port.board.armed = True
        port.lose_next = {"idle": 1}
        self.assertEqual(self.go(port), ru.DONE, self.text.getvalue())

    def test_an_unanswered_begin_is_sent_again(self):
        for lost in ("BEGIN", "BEGIN answer"):
            port = FakePort()
            port.lose_next = {lost: 1}
            self.assertEqual(self.go(port), ru.DONE)
            begins = port.sent("?OTA,BEGIN")
            self.assertEqual(len(begins), 2)
            self.assertNotEqual(begins[0], begins[1])              # its own number, so a late answer is not mistaken

    def test_the_last_answer_is_lost_and_the_update_is_good(self):
        port = FakePort()
        port.lose_next = {"END answer": 1}
        self.assertEqual(self.go(port), ru.DONE, self.text.getvalue())
        self.assertEqual(port.board.restarts, 1)

    def test_end_is_lost(self):
        port = FakePort()
        port.lose_next = {"END": 1}
        self.assertEqual(self.go(port), ru.DONE, self.text.getvalue())

    def test_end_never_arrives(self):
        port = FakePort()
        port.lose_next = {"END": 99}
        self.assertEqual(self.go(port), ru.FAILED, self.text.getvalue())
        self.assertEqual(len(port.sent("?OTA,ABORT")), 1)
        self.assertEqual(port.board.slot, "app0")

    def test_the_board_refuses_the_image(self):
        port = FakePort()
        port.board.refuse_end = True
        self.assertEqual(self.go(port), ru.FAILED)
        self.assertIn("refused the image", self.text.getvalue())

    def test_a_show_the_idle_line_cannot_end(self):
        port = FakePort(knows_board=False)
        port.board.armed = True
        self.assertEqual(self.go(port), ru.FAILED)
        said = self.text.getvalue()
        self.assertLess(said.index("could not be sent"), said.index("refused to start"))
        for cause in ("a show", "trial", "too big", "ESP32-S3", "flash"):
            self.assertIn(cause, said[said.index("refused to start"):])
        self.assertLessEqual(port.board.begins, 3)

    def test_the_wcb_learns_the_board_after_the_first_line(self):
        """It was no target for the first #PSI and is one for the idle line: that one was sent."""
        port = FakePort(knows_board=False)
        port.board.armed = True

        def hook(line):
            port.knows_board = len(port.sent(";w")) > 1
        port.on_line = hook
        self.assertEqual(self.go(port), ru.DONE, self.text.getvalue())
        said = self.text.getvalue()
        self.assertNotIn("could not be sent", said)
        self.assertIn("Sent M:v=idle", said)

    def test_no_board_there(self):
        port = FakePort()
        self.assertEqual(self.go(port, board=6), ru.FAILED)
        self.assertIn("no answer", self.text.getvalue())
        self.assertEqual(len(port.sent("?OTA,ABORT")), 1)
        self.assertLess(port.clock.now, 60)

    def test_the_board_goes_silent_halfway(self):
        port = FakePort()
        port.board.dead_at = 30 * 192
        self.assertEqual(self.go(port), ru.FAILED)
        self.assertEqual(len(port.sent("?OTA,ABORT")), 1)
        self.assertLess(port.clock.now, 120)

    def test_a_position_that_never_moves(self):
        port = FakePort()
        port.board.frozen_at = 30 * 192
        self.assertEqual(self.go(port), ru.FAILED)
        self.assertEqual(len(port.sent("?OTA,ABORT")), 1)
        self.assertLess(port.clock.now, 120)

    def test_the_session_is_lost_halfway(self):
        port = FakePort()

        def hook(line):
            if line.startswith("?OTA,DATA") and len(port.sent("?OTA,DATA")) == 30:
                port.board.session = None
        port.on_line = hook
        self.assertEqual(self.go(port), ru.FAILED)
        self.assertIn("ended the update", self.text.getvalue())

    def test_the_new_firmware_goes_back(self):
        port = FakePort()
        port.board.hears_mesh = False
        self.assertEqual(self.go(port), ru.FAILED)
        self.assertIn("went back", self.text.getvalue())
        self.assertEqual(port.board.slot, "app0")

    def test_no_claim_without_an_answer(self):
        port = FakePort()
        port.board.answers_info = False
        self.assertEqual(self.go(port), ru.UNKNOWN)
        self.assertIn("NOT KNOWN", self.text.getvalue())
        # It answers afterwards, but the slot before the update was never seen.
        port = FakePort()
        port.board.answers_info = False

        def hook(line):
            port.board.answers_info = port.board.answers_info or line.startswith("?OTA,END")
        port.on_line = hook
        self.assertEqual(self.go(port), ru.UNKNOWN)

    def test_another_version_in_the_other_slot_is_not_a_success(self):
        port = FakePort()
        image = make_image(version=b"new1234")
        boot = port.board.boot
        port.board.boot = lambda slot, version, trial: boot(slot, "else999", trial)
        self.assertEqual(self.go(port, image), ru.UNKNOWN)

    def test_ctrl_c_and_a_lost_port(self):
        for stop in (KeyboardInterrupt, OSError("gone")):
            for when, code in (("?OTA,BEGIN", ru.FAILED), ("?OTA,DATA", ru.FAILED), ("?OTA,END", ru.UNKNOWN)):
                port = FakePort()

                def hook(line, when=when, stop=stop):
                    if line.startswith(when):
                        port.on_line = None
                        raise stop
                port.on_line = hook
                self.assertEqual(self.go(port), code, (stop, when, self.text.getvalue()))
                self.assertEqual(len(port.sent("?OTA,ABORT")), 1, (stop, when))

    def test_a_port_that_is_gone_for_good(self):
        port = FakePort()

        def hook(line):
            if len(port.sent("?OTA,DATA")) > 20:
                raise OSError("gone")
        port.on_line = hook
        self.assertEqual(self.go(port), ru.FAILED)


class ImageCheck(unittest.TestCase):
    def refused(self, data, why, marker=MARKER):
        with self.assertRaises(ru.NotAnUpdate) as e:
            ru.check_image(data, marker)
        self.assertIn(why, str(e.exception))

    def test_images(self):
        good = make_image()
        ru.check_image(good, MARKER)
        self.refused(b"", "not an ESP32 image")
        self.refused(b":100000000C94", "not an ESP32 image")
        self.refused(make_image(descriptor=0), "first flash")       # firmware.factory.bin, -full.bin
        self.refused(make_image(chip=0), "ESP32-S3")
        self.refused(make_image(marker=b"DROIDNET-IMAGE:FLTHY:qtp"), "DROIDNET-IMAGE:PSI:qtpys3")
        ru.check_image(make_image(marker=b"DROIDNET-IMAGE:FLTHY:qtp"), b"DROIDNET-IMAGE:FLTHY:qtp")
        self.refused(good[:-192], "cut off or damaged")
        self.refused(make_image(size=1966080 + 16), "too big")
        ru.check_image(make_image(size=1966080), MARKER)

    def test_the_real_ones(self):
        """The built images, when they are here. run.sh builds them in stage 12, after this one."""
        build = os.path.join(os.path.dirname(SCRIPT), "..", ".pio", "build", "PSIPro-qtpys3")
        if not os.path.exists(os.path.join(build, "firmware.factory.bin")):
            self.skipTest("no ESP32 build here")
        with open(os.path.join(build, "firmware.bin"), "rb") as f:
            ru.check_image(f.read(), MARKER)
        with open(os.path.join(build, "firmware.factory.bin"), "rb") as f:
            self.refused(f.read(), "first flash")


class CommandLine(unittest.TestCase):
    def run_it(self, *args):
        # A Python without pyserial: importing it fails.
        code = ("import sys, runpy; sys.dont_write_bytecode = True; sys.modules['serial'] = None; "
                "sys.argv = sys.argv[1:]; runpy.run_path(sys.argv[0], run_name='__main__')")
        return subprocess.run([sys.executable, "-c", code, SCRIPT, *args], capture_output=True, text=True, timeout=60)

    def test_help_and_usage_without_pyserial(self):
        r = self.run_it("--help")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("--marker", r.stdout)
        with tempfile.TemporaryDirectory() as d:
            good, bad = os.path.join(d, "good.bin"), os.path.join(d, "bad.bin")
            with open(good, "wb") as f:
                f.write(make_image())
            with open(bad, "wb") as f:
                f.write(make_image(descriptor=0))
            for args in (("port", "20", good), ("port", "0", good), ("port", "5", bad), ("port", "5", d + "/none")):
                r = self.run_it(*args)
                self.assertEqual(r.returncode, 2, args)
                self.assertNotIn("Traceback", r.stderr)
            r = self.run_it("port", "5", good)
            self.assertEqual(r.returncode, 2)
            self.assertIn("pyserial", r.stderr)


if __name__ == "__main__":
    unittest.main()
