"""Side view of a route: void safety per height plus the walls the route crosses.

python slice.py X1 Z1 X2 Z2 [--y Y0 Y1] [--map KokiriForest_Child] [--out slice.png]

Runs the game's void probe (64 rays, mod server needed) on the vertical plane from (X1, Z1) to (X2, Z2) and
cuts the map's collision with the same plane. In the picture, distance along the route goes left to right and
height goes up. Background: green = nearest probe hit under 6 sideways, yellow 6..8, red 8 or more (voided while
in the air). Lines: white terrain, pink air-wall material, red invisible walls, yellow climb walls, blue push
walls, orange safe-path areas, purple void-out areas, light green loading zones, cyan objects.
"""
import argparse
import json
import math
import os
import sys
import time

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, 'viewer'))
import romfs  # noqa: E402
import havok  # noqa: E402
from client import Game  # noqa: E402

KIND_COL = {'player': (255, 40, 40), 'climb': (255, 220, 0), 'push': (60, 140, 255), 'safepath': (255, 150, 40),
            'void': (170, 60, 255), 'loading': (140, 255, 60), 'object': (90, 230, 255)}
TERRAIN_COL, AIRWALL_COL = (230, 230, 230), (255, 120, 200)


def cut(tris, a, d, n, length, pad=1.0):
    """Segments where triangles cross the vertical plane through a with direction d (unit, xz) and normal n.
    Returns [(s0, y0, s1, y1)] with s = distance along the route."""
    if not len(tris):
        return np.zeros((0, 4), np.float32)
    rel = tris - a
    side = rel[..., 0] * n[0] + rel[..., 2] * n[2]
    along = rel[..., 0] * d[0] + rel[..., 2] * d[2]
    keep = (side.min(1) <= 0) & (side.max(1) >= 0) & (along.max(1) >= -pad) & (along.min(1) <= length + pad)
    rel, side, along = rel[keep], side[keep], along[keep]
    out = []
    for t in range(len(rel)):
        pts = []
        for i, j in ((0, 1), (1, 2), (2, 0)):
            si, sj = side[t, i], side[t, j]
            if (si <= 0) != (sj <= 0) and si != sj:
                f = si / (si - sj)
                pts.append((along[t, i] + f * (along[t, j] - along[t, i]), rel[t, i, 1] + f * (rel[t, j, 1] - rel[t, i, 1]) + a[1]))
        if len(pts) >= 2:
            out.append((pts[0][0], pts[0][1], pts[1][0], pts[1][1]))
    return np.array(out, np.float32).reshape(-1, 4)


def load_terrain(map_name):
    tris, mats = [], []
    tiles = havok.tiles_for(map_name + '_Static')
    for key, path in tiles.items():
        t, _, m, s, f = havok.load_tile(path, key, tiles, None)
        if len(t):
            tris.append(t); mats.append(m)
    if not tris:
        return np.zeros((0, 3, 3), np.float32), np.zeros(0, int)
    return np.concatenate(tris).astype(np.float32), np.concatenate(mats)


def load_geom(map_name):
    geom = json.load(open(os.path.join(ROOT, 'viewer', 'geom.json')))
    out = {}
    for o in geom:
        if not o['scene'].startswith(map_name) or o['kind'] not in KIND_COL:
            continue
        for poly in o['polys']:
            p = np.asarray(poly, np.float32)
            if len(p) < 3:
                continue
            out.setdefault(o['kind'], []).append(np.stack([np.repeat(p[:1], len(p) - 2, 0), p[1:-1], p[2:]], 1))
    return {k: np.concatenate(v) for k, v in out.items()}


