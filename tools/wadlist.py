#!/usr/bin/env python3
# Lists all lumps of a WAD (name, size, offset) and shows the first bytes of music candidates.
# Usage: python3 wadlist.py DOOM64.WAD > lumps.txt
import struct, sys, re
d = open(sys.argv[1], 'rb').read()
magic, n, ofs = struct.unpack_from('<4sii', d, 0)
print('Header:', magic, 'Lumps:', n, 'table at', ofs, 'file size', len(d))
groups = {}
for i in range(n):
    pos, size, name = struct.unpack_from('<ii8s', d, ofs + i * 16)
    name = name.split(b'\0')[0].decode('latin1')
    print('%5d %-9s %9d  @%d' % (i, name, size, pos))
    g = re.sub(r'\d+', '#', name)
    groups.setdefault(g, [0, 0]); groups[g][0] += 1; groups[g][1] += size
print('\n== Groups (pattern: count, total bytes) ==')
for g, (c, s) in sorted(groups.items(), key=lambda x: -x[1][1]):
    print('%-12s %5d %10d' % (g, c, s))
print('\n== First 32 bytes of lumps with MUS/SEQ/MID/SND/BNK/WAV/DLS in the name ==')
for i in range(n):
    pos, size, name = struct.unpack_from('<ii8s', d, ofs + i * 16)
    name = name.split(b'\0')[0].decode('latin1')
    if re.search(r'MUS|SEQ|MID|SND|BNK|WAV|DLS|SF2|INST|SONG', name.upper()) and not name.startswith('SFX_'):
        print(name, size, d[pos:pos+32].hex())
