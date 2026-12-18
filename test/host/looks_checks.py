#!/usr/bin/env python3
# Part of the DroidNet PSI Pro fork's host harness. Copyright (c) 2026 Travis Cook.
# SPDX-License-Identifier: MIT
"""The ESP32 build's own looks, modes 23 to 35 (include/psi_looks.h), run on the real firmware through the capture
driver: every look draws and moves, the four events end on time with |seconds and always-on as the README says,
another command takes over, addressing and the rear panel's colours, and each look's own behaviour (heartbeat timing,
radar blips, rain in every column, a shooting star, fire at the edges). Run by run.sh stage [11b].

usage: looks_checks.py <capture driver> <mode logger> <scratch dir>
  the capture driver is golden_native.cpp built with -DPSI_MESH, the mode logger the same with -DPSI_MODE_LOG"""
import os, re, subprocess, sys

DRV, LOG, TMP = sys.argv[1], sys.argv[2], sys.argv[3]
HERE = os.path.dirname(os.path.abspath(__file__))
REC = 4 + 1 + 48 * 3
fails = []

def load(p):
    data = open(p, 'rb').read()
    i = data.index(b'FRAMES\n') + 7
    frames = []
    for off in range(i, len(data) - REC + 1, REC):
        t = int.from_bytes(data[off:off + 4], 'little')
        px = [tuple(data[off + 5 + k * 3: off + 8 + k * 3]) for k in range(48)]
        frames.append((t, data[off + 4], px))
    return frames

def led_map():
    """LED index -> (column, row), from ledMatrix in include/config.h."""
    src = open(os.path.join(HERE, '..', '..', 'include', 'config.h')).read()
    body = src[src.index('ledMatrix[COLUMNS][LEDS_PER_COLUMN]'):]
    body = body[body.index('{') + 1:]
    m = {}
    for c, row in enumerate(re.findall(r'\{([^}]*)\}', body)[:10]):
        for r, v in enumerate([int(x) for x in row.split(',') if x.strip()]):
            if v >= 0:
                m[v] = (c, r)
    assert len(m) == 48, len(m)
    return m

def cap(cmd, ms, jumper='front', ee='00,01,ff', seed=1):
    out = os.path.join(TMP, 'looks.psig')
    r = subprocess.run([DRV, '--cmd', cmd, '--ms', str(ms), '--jumper', jumper, '--eeprom', ee,
                        '--seed', str(seed), '--out', out], capture_output=True, text=True, timeout=300)
    if r.returncode:
        raise SystemExit(f'driver failed for {cmd}: {r.stderr}')
    return load(out)

def check(ok, what):
    print('      ' + ('ok   ' if ok else 'FAIL ') + what)
    if not ok:
        fails.append(what)

def diverge(a, b):
    """First time the two captures differ (None if they never do)."""
    for fa, fb in zip(a, b):
        if fa[2] != fb[2]:
            return fa[0]
    return None

def lum(px):
    return sum(r + g + b for r, g, b in px) / (48 * 3 * 255)

LOOKS = range(23, 36)
EVENTS = {28: 4000, 32: 5500, 34: 5000, 35: 4600}

# 1. Each look renders, every frame within ~26 ms, the panel is not frozen, and it never draws nothing for long.
for m in LOOKS:
    fr = cap(f'0T{m}', 20000)
    run = [f for f in fr if f[0] >= 100 and f[0] < (EVENTS.get(m, 20000) - 50)]
    gaps = [b[0] - a[0] for a, b in zip(run, run[1:])]
    check(gaps and max(gaps) <= 30, f'mode {m}: a frame at least every 30 ms (max gap {max(gaps) if gaps else None})')
    changes = sum(1 for a, b in zip(run, run[1:]) if a[2] != b[2])
    check(changes > len(run) * 0.3, f'mode {m}: the picture moves ({changes} changes in {len(run)} frames)')
    # longest stretch with every LED off
    longest, start = 0, None
    for f in run:
        if lum(f[2]) == 0:
            start = f[0] if start is None else start
            longest = max(longest, f[0] - start)
        else:
            start = None
    allowed = {35: 400, 34: 0, 32: 2000}.get(m, 0)   # boot has its dark gaps; warp starts nearly empty
    if m == 34:
        allowed = 700
    check(longest <= max(allowed, 60), f'mode {m}: longest all-dark stretch {longest} ms (allowed {allowed})')
    check(all(f[1] == 200 for f in run), f'mode {m}: shown at the brightness the swipe uses (200: the firmware caps it)')

# 2/3. Events end by themselves, always-on or not, and |seconds sets their length. Probe: a running mode ignores its
# own command again, a finished one starts over. So the same command sent again just before the end changes nothing,
# and just after it, starts the look again.
def end_time(cmd, ms, ee='00,01,ff'):
    """When the mode hands back to the default pattern (1), from the firmware's own lastPSIeventCode."""
    r = subprocess.run([LOG, '--cmd', cmd, '--ms', str(ms), '--jumper', 'front', '--eeprom', ee,
                        '--out', os.devnull], capture_output=True, text=True, timeout=300)
    if r.returncode:
        raise SystemExit(f'mode_log failed for {cmd}: {r.stderr}')
    seen = [tuple(map(int, l.split()[1:])) for l in r.stderr.splitlines() if l.startswith('MODE ')]
    started = False
    for t, code in seen:
        if code != 1:
            started = True
        elif started:
            return t
    return None
def ends_between(cmd, lo, hi, ee='00,01,ff'):
    t = end_time(cmd, hi + 1500, ee)
    return t is not None and lo <= t <= hi