def probe(a, d, length, y0, y1):
    """Probe samples on the plane, at most 4096 points: returns (ds, dy, grid of sideways)."""
    g = Game()
    ds = dy = 1.0
    while (int(length / ds) + 1) * (int((y1 - y0) / dy) + 1) > 4096:
        ds *= 1.1; dy *= 1.1
    nu, nv = int(length / ds) + 1, int((y1 - y0) / dy) + 1
    g.void_map_plane((a[0], y0, a[2]), (d[0] * ds, 0, d[2] * ds), (0, dy, 0), nu, nv)
    t0 = time.time()
    while True:
        time.sleep(1.0)
        head, samples = g.void_map_fetch()
        print('\rprobe %d / %d (%.0fs)' % (head['done'], head['total'], time.time() - t0), end='', flush=True)
        if head['status'] != 1:
            break
    print()
    side = np.full((nv, nu), -1.0, np.float32)
    for k, s in enumerate(samples[:nu * nv]):
        side[k // nu, k % nu] = s[1]
    return ds, dy, side


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('coords', type=float, nargs=4, metavar=('X1', 'Z1', 'X2', 'Z2'))
    ap.add_argument('--y', type=float, nargs=2, default=(105.0, 165.0))
    ap.add_argument('--map', default='KokiriForest_Child')
    ap.add_argument('--out', default='slice.png')
    ap.add_argument('--scale', type=int, default=10, help='pixels per unit')
    ap.add_argument('--no-probe', action='store_true', help='walls only (no mod server needed)')
    args = ap.parse_args()
    romfs.load_config()
    x1, z1, x2, z2 = args.coords
    y0, y1 = args.y
    length = math.hypot(x2 - x1, z2 - z1)
    d = np.array([(x2 - x1) / length, 0, (z2 - z1) / length], np.float32)
    n = np.array([-d[2], 0, d[0]], np.float32)
    a = np.array([x1, 0, z1], np.float32)

    if args.no_probe:
        ds, dy, side = 1.0, 1.0, np.zeros((0, 0), np.float32)
    else:
        ds, dy, side = probe(np.array([x1, 0, z1]), d, length, y0, y1)
    print('loading collision...')
    tt, tm = load_terrain(args.map)
    geom = load_geom(args.map)

    S = args.scale
    W, H = int(length * S) + 80, int((y1 - y0) * S) + 40
    img = Image.new('RGB', (W, H), (20, 20, 24))
    dr = ImageDraw.Draw(img, 'RGBA')
    px = lambda s, y: (40 + s * S, H - 20 - (y - y0) * S)
    for j in range(side.shape[0]):
        for i in range(side.shape[1]):
            v = side[j, i]
            col = (200, 40, 40, 150) if v < 0 or v >= 8 else (220, 190, 0, 150) if v >= 6 else (40, 190, 70, 120)
            s0, yy = i * ds - ds / 2, y0 + j * dy - dy / 2
            (ax, ay), (bx, by) = px(s0, yy), px(s0 + ds, yy + dy)
            dr.rectangle([ax, by, bx, ay], fill=col)
    for y in range(int(math.ceil(y0 / 5) * 5), int(y1) + 1, 5):
        _, py = px(0, y)
        dr.line([(40, py), (W, py)], fill=(255, 255, 255, 40))
        dr.text((2, py - 6), '%d' % y, fill=(200, 200, 200))
    for s in range(0, int(length) + 1, 10):
        qx, _ = px(s, y0)
        dr.line([(qx, 0), (qx, H - 20)], fill=(255, 255, 255, 30))
        dr.text((qx + 2, H - 16), '%d' % s, fill=(200, 200, 200))

    def draw(segs, col, w=2):
        for s0, ya, s1, yb in segs:
            dr.line([px(s0, ya), px(s1, yb)], fill=col, width=w)
    air = tm == 27
    draw(cut(tt[~air], a, d, n, length), TERRAIN_COL)
    draw(cut(tt[air], a, d, n, length), AIRWALL_COL)
    for k, tr in geom.items():
        draw(cut(tr, a, d, n, length), KIND_COL[k], 3 if k == 'player' else 2)
    dr.text((44, 4), 'from (%.1f, %.1f) to (%.1f, %.1f), %.1f units; height %.0f..%.0f' % (x1, z1, x2, z2, length, y0, y1), fill=(255, 255, 255))
    out = os.path.abspath(args.out)
    img.save(out)
    print('wrote', out)


if __name__ == '__main__':
    main()
