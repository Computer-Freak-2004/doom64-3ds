#!/usr/bin/env python3
# dlsinfo.py - structure of a DLS file (Downloadable Sounds), e.g. DOOMSND.DLS of the
# 2020 remaster: instruments (bank, program, name, regions with key range and sample)
# and the samples (name, rate, length). Counterpart of sf2info.py, to compare both.
# Usage: python3 dlsinfo.py DOOMSND.DLS

import struct
import sys


def chunks(data, start, end):
    # yields (id, list type or None, data start, data end) for each chunk in data[start:end]
    pos = start
    while pos + 8 <= end:
        cid = data[pos:pos + 4].decode("latin-1")
        size = struct.unpack_from("<I", data, pos + 4)[0]
        body = pos + 8
        if cid in ("RIFF", "LIST"):
            yield cid, data[body:body + 4].decode("latin-1"), body + 4, body + size
        else:
            yield cid, None, body, body + size
        pos = body + size + (size & 1)


def info_name(data, start, end):
    # INAM inside a LIST INFO
    for cid, ltype, s, e in chunks(data, start, end):
        if cid == "LIST" and ltype == "INFO":
            for cid2, _, s2, e2 in chunks(data, s, e):
                if cid2 == "INAM":
                    return data[s2:e2].split(b"\0")[0].decode("latin-1")
    return ""


def read_instrument(data, start, end):
    bank = program = 0
    regions = []
    for cid, ltype, s, e in chunks(data, start, end):
        if cid == "insh":
            _, bank, program = struct.unpack_from("<III", data, s)
        elif cid == "LIST" and ltype == "lrgn":
            for cid2, ltype2, s2, e2 in chunks(data, s, e):
                if cid2 == "LIST" and ltype2 in ("rgn ", "rgn2"):
                    regions.append(read_region(data, s2, e2))
    drums = bool(bank & 0x80000000)
    bank_msb = (bank >> 8) & 0x7F
    bank_lsb = bank & 0x7F
    return {"name": info_name(data, start, end), "bank": (bank_msb, bank_lsb), "drums": drums,
            "program": program & 0x7F, "regions": regions}


def read_region(data, start, end):
    region = {"keys": (0, 127), "vel": (0, 127), "sample": -1, "root": None}
    for cid, _, s, e in chunks(data, start, end):
        if cid == "rgnh":
            klo, khi, vlo, vhi = struct.unpack_from("<HHHH", data, s)
            region["keys"] = (klo, khi)
            region["vel"] = (vlo, vhi)
        elif cid == "wlnk":
            region["sample"] = struct.unpack_from("<I", data, s + 8)[0]
        elif cid == "wsmp":
            region["root"] = struct.unpack_from("<H", data, s + 4)[0]
    return region


def read_wave(data, start, end):
    wave = {"name": info_name(data, start, end), "rate": 0, "bits": 0, "channels": 0, "bytes": 0,
            "root": None}
    for cid, _, s, e in chunks(data, start, end):
        if cid == "fmt ":
            _, channels, rate, _, _, bits = struct.unpack_from("<HHIIHH", data, s)
            wave.update(channels=channels, rate=rate, bits=bits)
        elif cid == "data":
            wave["bytes"] = e - s
        elif cid == "wsmp":
            wave["root"] = struct.unpack_from("<H", data, s + 4)[0]
    return wave


def main():
    if len(sys.argv) < 2:
        print("usage: dlsinfo.py DOOMSND.DLS")
        return 1

    data = open(sys.argv[1], "rb").read()
    if data[:4] != b"RIFF" or data[8:12] != b"DLS ":
        print("not a DLS file")
        return 1

    instruments = []
    waves = []
    for cid, ltype, s, e in chunks(data, 12, len(data)):
        if cid == "LIST" and ltype == "lins":
            for cid2, ltype2, s2, e2 in chunks(data, s, e):
                if cid2 == "LIST" and ltype2 == "ins ":
                    instruments.append(read_instrument(data, s2, e2))
        elif cid == "LIST" and ltype == "wvpl":
            for cid2, ltype2, s2, e2 in chunks(data, s, e):
                if cid2 == "LIST" and ltype2 == "wave":
                    waves.append(read_wave(data, s2, e2))

    print("%d instruments, %d samples, %d KB sample data" %
          (len(instruments), len(waves), sum(w["bytes"] for w in waves) // 1024))

    print("\nInstruments (bank msb/lsb, program, regions: keys -> sample)")
    for ins in sorted(instruments, key=lambda i: (i["drums"], i["bank"], i["program"])):
        kind = "drums" if ins["drums"] else "     "
        print("  %s bank %3d/%3d  prog %3d  %-24s %d regions" %
              (kind, ins["bank"][0], ins["bank"][1], ins["program"], ins["name"], len(ins["regions"])))
        for r in ins["regions"]:
            print("        keys %3d-%3d  vel %3d-%3d  sample %3d  root %s" %
                  (r["keys"][0], r["keys"][1], r["vel"][0], r["vel"][1], r["sample"], r["root"]))

    print("\nSamples (index, name, rate, bits, channels, bytes, root key)")
    for i, w in enumerate(waves):
        print("  %3d  %-24s %6d Hz  %2d bit  %d ch  %8d  root %s" %
              (i, w["name"], w["rate"], w["bits"], w["channels"], w["bytes"], w["root"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
