#!/usr/bin/env python3
# Lists the lumps of a WAD file (IWAD/PWAD directory), optionally only those that contain a text.
# Usage: python3 wadlumps.py DOOM64.WAD [text]
#        python3 wadlumps.py DOOM64.WAD dump LUMPNAME [bytes]   (md5 + hex dump of the start of a lump)
import struct, sys, hashlib

path = sys.argv[1]
dump = len(sys.argv) > 3 and sys.argv[2].lower() == "dump"
filt = "" if dump else (sys.argv[2].upper() if len(sys.argv) > 2 else "")
data = open(path, "rb").read()
magic, num, ofs = struct.unpack_from("<4sii", data, 0)
print("magic %s, %d lumps, directory at %d" % (magic.decode("latin1"), num, ofs))
for i in range(num):
    pos, size, name = struct.unpack_from("<ii8s", data, ofs + i * 16)
    raw = name.split(b"\0")[0]
    # in Doom 64 WADs the first byte can have the high bit set (compressed lump)
    text = bytes(b & 0x7F for b in raw).decode("latin1")
    if dump:
        if text.upper() == sys.argv[3].upper():
            count = int(sys.argv[4]) if len(sys.argv) > 4 else 64
            print("%s: size %d, flag %s" % (text, size, bool(raw and raw[0] & 0x80)))
            body = data[pos:pos + size]
            nz = [k for k, b in enumerate(body) if b]
            print("md5 %s, non-zero bytes %d, last non-zero at %d" % (hashlib.md5(body).hexdigest(), len(nz), nz[-1] if nz else -1))
            chunk = body[:count]
            for k in range(0, len(chunk), 16):
                print("%04x  %s" % (k, " ".join("%02x" % b for b in chunk[k:k + 16])))
    elif filt in text.upper():
        print("%5d  %-9s size %8d  pos %8d%s" % (i, text, size, pos, "  (flag)" if raw and raw[0] & 0x80 else ""))
