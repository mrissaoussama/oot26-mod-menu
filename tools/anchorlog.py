"""Logs the void point updates while you play (needs the mod's AnchorProbe server command).

python anchorlog.py [seconds] [out.csv]
Writes one row whenever the update state, the flag word or the check-off bit changes, and prints a summary of
which flag words came with updates and which with frozen points.
"""
import collections
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from client import Game

BITS = ['LadderUp', 'Ladder', 'Slip', 'LadderSide', 'Abyss', 'NarrowPlace', 'FlowFall', 'InvalidateRestartPosForHorse',
        'NoPreventFall', 'NoStick', 'IndoorCamera', 'IndoorWithWall', 'IndoorWithRoof', 'IndoorStatIgnore', 'Wet',
        'EdgeOfTheWorld', 'DisableRespawn', 'DisableSurfaceVelocity', 'DisableImpulse', 'DontIgnoreInertiaForce',
        'DontGenerateNavMesh', 'Unridable', 'DisableContactExceptAlready', 'ForbiddenGeneratingEnemy',
        'ForbiddenGeneratingEnemyLeeverBig', 'ForbiddenGeneratingAnimal', 'ForbiddenGeneratingInsect',
        'ForbiddenGeneratingFish', 'ForbiddenGeneratingBird', 'ForbiddenGeneratingMaterial', 'NonEnemySearch',
        'IgnoredByNavMesh', 'Spike_Y_Minus', 'Invalid_00', 'BakeInstanceID', 'Fruit', 'ForbiddenPlayerWaitNarrow',
        'Invalid_02', 'CameraAtBlock', 'IgnoreAttach', 'Climb', 'NoClamber', 'JumpField', 'DelayClamber', 'StickHookshot',
        'CameraChange', 'ForbiddenExclusionGuay', 'GlassTruthPassThrough', 'SlipWithoutHeavyBoot', 'ThroughPlayerAttack',
        'HookshotEffective', 'NoHandClamber', 'Invalid_03', 'CameraPassThroughWhenOccluded', 'DisableCGOForNavMesh',
        'CameraPassThroughUnder', 'Fountain', 'Low2dVolume', 'FallLiftedCucco', 'WallWater',
        'ForbiddenAllIfPlayerContacting', 'ForbiddenCreateDrop', 'Filter_Air', 'GlassTruthPassThroughFloor']


def names(flags):
    return ' '.join(BITS[b] for b in range(64) if flags >> b & 1) or '-'


def main(seconds=120.0, out='anchorlog.csv'):
    g = Game()
    fmt = '<IIQ3fBBHff3fII'
    size = struct.calcsize(fmt)
    stats = collections.Counter()
    last_key, last_moves = None, None
    t0 = time.time()
    with open(out, 'w') as f:
        f.write('t,link_x,link_y,link_z,point_x,point_y,point_z,sideways,updated,check_off,flags,flag_names\n')
        while time.time() - t0 < seconds:
            b = g.call('anchor_probe')
            if len(b) < size:
                print('server has no AnchorProbe command: restart the game with the new mod build')
                return
            calls, moves, flags, px, py, pz, moved, off, _, radius, side, lx, ly, lz, ab, bl = struct.unpack_from(fmt, b)
            updated = last_moves is not None and moves != last_moves
            last_moves = moves
            stats[(flags, updated)] += 1
            key = (flags, updated, off)
            if key != last_key:
                last_key = key
                row = '%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%d,%d,0x%x,%s' % (
                    time.time() - t0, lx, ly, lz, px, py, pz, side, updated, off, flags, names(flags))
                f.write(row + '\n')
                f.flush()
                print(('UPDATE ' if updated else 'frozen ') + ('chkOFF ' if off else '') +
                      'link (%.1f %.1f %.1f) side %.1f flags 0x%x %s' % (lx, ly, lz, side, flags, names(flags)))
            time.sleep(0.05)
    print('\nflag word -> polls with updates / frozen')
    for fl in sorted({k[0] for k in stats}):
        print('  0x%-16x upd %5d  frozen %5d  %s' % (fl, stats[(fl, True)], stats[(fl, False)], names(fl)))


if __name__ == '__main__':
    main(float(sys.argv[1]) if len(sys.argv) > 1 else 120.0, sys.argv[2] if len(sys.argv) > 2 else 'anchorlog.csv')
