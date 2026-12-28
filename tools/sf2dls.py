#!/usr/bin/env python3
# sf2dls.py - compares the music instruments of DOOMSND.SF2 (made by WadGen from the ROM) with
# DOOMSND.DLS of the 2020 remaster: per preset of bank 0 the generators of each SF2 zone next to
# the DLS region (keys, wsmp, articulation), then whether the sample data and loops are the same.
# Prints only numbers, no sample data.
# Usage: python3 sf2dls.py DOOMSND.SF2 DOOMSND.DLS > sf2dls.txt
import hashlib
import struct
import sys

GENNAMES = {
    17: "pan", 34: "attack", 38: "release", 43: "keys", 48: "atten", 53: "sample",
    54: "loopmode", 58: "rootkey", 51: "coarse", 52: "fine", 41: "inst",
}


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


def read_sf2(path):
    data = open(path, "rb").read()
    sub = {}
    for cid, ltype, s, e in chunks(data, 12, len(data)):
        if cid == "LIST":
            for cid2, _, s2, e2 in chunks(data, s, e):
                sub[cid2] = data[s2:e2]

    def recs(name, fmt):
        size = struct.calcsize(fmt)
        raw = sub[name]
        return [struct.unpack_from(fmt, raw, i) for i in range(0, len(raw) - size + 1, size)]

    phdr = recs("phdr", "<20sHHHIII")
    pbag = recs("pbag", "<HH")
    pgen = recs("pgen", "<HH")
    inst = recs("inst", "<20sH")
    ibag = recs("ibag", "<HH")
    igen = recs("igen", "<HH")
    shdr = recs("shdr", "<20sIIIIIBbHH")
    smpl = sub["smpl"]

    def gens(table, bags, b0, b1):
        out = []
        for b in range(b0, b1):
            g0, g1 = bags[b][0], bags[b + 1][0]
            out.append([(table[g][0], table[g][1]) for g in range(g0, g1)])
        return out

    presets = {}
    for i in range(len(phdr) - 1):
        name, prog, bank, bagi = phdr[i][0], phdr[i][1], phdr[i][2], phdr[i][3]
        zones = []
        for pz in gens(pgen, pbag, bagi, phdr[i + 1][3]):
            for op, amt in pz:
                if op == 41:
                    zones.extend(gens(igen, ibag, inst[amt][1], inst[amt + 1][1]))
        presets[(bank, prog)] = zones

    samples = []
    for r in shdr[:-1]:
        name = r[0].split(b"\0")[0].decode("latin-1")
        start, end, ls, le = r[1:5]
        samples.append({"name": name, "pcm": smpl[start * 2:end * 2], "loop": (ls - start, le - start),
                        "type": r[9], "pitch": r[6], "corr": r[7]})
    return presets, samples


def fmt_gen(op, amt):
    name = GENNAMES.get(op, "op%d" % op)
    if op == 43:
        return "keys %d-%d" % (amt & 255, amt >> 8)
    if amt >= 32768:
        amt -= 65536
    return "%s %d" % (name, amt)


def read_wsmp(data, s):
    _, unity, fine, atten, opts, nloops = struct.unpack_from("<IHhiII", data, s)
    loops = []
    for i in range(nloops):
        _, ltype, lstart, llen = struct.unpack_from("<IIII", data, s + 20 + i * 16)
        loops.append((ltype, lstart, llen))
    return {"unity": unity, "fine": fine, "atten": atten, "opts": opts, "loops": loops}


def read_art(data, s, e):
    conns = []
    for cid, ltype, s2, e2 in chunks(data, s, e):
        if cid in ("art1", "art2"):
            _, n = struct.unpack_from("<II", data, s2)
            for i in range(n):
                conns.append(struct.unpack_from("<HHHHi", data, s2 + 8 + i * 12))
    return conns


