#!/usr/bin/env python3
# Lists the sectors of a Doom 64 map that have a special (light effects etc.), with the area
# they cover, so a special can be matched to a room in the game.
# Usage: python3 mapsectors.py DOOM64.WAD 1          (1 = map number)
#        python3 mapsectors.py DOOM64.WAD 1 13       (only sectors with special 13)
#        python3 mapsectors.py DOOM64.WAD 1 at X Y   (all sectors, with or without special,
#                                                     whose area is within 80 units of X Y)
#
# A map lump (MAPxx) is a small WAD of its own (see mapcameras.py). The area of a sector is the
# bounding box of the lines that have the sector on one of their sides, in map units: the same
# coordinates the position display shows in Dev Mode.
import struct, sys

ML_LINEDEFS, ML_SIDEDEFS, ML_VERTEXES, ML_SECTORS = 2, 3, 4, 8


def read_wad_lumps(data, base=0):
    magic, n, ofs = struct.unpack_from('<4sii', data, base)
    lumps = []
    for i in range(n):
        pos, size, name = struct.unpack_from('<ii8s', data, base + ofs + i * 16)
        lumps.append((name.split(b'\0')[0].decode('latin1'), base + pos, size))
    return lumps


def main():
    if len(sys.argv) not in (3, 4, 6):
        sys.exit(__doc__)

    data = open(sys.argv[1], 'rb').read()
    mapname = 'MAP%02d' % int(sys.argv[2])
    near = None
    only = None
    if len(sys.argv) == 6 and sys.argv[3] == 'at':
        near = (int(sys.argv[4]), int(sys.argv[5]))
    elif len(sys.argv) == 4:
        only = int(sys.argv[3])
    found = [l for l in read_wad_lumps(data) if l[0] == mapname]
    if not found:
        sys.exit('%s not found' % mapname)

    lumps = read_wad_lumps(data, found[0][1])

    def lump(idx):
        _, pos, size = lumps[idx]
        return data[pos:pos + size]

    # sectors (24 bytes): floor, ceiling (short), floorpic, ceilingpic (word), colors[5] (word),
    # special, tag (short), flags (word)
    raw = lump(ML_SECTORS)
    sectors = [struct.unpack_from('<hhHH5Hhhh', raw, i * 24) for i in range(len(raw) // 24)]

    # sidedefs (12 bytes): xoffset, yoffset (short), top, bottom, mid texture (word), sector (short)
    raw = lump(ML_SIDEDEFS)
    sidesector = [struct.unpack_from('<hhHHHh', raw, i * 12)[5] for i in range(len(raw) // 12)]

    # vertices (fixed point 16.16)
    raw = lump(ML_VERTEXES)
    verts = [struct.unpack_from('<ii', raw, i * 8) for i in range(len(raw) // 8)]

    # lines (16 bytes): v1, v2 (word), flags (int), special, tag (short), sidenum[2] (word)
    raw = lump(ML_LINEDEFS)
    lines = [struct.unpack_from('<HHiHhHH', raw, i * 16) for i in range(len(raw) // 16)]

    box = {}
    for v1, v2, _flags, _special, _tag, side0, side1 in lines:
        for side in (side0, side1):
            if side == 0xFFFF or side >= len(sidesector):
                continue
            sec = sidesector[side]
            b = box.setdefault(sec, [1 << 30, 1 << 30, -(1 << 30), -(1 << 30)])
            for v in (v1, v2):
                x, y = verts[v][0] // 65536, verts[v][1] // 65536
                b[0], b[1] = min(b[0], x), min(b[1], y)
                b[2], b[3] = max(b[2], x), max(b[3], y)

    print('%s: %d sectors' % (mapname, len(sectors)))
    counts = {}
    for i, s in enumerate(sectors):
        special, tag, flags = s[9], s[10], s[11]
        b = box.get(i)
        if near:
            r = 80
            if not b or not (b[0] - r <= near[0] <= b[2] + r and b[1] - r <= near[1] <= b[3] + r):
                continue
        elif not special or (only is not None and special != only):
            continue
        counts[special] = counts.get(special, 0) + 1
        area = 'x %d..%d, y %d..%d' % (b[0], b[2], b[1], b[3]) if b else 'no lines'
        print('  special %3d  sector %4d  tag %3d  flags 0x%04x  floor %d ceiling %d  %s' %
              (special, i, tag, flags, s[0], s[1], area))

    print()
    print('Count per special: ' + (', '.join('%d: %d' % kv for kv in sorted(counts.items())) or 'none'))


main()
