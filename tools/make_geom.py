"""Builds geom.bin for the in-game collision view from viewer/geom.json.

Layout (little endian):
  "OTGM" u32 version=1 u32 maps
  maps x { char name[48]; u32 offset; u32 count }   (offset in bytes from file start, count of edges)
  edges x { f32 a[3]; f32 b[3]; u8 kind; u8 pad[3] }  (28 bytes), grouped by map

The map name is the layout name without _Static/_Dynamic (the save's "map" string).
"""
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
KINDS = ['player', 'other', 'object', 'void', 'norespawn', 'loading', 'climb', 'push', 'safepath', 'event', 'whirlpool']


def main(src=os.path.join(ROOT, 'viewer', 'geom.json'), dst=os.path.join(ROOT, 'mod', 'geom.bin')):
    data = json.load(open(src))
    maps = {}
    for entry in data:
        name = entry['scene'].rsplit('_', 1)[0]
        kind = KINDS.index(entry['kind']) if entry['kind'] in KINDS else KINDS.index('event')
        edges = maps.setdefault(name, {})
        for poly in entry['polys']:
            for i in range(len(poly)):
                a, b = tuple(poly[i]), tuple(poly[(i + 1) % len(poly)])
                if a == b:
                    continue
                key = (min(a, b), max(a, b))
                if key not in edges or kind < edges[key]:
                    edges[key] = kind
    names = sorted(maps)
    header = 12 + len(names) * 56
    index, body, offset = [], [], header
    for name in names:
        edges = maps[name]
        index.append(struct.pack('<48sII', name.encode()[:47], offset, len(edges)))
        for (a, b), kind in edges.items():
            body.append(struct.pack('<6fB3x', *a, *b, kind))
        offset += len(edges) * 28
    with open(dst, 'wb') as f:
        f.write(b'OTGM' + struct.pack('<II', 1, len(names)) + b''.join(index) + b''.join(body))
    print('%s: %d maps, %d edges, largest %s' % (dst, len(names), sum(len(m) for m in maps.values()),
                                                 max(names, key=lambda n: len(maps[n]))))


if __name__ == '__main__':
    main(*sys.argv[1:])
