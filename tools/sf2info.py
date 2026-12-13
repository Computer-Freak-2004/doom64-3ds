#!/usr/bin/env python3
# Prints the structure of a SoundFont (SF2): sizes, sample list, loops, presets.
# Usage: python3 sf2info.py DOOMSND.SF2 [samples]
import struct, sys, collections

def chunks(data, pos, end):
    while pos + 8 <= end:
        cid = data[pos:pos+4].decode('latin-1')
        size = struct.unpack_from('<I', data, pos+4)[0]
        yield cid, pos + 8, size
        pos += 8 + size + (size & 1)

def main():
    path = sys.argv[1]
    show = len(sys.argv) > 2
    data = open(path, 'rb').read()
    if data[:4] != b'RIFF' or data[8:12] != b'sfbk':
        print('not an SF2 file'); return
    info = {}
    smpl = (0, 0)
    for cid, pos, size in chunks(data, 12, len(data)):
        if cid != 'LIST':
            continue
        kind = data[pos:pos+4].decode('latin-1')
        for sid, spos, ssize in chunks(data, pos + 4, pos + size):
            if kind == 'sdta' and sid == 'smpl':
                smpl = (spos, ssize)
            info[sid] = (spos, ssize)
    print('file size        :', len(data))
    print('sample data      : %d bytes (%d samples of 16 bit)' % (smpl[1], smpl[1] // 2))
    for name, rec in (('phdr', 38), ('pbag', 4), ('pgen', 4), ('inst', 22), ('ibag', 4), ('igen', 4), ('shdr', 46)):
        if name in info:
            print('%-4s records     : %d' % (name, info[name][1] // rec))
    spos, ssize = info['shdr']
    rates = collections.Counter()
    loops = 0
    used = 0
    rows = []
    for i in range(ssize // 46 - 1):
        r = struct.unpack_from('<20sIIIIIBbHH', data, spos + i * 46)
        name = r[0].split(b'\0')[0].decode('latin-1')
        start, end, ls, le, rate, pitch, corr, link, typ = r[1:]
        rates[rate] += 1
        length = end - start
        used += length
        looped = (ls > start and le > ls)
        loops += 1 if looped and (le - ls) < length else 0
        rows.append((i, name, start, length, ls - start, le - start, rate, pitch, typ))
    print('samples          : %d, used %d bytes, rates %s' % (len(rows), used * 2, dict(rates)))
    print('samples with loop:', loops)
    if show:
        print('no name start length loopstart loopend rate pitch type')
        for r in rows:
            print('%3d %-12s %9d %8d %8d %8d %6d %3d %d' % r)

main()
