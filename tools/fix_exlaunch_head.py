"""Rewrites an exlaunch subsdk so the Switch 2 rtld treats it as a classic module.
rtld (update 2.0.0, +0xD78) only takes the classic MOD0 path when word 0 of the module is 0, 0xEA000000 or
0x14000002; exlaunch starts with 0x14000008 (b +0x20), which sends rtld into the new header chain and a crash.
Word 0 becomes b +8 and word 2 b +0x18, so a jump to the module start still lands at +0x20.
The text segment is stored uncompressed, with its hash updated. argv: input nso, output nso."""
import hashlib, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from nso import segment

src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, 'rb').read())
flags = struct.unpack_from('<I', d, 0xC)[0]
segs = []
for k in range(3):
    foff, mem, size = struct.unpack_from('<III', d, 0x10 + 0x10 * k)
    csz = struct.unpack_from('<I', d, 0x60 + 4 * k)[0]
    segs.append([foff, mem, size, csz, bytes(d[foff:foff + csz])])

text = bytearray(segment(segs[0][4], flags & 1))
assert struct.unpack_from('<I', text, 0)[0] == 0x14000008, 'unexpected module start %08x' % struct.unpack_from('<I', text, 0)[0]
struct.pack_into('<I', text, 0, 0x14000002)
struct.pack_into('<I', text, 8, 0x14000006)
segs[0][4], segs[0][3] = bytes(text), len(text)

name_off, name_size = struct.unpack_from('<I', d, 0x1C)[0], struct.unpack_from('<I', d, 0x2C)[0]
name = bytes(d[name_off:name_off + name_size])
out = bytearray(d[:0x100])
struct.pack_into('<I', out, 0xC, flags & ~1)
struct.pack_into('<I', out, 0x1C, len(out))
out += name
for k, (foff, mem, size, csz, blob) in enumerate(segs):
    struct.pack_into('<III', out, 0x10 + 0x10 * k, len(out), mem, size)
    struct.pack_into('<I', out, 0x60 + 4 * k, len(blob))
    out += blob
struct.pack_into('32s', out, 0xA0, hashlib.sha256(text).digest())
open(dst, 'wb').write(out)
print('patched', dst, len(d), '->', len(out), 'bytes')
