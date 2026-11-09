"""Logs the void point updates while you play (needs the mod's AnchorProbe server command).

python anchorlog.py [seconds] [out.csv]
The point is the nearest hit of the game's 64-ray probe around Link; it is replaced only by a hit nearer in 3D.
Writes one row whenever the point is replaced or kept again, the valid bit or the check-off bit changes.
"""
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from client import Game

FMT = '<IIII3fBBBBff3fII'


def main(seconds=120.0, out='anchorlog.csv'):
    g = Game()
    size = struct.calcsize(FMT)
    last_key, last_moves = None, None
    updates = kept = 0
    t0 = time.time()
    with open(out, 'w') as f:
        f.write('t,link_x,link_y,link_z,point_x,point_y,point_z,sideways,distance3d,updated,valid,check_off,hit_attr\n')
        while time.time() - t0 < seconds:
            b = g.call('anchor_probe')
            if len(b) < size:
                print('server has the old AnchorProbe reply: restart the game with the new mod build')
                return
            (calls, moves, attr, phase, px, py, pz, moved, off, valid, reset, d3, side, lx, ly, lz, ab, bl) = struct.unpack_from(FMT, b)
            updated = last_moves is not None and moves != last_moves
            last_moves = moves
            updates += updated
            kept += not updated
            key = (updated, valid, off)
            if key != last_key:
                last_key = key
                f.write('%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%d,%d,%d,0x%x\n' % (
                    time.time() - t0, lx, ly, lz, px, py, pz, side, d3, updated, valid, off, attr))
                f.flush()
                print('%-8s%s%s link (%.1f %.1f %.1f) point (%.1f %.1f %.1f) side %.2f 3d %.2f attr 0x%x' % (
                    'UPDATE' if updated else 'kept', '' if valid else ' INVALID', ' chkOFF' if off else '',
                    lx, ly, lz, px, py, pz, side, d3, attr))
            time.sleep(0.05)
    print('\npolls with the point replaced %d, kept %d' % (updates, kept))


if __name__ == '__main__':
    main(float(sys.argv[1]) if len(sys.argv) > 1 else 120.0, sys.argv[2] if len(sys.argv) > 2 else 'anchorlog.csv')
