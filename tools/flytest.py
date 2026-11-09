"""Flies Link from A to B frame by frame and reports where the game would void him.

python flytest.py X1 Z1 X2 Z2 --heights 118 122 126 [--speed 0.3] [--settle 20]

For each height: pauses the game, turns on the mod's no-void (voids are blocked but still counted), puts Link at
A in the air and lets the void probe settle, then moves him towards B by --speed units per game frame, one frame
at a time. After every frame it reads the game's void check. Link goes back to where he was at the end.
Teleporting ignores walls: "blocked" means the game pushed Link sideways away from where he was put (a wall).
"""
import argparse
import math
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from client import Game  # noqa: E402

PROBE = '<IIII3fBBBBff3fII'
FRAME_COUNTER = 0x4E84BA0


class Runner:
    def __init__(self, g):
        self.g = g
        self.base = g.status()['main_base']

    def frame(self):
        return struct.unpack('<I', self.g.read(self.base + FRAME_COUNTER, 4))[0]

    def step(self):
        f0 = self.frame()
        self.g.step(1)
        t0 = time.time()
        while self.frame() == f0:
            if time.time() - t0 > 2:
                raise RuntimeError('the game did not advance a frame (is the emulator window paused or minimized?)')
            time.sleep(0.002)

    def ready(self, rescan=False):
        """Waits for the mod's physics records; the scan only runs while the game runs."""
        if self.g.physics(rescan) > 0 and not rescan: return
        paused = self.g.pause()
        self.g.pause(False)
        try:
            t0 = time.time()
            while self.g.physics() <= 0:
                if time.time() - t0 > 60: raise RuntimeError('physics records not found (move Link a little and retry)')
                time.sleep(0.5)
        finally:
            self.g.pause(paused)

    def teleport(self, x, y, z):
        for _ in range(20):
            try:
                self.g.teleport(x, y, z); return
            except RuntimeError:
                self.ready()
        raise RuntimeError('teleport keeps failing')

    def probe(self):
        v = struct.unpack_from(PROBE, self.g.call('anchor_probe'))
        return {'moves': v[1], 'point': v[4:7], 'sideways': v[12], 'link': v[13:16], 'abyss': v[16]}


def fly(r, a, b, y, speed, settle):
    g = r
    length = math.hypot(b[0] - a[0], b[1] - a[1])
    n = max(1, int(length / speed))
    for attempt in range(4):
        for _ in range(settle):
            g.teleport(a[0], y, a[1])
            r.step()
        lx, _, lz = r.probe()['link']
        if math.hypot(lx - a[0], lz - a[1]) < 1.0: break
        # Teleports stopped moving Link (stale physics records, e.g. after he was stuck): find them again.
        r.ready(rescan=True)
    else:
        raise RuntimeError('could not put Link at A')
    p = r.probe()
    abyss0, worst, voided_at, pushed = p['abyss'], 0.0, None, None
    for i in range(n + 1):
        t = i / n
        x, z = a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t
        g.teleport(x, y, z)
        r.step()
        p = r.probe()
        lx, ly, lz = p['link']
        off = math.hypot(lx - x, lz - z)
        if pushed is None and off > 1.0:
            pushed = (t * length, (lx, ly, lz))
        worst = max(worst, p['sideways'])
        if voided_at is None and p['abyss'] != abyss0:
            voided_at = (t * length, (x, y, z), p['point'], p['sideways'])
    return length, worst, voided_at, pushed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('coords', type=float, nargs=4, metavar=('X1', 'Z1', 'X2', 'Z2'))
    ap.add_argument('--heights', type=float, nargs='+', required=True)
    ap.add_argument('--speed', type=float, default=0.3, help='units per game frame')
    ap.add_argument('--settle', type=int, default=20, help='frames held at A before moving')
    args = ap.parse_args()
    g = Game()
    r = Runner(g)
    hx, hy, hz = g.link()['pos']
    a, b = args.coords[:2], args.coords[2:]
    print('waiting for the physics records...', flush=True)
    r.ready()
    was_paused = g.pause()
    g.toggle(2, True)
    g.pause(True)
    try:
        print('A (%.1f, %.1f) -> B (%.1f, %.1f), %.2f units per frame' % (*a, *b, args.speed))
        for y in args.heights:
            length, worst, voided, pushed = fly(r, a, b, y, args.speed, args.settle)
            line = 'y %6.1f: ' % y
            if voided:
                d, (x, _, z), pt, side = voided
                line += 'VOID after %.1f of %.1f units at (%.1f, %.1f): %.1f sideways from (%.1f, %.1f, %.1f)' % (d, length, x, z, side, *pt)
            else:
                line += 'made it, %.1f units, worst sideways %.1f / 8' % (length, worst)
            if pushed:
                line += '   [blocked after %.1f units, Link held at (%.1f, %.1f, %.1f): wall]' % (pushed[0], *pushed[1])
            print(line, flush=True)
    finally:
        for undo in (lambda: g.pause(was_paused), lambda: r.teleport(hx, hy + 0.5, hz), lambda: g.toggle(2, False)):
            try:
                undo()
            except Exception as e:
                print('cleanup:', e)


if __name__ == '__main__':
    main()
