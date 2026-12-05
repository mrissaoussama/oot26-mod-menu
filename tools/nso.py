"""Loads a Switch NSO (LZ4 or ZBIC segments) into a flat memory image."""
import struct


def lz4(src):
    out = bytearray(); i = 0
    while i < len(src):
        tok = src[i]; i += 1; n = tok >> 4
        if n == 15:
            while True:
                b = src[i]; i += 1; n += b
                if b != 255: break
        out += src[i:i + n]; i += n
        if i >= len(src): break
        off = src[i] | src[i + 1] << 8; i += 2; m = tok & 15
        if m == 15:
            while True:
                b = src[i]; i += 1; m += b
                if b != 255: break
        for _ in range(m + 4): out.append(out[-off])
    return bytes(out)


def segment(raw, compressed):
    if not compressed: return raw
    if raw[:4] == b'ZBIC':
        import zbic
        return zbic.decompress(raw)
    return lz4(raw)


def load(path):
    d = open(path, 'rb').read()
    flags = struct.unpack_from('<I', d, 0xC)[0]
    segs = []
    for k in range(3):
        foff, mem, dsz = struct.unpack_from('<III', d, 0x10 + 0x10 * k)
        csz = struct.unpack_from('<I', d, 0x60 + 4 * k)[0]
        segs.append((mem, segment(d[foff:foff + csz], flags >> k & 1)))
    bss = struct.unpack_from('<I', d, 0x3C)[0]
    img = bytearray(segs[2][0] + len(segs[2][1]) + bss)
    for mem, b in segs: img[mem:mem + len(b)] = b
    return d, bytes(img)
