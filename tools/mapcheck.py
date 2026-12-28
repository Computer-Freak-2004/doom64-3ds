#!/usr/bin/env python3
# mapcheck.py - checks the maps of a WAD against what the engine knows, e.g. for the Lost Levels
# of the 2020 remaster: thing types without a doomednum in source/info.c, thing options with
# bits the engine does not use (e.g. a Nightmare flag), line specials (also in macros) that
# P_DoSpecialLine does not handle and sector specials that P_AddSectorSpecial does not know.
# The engine tables are read from the source files, so the check stays current.
# Usage: python3 mapcheck.py DOOM64.WAD > mapcheck.txt
#        python3 mapcheck.py DOOM64.WAD 34 40                   (only MAP34-MAP40)
#
# A map lump (MAPxx) is a small WAD of its own (see mapcameras.py).
import os, re, struct, sys

ML_THINGS, ML_LINEDEFS, ML_SECTORS, ML_MACROS = 1, 2, 8, 13
MLU_MACRO = 0x100
KNOWN_OPTIONS = 0x0FFF      # skill 1/2/4, ambush 8 and the MTF_ flags up to 2048 (doomdef.h)

SOURCE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'source')


def read_source(name):
    with open(os.path.join(SOURCE, name), encoding='latin1') as f:
        return f.read()


def function_body(text, header):
    # the text of a C function from its header to the next function at column 0
    start = text.index(header)
    end = re.search(r'\n\}\n', text[start:])
    return text[start:start + end.end()]


def engine_tables():
    info = read_source('info.c')
    doomednums = {int(n) for n in re.findall(r'(-?\d+),\s*//\s*doomednum', info)}

    spec = read_source('p_spec.c')
    lines = {int(n) for n in re.findall(r'case\s+(\d+)\s*:', function_body(spec, 'int P_DoSpecialLine('))}
    sectors = {int(n) for n in re.findall(r'case\s+(\d+)\s*:', function_body(spec, 'void P_AddSectorSpecial('))}

    return doomednums, lines, sectors


def read_wad_lumps(data, base=0):
    magic, n, ofs = struct.unpack_from('<4sii', data, base)
    lumps = []
    for i in range(n):
        pos, size, name = struct.unpack_from('<ii8s', data, base + ofs + i * 16)
        name = bytes([name[0] & 0x7F]) + name[1:]
        lumps.append((name.split(b'\0')[0].decode('latin1'), base + pos, size))
    return lumps


def check_map(data, mappos, doomednums, known_lines, known_sectors):
    lumps = read_wad_lumps(data, mappos)

    def lump(idx):
        if idx >= len(lumps):
            return b''
        _, pos, size = lumps[idx]
        return data[pos:pos + size]

    result = []

    # things: x, y, z, angle, type, options, tid (shorts)
    raw = lump(ML_THINGS)
    things = [struct.unpack_from('<7h', raw, i * 14) for i in range(len(raw) // 14)]
    unknown_types = {}
    big_types = {}
    option_bits = {}
    for x, y, z, angle, ttype, options, tid in things:
        if ttype not in doomednums and not 1 <= ttype <= 4:
            unknown_types[ttype] = unknown_types.get(ttype, 0) + 1
        if ttype >= 4096:
            big_types[ttype] = big_types.get(ttype, 0) + 1
        extra = (options & 0xFFFF) & ~KNOWN_OPTIONS
        for bit in range(16):
            if extra & (1 << bit):
                option_bits[1 << bit] = option_bits.get(1 << bit, 0) + 1

    if unknown_types:
        result.append('unknown thing types: ' + ', '.join('%d (%dx)' % kv for kv in sorted(unknown_types.items())))
    if big_types:
        result.append('thing types >= 4096: ' + ', '.join('%d (%dx)' % kv for kv in sorted(big_types.items())))
    if option_bits:
        result.append('thing option bits the engine does not use: ' +
                      ', '.join('0x%04x (%dx)' % kv for kv in sorted(option_bits.items())))

    # lines: v1, v2 (word), flags (int), special, tag (short), sidenum[2]
    raw = lump(ML_LINEDEFS)
    lines = [struct.unpack_from('<HHiHhHH', raw, i * 16) for i in range(len(raw) // 16)]
    unknown_lines = {}
    for v1, v2, flags, special, tag, s0, s1 in lines:
        num = special & 0x1FF
        if num and not special & MLU_MACRO and num not in known_lines:
            unknown_lines[num] = unknown_lines.get(num, 0) + 1

    # macros: count, specialcount, then per macro: n, (n + 1) * (id, tag, special); only the
    # first n entries are run
    raw = lump(ML_MACROS)
    if len(raw) >= 4:
        count = struct.unpack_from('<h', raw, 0)[0]
        pos = 4
        for _ in range(count):
            n = struct.unpack_from('<h', raw, pos)[0]
            pos += 2
            for step in range(n + 1):
                _id, _tag, sspecial = struct.unpack_from('<hhh', raw, pos)
                pos += 6
                # the last of the n + 1 entries ends the macro and is never run (p_macros.c)
                if step < n and sspecial and sspecial not in known_lines:
                    key = '%d (macro)' % sspecial
                    unknown_lines[key] = unknown_lines.get(key, 0) + 1

    if unknown_lines:
        result.append('line specials P_DoSpecialLine does not handle: ' +
                      ', '.join('%s (%dx)' % (k, v) for k, v in sorted(unknown_lines.items(), key=str)))

    # sectors: floor, ceiling, floorpic, ceilingpic, colors[5], special, tag, flags
    raw = lump(ML_SECTORS)
    unknown_sectors = {}
    for i in range(len(raw) // 24):
        special = struct.unpack_from('<h', raw, i * 24 + 18)[0]
        if special and special not in known_sectors:
            unknown_sectors[special] = unknown_sectors.get(special, 0) + 1

    if unknown_sectors:
        result.append('sector specials P_AddSectorSpecial does not know: ' +
                      ', '.join('%d (%dx)' % kv for kv in sorted(unknown_sectors.items())))

    return len(things), len(lines), result


def main():
    if len(sys.argv) not in (2, 4):
        sys.exit('Usage: python3 mapcheck.py DOOM64.WAD [FIRST LAST]')

    first, last = (int(sys.argv[2]), int(sys.argv[3])) if len(sys.argv) == 4 else (1, 99)
    doomednums, known_lines, known_sectors = engine_tables()
    print('Engine: %d thing types, %d line specials, %d sector specials' %
          (len(doomednums), len(known_lines), len(known_sectors)))

    data = open(sys.argv[1], 'rb').read()
    for name, pos, size in read_wad_lumps(data):
        m = re.fullmatch(r'MAP(\d\d)', name)
        if not m or not first <= int(m.group(1)) <= last or size < 16:
            continue
        nthings, nlines, result = check_map(data, pos, doomednums, known_lines, known_sectors)
        print()
        print('%s (%d things, %d lines)' % (name, nthings, nlines))
        for line in result or ['nothing unknown']:
            print('  ' + line)


main()