for m, n in EVENTS.items():
    for ee in ('00,01,ff', '01,01,ff'):
        check(ends_between(f'0T{m}', n - 40, n + 60, ee), f'mode {m} (eeprom {ee}): ends between {n - 40} and {n + 60} ms')
    a = cap(f'0T{m}', n + 3000)
    tail = [f for f in a if f[0] > n + 200]
    cols = {px for f in tail for px in f[2]}
    check(cols <= {(0, 0, 255), (255, 0, 0), (0, 0, 0)}, f'mode {m}: after it, only the swipe colours')
    for secs in (2, 9):
        check(ends_between(f'0T{m}|{secs}', secs * 1000 - 40, secs * 1000 + 60), f'mode {m}|{secs}: ends at {secs} s')
    check(not ends_between(f'0T{m}|256', 20000, 20100), f'mode {m}|256: still running at 20 s')

# 4. Looks that run on: no end without |seconds; with |seconds they end (always-on off) or keep going (always-on on).
for m in (23, 27, 31):
    a = cap(f'0T{m}', 12000)
    b = cap(f'0T{m}|256', 12000)
    check(diverge(a, b) is None, f'mode {m}: runs on with no |seconds')
    a = cap(f'0T{m}|3', 6000)
    t = diverge(a, cap(f'0T{m}|256', 6000))
    check(t is not None and 3000 <= t <= 3060, f'mode {m}|3, always-on off: ends at {t} ms')
    a = cap(f'0T{m}|3', 6000, ee='01,01,ff')
    t = diverge(a, cap(f'0T{m}|256', 6000, ee='01,01,ff'))
    check(t is None, f'mode {m}|3, always-on on: keeps going as every mode does ({t})')

# 5. Another command takes over at once, and a look can follow a look.
a = cap('0@0T26;2000@0T0', 3000)
check(all(lum(f[2]) == 0 for f in a if f[0] > 2030), 'breathe, then 0T0 at 2 s: dark from then on')
a = cap('0@0T35;1000@0T23', 3000)
b = cap('0T23', 2000)
c = cap('0T35', 3000)
check(diverge(a, c) is not None and diverge(a, c) <= 1030 and lum(a[-1][2]) > 0, 'boot, then plasma at 1 s: plasma takes over at once')

# 6. Addressing: 4 is the front PSI, 5 the rear.
fr = cap('4T24', 1500, jumper='front'); check(any(lum(f[2]) > 0 and f[0] > 200 and f[2] != fr[0][2] for f in fr), '4T24 on a front PSI: fire')
rr = cap('4T24', 1500, jumper='rear')
sw = cap('0T1', 1500, jumper='rear')
check(diverge(rr, sw) is None, '4T24 on a rear PSI: ignored, still the default pattern')
rr = cap('5T26', 3000, jumper='rear')
cols = {px for f in rr for px in f[2]}
check(all(b == 0 and r == 0 for r, g, b in cols), '5T26 on a rear PSI: breathes in green only')

# 7. Rear colours: the panel's own colours, no front blue in the colour looks.
for m in (23, 25, 26, 30, 31):
    rr = cap(f'0T{m}', 4000, jumper='rear')
    blue = max(b for f in rr for (r, g, b) in f[2])
    check(blue == 0, f'mode {m} on a rear PSI: no blue (max blue {blue})')

# 8. Heartbeat: two thumps a beat, about 70 a minute.
fr = cap('0T25', 6000)
cent = [(f[0], f[2][23][0]) for f in fr if f[0] > 900]   # a centre LED's red
peaks = [cent[i][0] for i in range(1, len(cent) - 1) if cent[i][1] > cent[i - 1][1] and cent[i][1] >= cent[i + 1][1] and cent[i][1] > 60]
gaps = sorted(set(round((b - a) / 10) * 10 for a, b in zip(peaks, peaks[1:])))
check(len(peaks) >= 8, f'heartbeat: {len(peaks)} thumps in 5 s ({peaks[:6]})')
iv = [b - a for a, b in zip(peaks, peaks[1:])]
check(all(200 <= x <= 300 or 560 <= x <= 660 for x in iv), f'heartbeat: thumps 250 ms then ~610 ms apart ({iv[:8]})')

# 9. Radar blips move on; rain reaches every column; a shooting star shows.
fr = cap('0T31', 30000)
blipLeds = set()
for f in fr:
    for i, (r, g, b) in enumerate(f[2]):
        if r > 40:
            blipLeds.add(i)
check(len(blipLeds) > 3, f'radar: blips at {len(blipLeds)} different LEDs in 30 s')
fr = cap('0T27', 10000)
m_ = led_map()
colsHit = {m_[i][0] for f in fr for i, px in enumerate(f[2]) if sum(px) > 300}
check(colsHit == set(range(10)), f'rain: drops in every column ({sorted(colsHit)})')
fr = cap('0T33', 20000)
rowRuns = 0
for f in fr:
    for row in range(6):
        lit = [i for i, px in enumerate(f[2]) if m_[i][1] == row and px[0] > 200 and px[1] > 200 and px[2] > 200]
        if len(lit) >= 2:
            rowRuns += 1
check(rowRuns > 5, f'stars: a shooting star seen ({rowRuns} frames with a bright run)')

# 9b. Fire reaches the edge columns, whose only LEDs are rows 2 and 3 (no row below them to heat them from).
fr = cap('0T24', 8000, seed=3)
for i in (14, 23, 24, 33):
    check(max(sum(f[2][i]) for f in fr) > 30, f'fire: edge LED {i} lights')

# 10. Several seeds: no crash, no sanitizer report, for every look.
for seed in (2, 3, 7, 99):
    for m in LOOKS:
        cap(f'0T{m}', 7000, seed=seed)
check(True, 'every look, four more seeds, 7 s each: no crash and no sanitizer report')

print(f'      {len(fails)} failed')
sys.exit(1 if fails else 0)
