"""Builds geom.bin for the in-game collision view from viewer/geom.json.

Layout (little endian), version 2:
  "OTGM" u32 version=2 u32 maps u32 condOffset u32 condSize
  maps x { char name[48]; u32 edgeOffset; u32 edgeCount; u32 faceOffset; u32 faceCount }
  edges x { f32 a[3]; f32 b[3]; u8 kind; u8 pad; u16 cond }                (28 bytes), grouped by map
  faces x { f32 v[3][3]; u8 kind; u8 pad; u16 cond }                       (40 bytes): up-facing sides of void zones
  conditions (at condOffset):
    u32 enums; enums x { u32 fieldHash; u32 count; count x { u32 valueHash; char name[12] } }
    u32 conds; conds x u32 offset (from the start of the code); code
  Condition 0 is "always". Code is prefix: 01 true, 02 false, 03 unknown,
  10 step (u8 enum, u32 trueMask, u32 falseMask: bits over that enum's values; other values unknown),
  11 bool (u32 GameData hash), 20 and (u8 n, n args), 21 or (u8 n, n args), 22 not (1 arg).

The map name is the layout name without _Static/_Dynamic (the save's "map" string).
"""
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, 'viewer'))
KINDS = ['player', 'other', 'object', 'void', 'norespawn', 'loading', 'climb', 'push', 'safepath', 'event', 'whirlpool']


def enums():
    import build_data, romfs
    if not romfs.ROOT: romfs.load_config()
    build_data.enum_values('')
    return build_data


class Conditions:
    def __init__(self):
        self.enums = []      # [(field hash, [(value name, value hash)])]
        self.codes = [b'']
        self.index = {b'': 0}

    def encode(self, c):
        op = c[0]
        if op == 'const': return b'' if c[1] else b''
        if op == 'bool': return b'' + struct.pack('<I', enums().murmur3(c[1].encode()))
        if op == 'step':
            vals = enums()._enums.get(c[1], [])
            if c[1] not in [h for h, _ in self.enums]: self.enums.append((c[1], vals))
            e = [h for h, _ in self.enums].index(c[1])
            tm = sum(1 << i for i, (_, h) in enumerate(vals) if h in c[2])
            fm = sum(1 << i for i, (_, h) in enumerate(vals) if h in c[3])
            return b'' + struct.pack('<BII', e, tm, fm)
        if op in ('and', 'or'):
            return (b' ' if op == 'and' else b'!') + bytes([len(c) - 1]) + b''.join(self.encode(a) for a in c[1:])
        if op == 'not': return b'"' + self.encode(c[1])
        return b''

    def add(self, c):
        if not c: return 0
        code = self.encode(c)
        if code not in self.index:
            self.index[code] = len(self.codes)
            self.codes.append(code)
        return self.index[code]

    def blob(self):
        out = [struct.pack('<I', len(self.enums))]
        for h, vals in self.enums:
            out.append(struct.pack('<II', h, len(vals)))
            out += [struct.pack('<I12s', v, n.encode()[:11]) for n, v in vals]
        offs, pos = [], 0
        for c in self.codes:
            offs.append(pos)
            pos += len(c)
        out.append(struct.pack('<I', len(self.codes)) + b''.join(struct.pack('<I', o) for o in offs))
        return b''.join(out + self.codes)


def top_faces(polys):
    """Highest up-facing triangles of a zone (the side Link falls into)."""
    tris = []
    for poly in polys:
        for i in range(1, len(poly) - 1):
            t = (poly[0], poly[i], poly[i + 1])
            u = [t[1][k] - t[0][k] for k in range(3)]
            v = [t[2][k] - t[0][k] for k in range(3)]
            n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
            ln = (n[0] ** 2 + n[1] ** 2 + n[2] ** 2) ** 0.5
            if ln > 0 and abs(n[1]) / ln > 0.7: tris.append(t)
    if not tris: return []
    top = max(sum(p[1] for p in t) for t in tris)
    return [t for t in tris if sum(p[1] for p in t) > top - 0.01]


def main(src=os.path.join(ROOT, 'viewer', 'geom.json'), dst=os.path.join(ROOT, 'mod', 'geom.bin')):
    data = json.load(open(src))
    conds = Conditions()
    maps, faces = {}, {}
    for entry in data:
        name = entry['scene'].rsplit('_', 1)[0]
        kind = KINDS.index(entry['kind']) if entry['kind'] in KINDS else KINDS.index('event')
        cond = conds.add(entry.get('cond'))
        edges = maps.setdefault(name, {})
        for poly in entry['polys']:
            for i in range(len(poly)):
                a, b = tuple(poly[i]), tuple(poly[(i + 1) % len(poly)])
                if a == b:
                    continue
                key = (min(a, b), max(a, b), cond)
                if key not in edges or kind < edges[key]:
                    edges[key] = kind
        if entry['kind'] == 'void':
            faces.setdefault(name, []).extend((t, kind, cond) for t in top_faces(entry['polys']))
    names = sorted(maps)
    header = 20 + len(names) * 64
    index, body, offset = [], [], header
    for name in names:
        edges = maps[name]
        fs = faces.get(name, [])
        index.append([name, offset, len(edges), 0, len(fs)])
        for (a, b, cond), kind in edges.items():
            body.append(struct.pack('<6fBxH', *a, *b, kind, cond))
        offset += len(edges) * 28
    for row in index:
        row[3] = offset
        for t, kind, cond in faces.get(row[0], []):
            body.append(struct.pack('<9fBxH', *t[0], *t[1], *t[2], kind, cond))
        offset += row[4] * 40
    blob = conds.blob()
    with open(dst, 'wb') as f:
        f.write(b'OTGM' + struct.pack('<IIII', 2, len(names), offset, len(blob)))
        f.write(b''.join(struct.pack('<48sIIII', n.encode()[:47], eo, ec, fo, fc) for n, eo, ec, fo, fc in index))
        f.write(b''.join(body) + blob)
    print('%s: %d maps, %d edges, %d void faces, %d conditions, largest %s' % (
        dst, len(names), sum(len(m) for m in maps.values()), sum(len(v) for v in faces.values()), len(conds.codes),
        max(names, key=lambda n: len(maps[n]))))


if __name__ == '__main__':
    main(*sys.argv[1:])
