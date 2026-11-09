"""Builds travel.txt for the in-game Travel page.

Lines:
  S|map|spawn point|arrival event|label     (from viewer/travel.json)
  E|map|x|y|z                               (exits of a map, from the CE table's TRAVEL_EXITS)
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))


def main(dst=os.path.join(ROOT, 'mod', 'travel.txt')):
    spawns = json.load(open(os.path.join(ROOT, 'viewer', 'travel.json')))
    ct = open(os.path.join(ROOT, 'oot_link_tools.CT'), encoding='utf-8', errors='replace').read()
    i = ct.index('TRAVEL_EXITS = {')
    j = ct.index('\n}', i)
    exits = {}
    for m in re.finditer(r'\["([^"]+)"\]\s*=\s*\{(.*)\},?\s*$', ct[i:j], re.M):
        exits[m.group(1)] = [tuple(float(v) for v in t) for t in re.findall(r'\{([-\d.]+),\s*([-\d.]+),\s*([-\d.]+)\}', m.group(2))]
    lines = []
    for name in sorted(spawns):
        for spawn, event, label in spawns[name]:
            lines.append('S|%s|%s|%s|%s' % (name, spawn, event, label))
    for name in sorted(exits):
        for x, y, z in exits[name]:
            lines.append('E|%s|%.2f|%.2f|%.2f' % (name, x, y, z))
    open(dst, 'w', newline='\n').write('\n'.join(lines) + '\n')
    print(dst, len(lines), 'lines,', sum(len(v) for v in exits.values()), 'exits')


if __name__ == '__main__':
    main(*sys.argv[1:])
