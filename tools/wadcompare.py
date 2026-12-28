#!/usr/bin/env python3
# wadcompare.py - compares two WAD files lump by lump, e.g. our DOOM64.WAD from WadGen and the
# one of the 2020 remaster: which lumps are identical, which differ and which exist only in one.
# Lumps are matched by section (the *_START/*_END markers) and name. For differing lumps the
# first bytes of both are shown, so their formats can be compared. No game data is printed.
# Usage: python3 wadcompare.py OURS.WAD REMASTER.WAD > wadcompare.txt
#        python3 wadcompare.py OURS.WAD REMASTER.WAD -v     (also lists the identical lumps)

import hashlib
import struct
import sys

MARKERS_START = ("S_START", "SS_START", "T_START", "TT_START", "G_START", "GG_START",
                 "DS_START", "DM_START", "F_START", "FF_START", "P_START", "PP_START")


def read_wad(path):
    with open(path, "rb") as f:
        data = f.read()

    ident, count, offset = struct.unpack_from("<4sii", data, 0)
    lumps = []
    section = ""
    seen = {}

    for i in range(count):
        pos, size, raw = struct.unpack_from("<ii8s", data, offset + i * 16)
        # the N64 marks compressed lumps with the high bit of the first character
        compressed = bool(raw[0] & 0x80)
        name = bytes([raw[0] & 0x7F]) + raw[1:]
        name = name.split(b"\0")[0].decode("ascii", "replace")

        if name.endswith("_START") and name in MARKERS_START:
            section = name[:-6]
        elif name.endswith("_END"):
            section = ""

        # the same name can appear more than once in a section (e.g. MAP lumps): count them
        key = (section, name)
        n = seen.get(key, 0)
        seen[key] = n + 1

        lumps.append({
            "key": (section, name, n),
            "name": name,
            "section": section,
            "index": i,
            "size": size,
            "compressed": compressed,
            "data": data[pos:pos + size],
        })

    return ident.decode("ascii", "replace"), lumps


def hexstart(data, length=16):
    return " ".join("%02x" % b for b in data[:length])


def label(lump):
    sec = lump["section"] + "/" if lump["section"] else ""
    return sec + lump["name"]


def main():
    if len(sys.argv) < 3:
        print("Usage: python3 wadcompare.py OURS.WAD REMASTER.WAD [-v]")
        print("  -v  also lists the identical lumps")
        return 1

    verbose = "-v" in sys.argv[3:]
    ident_a, lumps_a = read_wad(sys.argv[1])
    ident_b, lumps_b = read_wad(sys.argv[2])
    by_key_b = {l["key"]: l for l in lumps_b}
    keys_a = {l["key"] for l in lumps_a}

    print("A: %s (%s, %d lumps)" % (sys.argv[1], ident_a, len(lumps_a)))
    print("B: %s (%s, %d lumps)" % (sys.argv[2], ident_b, len(lumps_b)))
    print()

    stats = {}
    differing = []
    only_a = []

    for a in lumps_a:
        sec = a["section"] or "-"
        st = stats.setdefault(sec, {"same": 0, "diff": 0, "only A": 0, "only B": 0})
        b = by_key_b.get(a["key"])

        if b is None:
            st["only A"] += 1
            only_a.append(a)
        elif a["data"] == b["data"]:
            st["same"] += 1
            if verbose:
                print("same   %-22s %8d" % (label(a), a["size"]))
        else:
            st["diff"] += 1
            differing.append((a, b))

    only_b = [b for b in lumps_b if b["key"] not in keys_a]
    for b in only_b:
        sec = b["section"] or "-"
        stats.setdefault(sec, {"same": 0, "diff": 0, "only A": 0, "only B": 0})["only B"] += 1

    print("Summary per section (- = outside of markers)")
    print("  %-8s %6s %6s %7s %7s" % ("section", "same", "diff", "only A", "only B"))
    for sec in sorted(stats):
        st = stats[sec]
        print("  %-8s %6d %6d %7d %7d" % (sec, st["same"], st["diff"], st["only A"], st["only B"]))
    print()

    print("Differing lumps: name, size A / size B, compressed flag A/B, then the first bytes")
    for a, b in differing:
        print("diff   %-22s %8d / %-8d  %s/%s  %s" % (
            label(a), a["size"], b["size"], "c" if a["compressed"] else "-",
            "c" if b["compressed"] else "-",
            "sha1 %s / %s" % (hashlib.sha1(a["data"]).hexdigest()[:8],
                              hashlib.sha1(b["data"]).hexdigest()[:8])))
        print("         A: " + hexstart(a["data"]))
        print("         B: " + hexstart(b["data"]))
    print()

    print("Only in A:")
    for a in only_a:
        print("  %-22s %8d" % (label(a), a["size"]))
    print()

    print("Only in B:")
    for b in only_b:
        print("  %-22s %8d%s" % (label(b), b["size"], "  (compressed)" if b["compressed"] else ""))

    return 0


if __name__ == "__main__":
    sys.exit(main())
