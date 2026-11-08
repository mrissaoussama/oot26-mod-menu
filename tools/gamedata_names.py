"""Builds a name list for GameDataList hashes.

GameDataList only stores murmur3 hashes. Names are recovered by hashing every identifier-like string
found in the main executable and in romfs files (including SARC/pack contents) and keeping the matches.

Usage: python gamedata_names.py [main.bin] [out.json]
Writes {type: [[hash, name or null, default], ...]} sorted by hash, plus a 'names' map hash -> name.
"""
import json
import os
import re
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'viewer'))
import romfs  # noqa: E402
from byml import Byml  # noqa: E402
from game import murmur3  # noqa: E402

romfs.load_config()
MAIN = sys.argv[1] if len(sys.argv) > 1 else None
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'data', 'gamedata.json')
WORD = re.compile(rb'[A-Za-z_][A-Za-z0-9_.\-]{2,96}')

root = Byml(romfs.read('GameData', 'GameDataList.Product.110.byml.zs')).root
data = root['Data']
wanted = set()
for t, entries in data.items():
    for e in entries:
        h = e.get('Hash')
        if isinstance(h, int):
            wanted.add(h & 0xFFFFFFFF if t != 'Bool64bitKey' else h)
print('hashes', len(wanted))

names = {}


def add_strings(blob):
    for m in WORD.finditer(blob):
        s = m.group(0)
        for cand in {s, s.rstrip(b'.-_')}:
            h = murmur3(cand)
            if h in wanted and h not in names:
                names[h] = cand.decode('ascii', 'replace')


def walk_blob(blob, depth=0):
    add_strings(blob)
    if depth < 2 and blob[:4] == b'SARC':
        try:
            for inner in romfs.sarc(blob).values():
                walk_blob(romfs.dec(inner), depth + 1)
        except Exception:
            pass


if MAIN:
    add_strings(open(MAIN, 'rb').read())
    print('after exe', len(names))

count = 0
for dp, _, fs in os.walk(romfs.ROOT):
    for f in fs:
        p = os.path.join(dp, f)
        if os.path.getsize(p) > 64 << 20:
            continue
        try:
            walk_blob(romfs.dec(open(p, 'rb').read()))
        except Exception:
            continue
        count += 1
        if count % 2000 == 0:
            print(count, 'files,', len(names), 'names', flush=True)
print('files', count, 'names', len(names))

out = {'names': {str(h): n for h, n in sorted(names.items())}, 'types': {}}
for t, entries in data.items():
    rows = []
    for e in entries:
        h = e.get('Hash')
        if not isinstance(h, int):
            continue
        key = h & 0xFFFFFFFF if t != 'Bool64bitKey' else h
        d = e.get('DefaultValue')
        rows.append([h, names.get(key), d if isinstance(d, (int, float, str, bool)) else None])
    rows.sort(key=lambda r: r[0])
    out['types'][t] = rows
os.makedirs(os.path.dirname(OUT), exist_ok=True)
json.dump(out, open(OUT, 'w'), indent=0)
for t, rows in out['types'].items():
    print('%-15s %6d entries %6d named' % (t, len(rows), sum(1 for r in rows if r[1])))
