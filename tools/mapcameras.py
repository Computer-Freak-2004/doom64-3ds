#!/usr/bin/env python3
# Lists the cameras of a Doom 64 map and the lines that start a camera scene.
# Usage: python3 mapcameras.py DOOM64.WAD 8      (8 = map number)
#
# A map lump (MAPxx) is a small WAD of its own: THINGS, LINEDEFS, VERTEXES, MACROS, ...
# - Cameras are things of type 0 (the game turns them into MT_CAMERA), tid = their number.
# - A line starts a camera scene if its special is 200 (look-at camera), 201 (camera)
#   or 243 (moving camera), directly or as a step of the macro the line starts.
import struct, sys

ML_THINGS, ML_LINEDEFS, ML_VERTEXES, ML_MACROS = 1, 2, 4, 13
CAMERA_SPECIALS = {200: 'look-at camera', 201: 'camera', 243: 'moving camera'}
MLU_MACRO, MLU_CROSS, MLU_SHOOT, MLU_USE, MLU_REPEAT = 0x100, 0x1000, 0x2000, 0x4000, 0x8000


def read_wad_lumps(data, base=0):
    magic, n, ofs = struct.unpack_from('<4sii', data, base)
    lumps = []
    for i in range(n):
        pos, size, name = struct.unpack_from('<ii8s', data, base + ofs + i * 16)
        lumps.append((name.split(b'\0')[0].decode('latin1'), base + pos, size))
    return lumps


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)

    data = open(sys.argv[1], 'rb').read()
    mapname = 'MAP%02d' % int(sys.argv[2])
    main_lumps = read_wad_lumps(data)
    found = [l for l in main_lumps if l[0] == mapname]
    if not found:
        sys.exit('%s not found' % mapname)

    _, mappos, mapsize = found[0]
    lumps = read_wad_lumps(data, mappos)

    def lump(idx):
        _, pos, size = lumps[idx]
        return data[pos:pos + size]

    # things: x, y, z, angle, type, options, tid (shorts)
    raw = lump(ML_THINGS)
    things = [struct.unpack_from('<7h', raw, i * 14) for i in range(len(raw) // 14)]
    cameras = [t for t in things if t[4] == 0]

    # vertices (fixed point 16.16)
    raw = lump(ML_VERTEXES)
    verts = [struct.unpack_from('<ii', raw, i * 8) for i in range(len(raw) // 8)]

    # lines: v1, v2 (word), flags (int), special, tag (short as unsigned), sidenum[2]
    raw = lump(ML_LINEDEFS)
    lines = [struct.unpack_from('<HHiHhHH', raw, i * 16) for i in range(len(raw) // 16)]

    # macros: count, specialcount, then per macro: n, (n + 1) * (id, tag, special)
    macros = []
    raw = lump(ML_MACROS)
    if len(raw) >= 8:
        count, _specialcount = struct.unpack_from('<hh', raw, 0)
        pos = 4
        for _ in range(count):
            n = struct.unpack_from('<h', raw, pos)[0]
            pos += 2
            steps = []
            for _ in range(n + 1):
                steps.append(struct.unpack_from('<hhh', raw, pos))
                pos += 6
            macros.append(steps)

    print('%s: %d things, %d lines, %d macros' % (mapname, len(things), len(lines), len(macros)))
    print()
    print('Cameras (things of type 0): %d' % len(cameras))
    for x, y, z, angle, _type, options, tid in cameras:
        print('  tid %5d at x=%d y=%d z=%d' % (tid, x, y, z))

    print()
    print('Lines that start a camera scene:')
    nfound = 0
    for i, (v1, v2, flags, special, tag, side0, side1) in enumerate(lines):
        scenes = []
        if special & MLU_MACRO:
            index = (special & 0x1FF) - MLU_MACRO
            if index < len(macros):
                for sid, stag, sspecial in macros[index]:
                    if sspecial in CAMERA_SPECIALS:
                        scenes.append('%s (tag %d)' % (CAMERA_SPECIALS[sspecial], stag))
        elif (special & 0x1FF) in CAMERA_SPECIALS:
            scenes.append('%s (tag %d)' % (CAMERA_SPECIALS[special & 0x1FF], tag))

        if not scenes:
            continue

        nfound += 1
        trigger = []
        if special & MLU_CROSS: trigger.append('walk over')
        if special & MLU_USE: trigger.append('use')
        if special & MLU_SHOOT: trigger.append('shoot')
        if special & MLU_REPEAT: trigger.append('repeatable')
        mx = (verts[v1][0] + verts[v2][0]) / 2 / 65536
        my = (verts[v1][1] + verts[v2][1]) / 2 / 65536
        kind = ('macro %d' % ((special & 0x1FF) - MLU_MACRO)) if special & MLU_MACRO else 'special'
        print('  line %5d (%s) at x=%d y=%d, %s: %s' %
              (i, kind, mx, my, '/'.join(trigger) or 'other', ', '.join(scenes)))

    if not nfound:
        print('  none')


main()