def read_dls(path):
    data = open(path, "rb").read()
    instruments = {}
    waves = []
    for cid, ltype, s, e in chunks(data, 12, len(data)):
        if cid == "LIST" and ltype == "lins":
            for cid2, ltype2, s2, e2 in chunks(data, s, e):
                if cid2 != "LIST" or ltype2 != "ins ":
                    continue
                prog = 0
                art = []
                regions = []
                for cid3, ltype3, s3, e3 in chunks(data, s2, e2):
                    if cid3 == "insh":
                        prog = struct.unpack_from("<III", data, s3)[2] & 0x7F
                    elif cid3 == "LIST" and ltype3 in ("lart", "lar2"):
                        art = read_art(data, s3, e3)
                    elif cid3 == "LIST" and ltype3 == "lrgn":
                        for cid4, ltype4, s4, e4 in chunks(data, s3, e3):
                            if cid4 != "LIST":
                                continue
                            r = {"art": [], "wsmp": None}
                            for cid5, ltype5, s5, e5 in chunks(data, s4, e4):
                                if cid5 == "rgnh":
                                    r["keys"] = struct.unpack_from("<HH", data, s5)
                                elif cid5 == "wlnk":
                                    r["sample"] = struct.unpack_from("<I", data, s5 + 8)[0]
                                elif cid5 == "wsmp":
                                    r["wsmp"] = read_wsmp(data, s5)
                                elif cid5 == "LIST" and ltype5 in ("lart", "lar2"):
                                    r["art"] = read_art(data, s5, e5)
                            regions.append(r)
                instruments[prog] = {"art": art, "regions": regions}
        elif cid == "LIST" and ltype == "wvpl":
            for cid2, ltype2, s2, e2 in chunks(data, s, e):
                if cid2 != "LIST" or ltype2 != "wave":
                    continue
                w = {"pcm": b"", "wsmp": None}
                for cid3, _, s3, e3 in chunks(data, s2, e2):
                    if cid3 == "data":
                        w["pcm"] = data[s3:e3]
                    elif cid3 == "wsmp":
                        w["wsmp"] = read_wsmp(data, s3)
                waves.append(w)
    return instruments, waves


def fmt_wsmp(w):
    if not w:
        return "no wsmp"
    loops = " ".join("loop(t%d %d+%d)" % l for l in w["loops"])
    return "unity %d fine %d atten %d opts %x %s" % (w["unity"], w["fine"], w["atten"], w["opts"], loops)


def fmt_art(conns):
    return " ".join("[src %d ctl %d dst %d tr %d scale %d]" % c for c in conns) or "-"


def main():
    if len(sys.argv) != 3:
        print("Usage: python3 sf2dls.py DOOMSND.SF2 DOOMSND.DLS")
        return 1

    presets, samples = read_sf2(sys.argv[1])
    instruments, waves = read_dls(sys.argv[2])

    banks = sorted(set(b for b, p in presets))
    print("SF2: %d presets, banks %s; DLS: %d instruments, %d waves" %
          (len(presets), banks, len(instruments), len(waves)))
    print()

    for prog in range(128):
        sf = presets.get((0, prog))
        dl = instruments.get(prog)
        if sf is None and dl is None:
            continue
        print("program %d: SF2 %s zones, DLS %s regions" %
              (prog, len(sf) if sf is not None else "-", len(dl["regions"]) if dl else "-"))
        if dl:
            print("  DLS instrument art: %s" % fmt_art(dl["art"]))
        n = max(len(sf or []), len(dl["regions"]) if dl else 0)
        for i in range(n):
            if sf and i < len(sf):
                print("  SF2 %2d: %s" % (i, ", ".join(fmt_gen(op, amt) for op, amt in sf[i])))
            if dl and i < len(dl["regions"]):
                r = dl["regions"][i]
                print("  DLS %2d: keys %d-%d sample %d %s" %
                      (i, r["keys"][0], r["keys"][1], r.get("sample", -1), fmt_wsmp(r["wsmp"])))
                if r["art"]:
                    print("          art %s" % fmt_art(r["art"]))
        print()

    print("Samples: SF2 index, DLS index with the same data, SF2 loop/type, DLS wave wsmp")
    hashes = {}
    for i, w in enumerate(waves):
        hashes.setdefault(hashlib.sha1(w["pcm"]).hexdigest(), i)
    for i, s in enumerate(samples):
        d = hashes.get(hashlib.sha1(s["pcm"]).hexdigest())
        if d is None and i >= len(waves):
            continue
        line = "  %3d %-8s dls %-4s loop %d-%d type %d pitch %d corr %d" % (
            i, s["name"], d if d is not None else "-", s["loop"][0], s["loop"][1], s["type"],
            s["pitch"], s["corr"])
        if d is not None:
            line += " | " + fmt_wsmp(waves[d]["wsmp"])
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
