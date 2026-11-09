"""Exports map terrain collision (with surface material and flags) for the in-game collision view.

Uses the viewer's Havok decoder on romfs/Phive/StaticCompoundBody. One file per map:
sd:/oottools/terrain/<Map>.bin, little endian:
  "OTTR" u32 version=1 f32 cell f32 originX f32 originZ u32 nx u32 nz u32 flagCount
  index nx*nz x { u32 offset; u32 count }      (cell (ix, iz) at ix + iz * nx; offset from file start)
  u64 flags[flagCount]
  per cell: f32 baseY, then count x triangle:
    s16 v[9]   x, z relative to the cell corner and y relative to baseY, in 1/32 units
    u8 material, u8 submaterial, u16 flag index, u8 edge mask, u8 pad
    edge mask bit i: edge v[i] -> v[i+1] is a surface border (material or flags change, or the mesh ends);
    bit 3 + i: the surface bends there by more than 40 degrees.

Usage: python make_terrain.py [out_dir] [map ...]
"""
import os
import re
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, 'viewer'))
import romfs  # noqa: E402
import havok  # noqa: E402

CELL = 16.0
Q = 32.0
SKIP_MATERIALS = (27, 41)  # AirWall (drawn from geom.bin), DropItem (items only)


def maps():
    base = romfs.path('Phive', 'StaticCompoundBody')
    out = set()
    for d in os.listdir(base):
        for f in os.listdir(os.path.join(base, d)):
            m = re.match(r'(.+?)(?:_X\d+_Z\d+)?\.Nin', f)
            if m:
                out.add(m.group(1))
    return sorted(out)


def load(name):
    tiles = havok.tiles_for(name + '_Static')
    T, M, S, F = [], [], [], []
    for key, path in tiles.items():
        t, _, m, s, f = havok.load_tile(path, key, tiles, None)
        if len(t):
            T.append(t); M.append(m); S.append(s); F.append(f)
    if not T:
        return None
    T, M, S, F = np.concatenate(T), np.concatenate(M), np.concatenate(S), np.concatenate(F)
    keep = ~np.isin(M, SKIP_MATERIALS) & np.all(np.isfinite(T), axis=(1, 2))
    return T[keep].astype(np.float32), M[keep], S[keep], F[keep]


def edge_masks(T, M, S, F):
    n = len(T)
    q = np.round(T * 64).astype(np.int64)
    normal = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
    normal /= np.linalg.norm(normal, axis=1, keepdims=True) + 1e-12
    surf = (M.astype(np.int64) << 8 | S.astype(np.int64)) * 1000003 + F.astype(np.int64)
    a = np.concatenate([q[:, 0], q[:, 1], q[:, 2]])
    b = np.concatenate([q[:, 1], q[:, 2], q[:, 0]])
    first = np.where((a[:, 0] < b[:, 0]) | ((a[:, 0] == b[:, 0]) & ((a[:, 1] < b[:, 1]) | ((a[:, 1] == b[:, 1]) & (a[:, 2] <= b[:, 2])))), True, False)
    lo = np.where(first[:, None], a, b)
    hi = np.where(first[:, None], b, a)
    key = np.concatenate([lo, hi], axis=1)
    tri = np.tile(np.arange(n), 3)
    which = np.repeat(np.arange(3), n)
    order = np.lexsort(key.T[::-1])
    key, tri, which = key[order], tri[order], which[order]
    same_next = np.all(key[1:] == key[:-1], axis=1)
    group_start = np.concatenate([[True], ~same_next])
    gid = np.cumsum(group_start) - 1
    counts = np.bincount(gid)
    border = counts[gid] != 2
    crease = np.zeros(len(key), bool)
    # Groups of exactly two: compare the two triangles; the first edge of the pair carries the result.
    pair = np.where((counts[gid] == 2) & group_start)[0]
    t0, t1 = tri[pair], tri[pair + 1]
    cos = np.einsum('ij,ij->i', normal[t0], normal[t1])
    border[pair] = surf[t0] != surf[t1]
    crease[pair] = (np.abs(cos) < np.cos(np.radians(40))) & ~border[pair]
    border[pair + 1] = False
    mask = np.zeros(n, np.uint8)
    np.bitwise_or.at(mask, tri[border], (1 << which[border]).astype(np.uint8))
    np.bitwise_or.at(mask, tri[crease], (8 << which[crease]).astype(np.uint8))
    return mask


def export(name, out_dir):
    data = load(name)
    if data is None:
        return 0
    T, M, S, F = data
    mask = edge_masks(T, M, S, F)
    centre = T.mean(1)
    lo = np.floor(centre.min(0)[[0, 2]] / CELL) * CELL
    hi = centre.max(0)[[0, 2]]
    nx = int((hi[0] - lo[0]) // CELL) + 1
    nz = int((hi[1] - lo[1]) // CELL) + 1
    ix = ((centre[:, 0] - lo[0]) // CELL).astype(np.int64)
    iz = ((centre[:, 2] - lo[1]) // CELL).astype(np.int64)
    cell = ix + iz * nx
    flags, findex = np.unique(F, return_inverse=True)
    if len(flags) > 65535:
        raise ValueError('too many flag combinations in ' + name)
    order = np.argsort(cell, kind='stable')
    header = struct.pack('<4sIfffIII', b'OTTR', 1, CELL, float(lo[0]), float(lo[1]), nx, nz, len(flags))
    index_size = nx * nz * 8
    offset = len(header) + index_size + len(flags) * 8
    index = np.zeros((nx * nz, 2), np.uint32)
    chunks = []
    starts = np.searchsorted(cell[order], np.arange(nx * nz + 1))
    rec = np.dtype([('v', '<i2', 9), ('m', 'u1'), ('s', 'u1'), ('f', '<u2'), ('e', 'u1'), ('pad', 'u1')])
    for c in range(nx * nz):
        sel = order[starts[c]:starts[c + 1]]
        if not len(sel):
            continue
        cx, cz = lo[0] + (c % nx) * CELL, lo[1] + (c // nx) * CELL
        t = T[sel]
        base_y = float(t[:, :, 1].min())
        rel = t - np.array([cx, base_y, cz], np.float32)
        v = np.clip(np.round(rel * Q), -32768, 32767).astype('<i2').reshape(-1, 9)
        r = np.zeros(len(sel), rec)
        r['v'], r['m'], r['s'], r['f'], r['e'] = v, M[sel], S[sel], findex[sel], mask[sel]
        blob = struct.pack('<f', base_y) + r.tobytes()
        index[c] = (offset, len(sel))
        chunks.append(blob)
        offset += len(blob)
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, name + '.bin'), 'wb') as f:
        f.write(header + index.tobytes() + flags.astype('<u8').tobytes() + b''.join(chunks))
    return len(T)


def main():
    romfs.load_config()
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'mod', 'terrain')
    names = sys.argv[2:] or maps()
    for name in names:
        n = export(name, out_dir)
        print(name, n, flush=True)


if __name__ == '__main__':
    main()
