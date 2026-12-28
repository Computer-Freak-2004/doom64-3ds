#!/usr/bin/env python3
# wadprobe.py - checks whether the graphics and sounds of the 2020 remaster WAD convert back
# exactly into the lumps WadGen makes from the ROM. It decodes the remaster PNGs and WAVs and our
# lumps and compares size, sprite offsets, palette and pixels (or samples). Prints only counts,
# names and the kind of difference, no game data. Needs wadcompare.py in the same folder.
# Usage: python3 wadprobe.py OURS.WAD REMASTER.WAD > wadprobe.txt

import struct
import sys
import zlib

from wadcompare import read_wad


# ---------------------------------------------------------------------------------------------
# PNG (remaster)

def png_read(data):
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        return None

    png = {"chunks": [], "plte": None, "trns": None, "grab": None}
    idat = b""
    pos = 8

    while pos + 8 <= len(data):
        length, ctype = struct.unpack_from(">I4s", data, pos)
        body = data[pos + 8:pos + 8 + length]
        ctype = ctype.decode("ascii", "replace")
        png["chunks"].append(ctype)

        if ctype == "IHDR":
            png["w"], png["h"], png["depth"], png["color"] = struct.unpack_from(">IIBB", body, 0)
        elif ctype == "PLTE":
            png["plte"] = [tuple(body[i:i + 3]) for i in range(0, len(body), 3)]
        elif ctype == "tRNS":
            png["trns"] = body
        elif ctype == "grAb":
            png["grab"] = struct.unpack(">ii", body[:8])
        elif ctype == "IDAT":
            idat += body

        pos += 12 + length

    png["idat"] = idat
    return png


def png_indices(png):
    """The pixel indices of an indexed PNG (color type 3), row by row, or None."""
    if png.get("color") != 3:
        return None

    depth = png["depth"]
    w = png["w"]
    h = png["h"]
    raw = zlib.decompress(png["idat"])
    stride = (w * depth + 7) // 8
    bpp = 1
    out = []
    prev = bytearray(stride)
    pos = 0

    for _ in range(h):
        ftype = raw[pos]
        line = bytearray(raw[pos + 1:pos + 1 + stride])
        pos += 1 + stride

        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if ftype == 1:
                line[i] = (line[i] + a) & 255
            elif ftype == 2:
                line[i] = (line[i] + b) & 255
            elif ftype == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif ftype == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255

        row = []
        if depth == 8:
            row = list(line[:w])
        else:
            per = 8 // depth
            mask = (1 << depth) - 1
            for x in range(w):
                byte = line[x // per]
                shift = 8 - depth * (x % per + 1)
                row.append((byte >> shift) & mask)

        out.append(row)
        prev = line

    return out


def rgbds(rgb):
    r, g, b = rgb[:3]
    return (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10)


# ---------------------------------------------------------------------------------------------
# Our lumps (WadGen output)

def nibbles(data, width, height, low_first):
    rows = []
    for y in range(height):
        row = []
        for x in range(width):
            byte = data[(y * width + x) >> 1]
            first = (x & 1) == 0
            if first == low_first:
                row.append(byte & 15)
            else:
                row.append(byte >> 4)
        rows.append(row)
    return rows


def ours_sprite(data):
    w, h, ox, oy, ext = struct.unpack_from("<hhhhh", data, 0)
    pos = 10
    s = {"w": w, "h": h, "ox": ox, "oy": oy, "ext": ext}

    if ext == 0:
        size = (w * h) >> 1
        s["pix_lo"] = nibbles(data[pos:pos + size], w, h, True)
        s["pix_hi"] = nibbles(data[pos:pos + size], w, h, False)
        pal = data[pos + size:pos + size + 32]
        s["pal"] = list(struct.unpack("<16H", pal)) if len(pal) == 32 else None
    else:
        ntiles = struct.unpack_from("<h", data, pos)[0]
        pos += 2 + ntiles * 2
        size = w * h
        pix = data[pos:pos + size]
        s["pix_lo"] = s["pix_hi"] = [list(pix[y * w:(y + 1) * w]) for y in range(h)]
        pal = data[pos + size:pos + size + 512]
        s["pal"] = list(struct.unpack("<256H", pal)) if len(pal) == 512 else None

    return s


def ours_texture(data):
    dsw, dsh, numpal = struct.unpack_from("<BBh", data, 0)
    w = 8 << dsw
    h = 8 << dsh
    size = (w * h) >> 1
    pix = data[4:4 + size]
    pals = data[4 + size:4 + size + numpal * 32]
    return {
        "w": w, "h": h, "numpal": numpal,
        "pix_lo": nibbles(pix, w, h, True),
        "pix_hi": nibbles(pix, w, h, False),
        "pal": list(struct.unpack("<%dH" % (len(pals) // 2), pals)),
    }


def ours_gfx(data):
    w, h = struct.unpack_from("<HH", data, 0)
    pix = data[8:8 + w * h]
    pal = data[8 + w * h:8 + w * h + 512]
    return {
        "w": w, "h": h,
        "pix_lo": [list(pix[y * w:(y + 1) * w]) for y in range(h)],
        "pal": list(struct.unpack("<256H", pal)) if len(pal) == 512 else None,
    }


# ---------------------------------------------------------------------------------------------
# Comparing

def compare_pixels(ours_rows, png_rows, w, h):
    """Equal within the PNG size (ours can be padded to a power of two)."""
    if ours_rows is None or png_rows is None:
        return False
    for y in range(h):
        if y >= len(ours_rows) or ours_rows[y][:w] != png_rows[y][:w]:
            return False
    return True


def compare_image(kind, ours, png):
    """Returns a list of results: 'size', 'offset', 'palette', 'pixels' as ok/bad/-."""
    res = {}
    idx = png_indices(png)
    w, h = png["w"], png["h"]

    res["indexed"] = "ok" if idx is not None else "bad"
    res["size"] = "ok" if (w <= ours["w"] and h == ours["h"]) else "bad"

    if kind == "S":
        res["offset"] = "ok" if png["grab"] == (ours["ox"], ours["oy"]) else \
            ("-" if png["grab"] is None else "bad")

    if png["plte"] is None or ours.get("pal") is None:
        res["palette"] = "-"
    else:
        theirs = [rgbds(c) for c in png["plte"]]
        n = min(len(theirs), len(ours["pal"]))
        res["palette"] = "ok" if theirs[:n] == ours["pal"][:n] else "bad"

    if idx is None:
        res["pixels"] = "-"
    elif compare_pixels(ours["pix_lo"], idx, w, h):
        res["pixels"] = "ok"
    elif "pix_hi" in ours and compare_pixels(ours["pix_hi"], idx, w, h):
        res["pixels"] = "ok (high nibble first)"
    else:
        res["pixels"] = "bad"

    return res


def compare_sound(ours, wav):
    """Ours: raw 16 bit samples; remaster: WAV. Checks the format and whether the samples match."""
    if wav[:4] != b"RIFF" or wav[8:12] != b"WAVE":
        return "B not WAV"

    fmt = None
    pcm = b""
    pos = 12
    while pos + 8 <= len(wav):
        cid, size = struct.unpack_from("<4sI", wav, pos)
        if cid == b"fmt ":
            fmt = struct.unpack_from("<HHIIHH", wav, pos + 8)
        elif cid == b"data":
            pcm = wav[pos + 8:pos + 8 + size]
        pos += 8 + size + (size & 1)

    if fmt is None:
        return "no fmt"

    _, channels, rate, _, _, bits = fmt
    desc = "%d Hz %d bit %d ch" % (rate, bits, channels)

    if bits != 16:
        return desc + ", not 16 bit"

    theirs = struct.unpack("<%dh" % (len(pcm) // 2), pcm)
    mine = struct.unpack("<%dh" % (len(ours) // 2), ours[:len(ours) & ~1])

    if theirs == mine:
        return desc + ", samples = ours"
    if len(theirs) == 2 * len(mine):
        if theirs[0::2] == mine:
            return desc + ", 2x the samples, every 2nd = ours"
        if theirs[1::2] == mine:
            return desc + ", 2x the samples, every 2nd (odd) = ours"
        # how close: average difference of every 2nd sample
        diff = sum(abs(t - m) for t, m in zip(theirs[0::2], mine)) / max(len(mine), 1)
        return desc + ", 2x the samples, different (avg diff %d)" % round(diff, -1)
    return desc + ", %d vs %d samples" % (len(theirs), len(mine))


def main():
    if len(sys.argv) < 3:
        print("Usage: python3 wadprobe.py OURS.WAD REMASTER.WAD")
        return 1

    _, lumps_a = read_wad(sys.argv[1])
    _, lumps_b = read_wad(sys.argv[2])
    by_name_b = {}
    for b in lumps_b:
        by_name_b.setdefault(b["name"], b)

    totals = {}
    examples = {}
    png_info = {}
    sounds = {}

    for a in lumps_a:
        b = by_name_b.get(a["name"])
        if b is None or a["data"] == b["data"]:
            continue

        sec = a["section"]
        png = png_read(b["data"])

        if png is not None:
            key = "%s color %d depth %d, %s" % (sec or "-", png.get("color", -1), png.get("depth", -1),
                                               ",".join(c for c in dict.fromkeys(png["chunks"])))
            png_info[key] = png_info.get(key, 0) + 1

            try:
                if sec == "S":
                    ours = ours_sprite(a["data"])
                    kind = "S"
                elif sec == "T":
                    ours = ours_texture(a["data"])
                    kind = "T"
                else:
                    ours = ours_gfx(a["data"])
                    kind = "G"
                res = compare_image(kind, ours, png)
            except Exception as e:
                res = {"error": type(e).__name__}

            for k, v in res.items():
                t = totals.setdefault((sec or "-", k), {})
                t[v] = t.get(v, 0) + 1
                if v not in ("ok", "-", "ok (high nibble first)"):
                    examples.setdefault((sec or "-", k), []).append(
                        "%s (ours %sx%s, png %sx%s%s)" % (
                            a["name"], ours.get("w", "?") if isinstance(ours, dict) else "?",
                            ours.get("h", "?") if isinstance(ours, dict) else "?",
                            png.get("w"), png.get("h"),
                            ", grAb %s vs %s" % (png["grab"], (ours.get("ox"), ours.get("oy")))
                            if k == "offset" else ""))
        elif a["name"].startswith("SFX_"):
            r = compare_sound(a["data"], b["data"])
            sounds[r] = sounds.get(r, 0) + 1

    print("PNG kinds in the remaster (section, color type, bit depth, chunks): count")
    for k in sorted(png_info):
        print("  %-70s %5d" % (k, png_info[k]))
    print()

    print("Images, per section and check: results")
    for (sec, k) in sorted(totals):
        print("  %-3s %-8s %s" % (sec, k, ", ".join("%s %d" % (v, n) for v, n in sorted(totals[(sec, k)].items()))))
    print()

    print("First differing images per check (up to 8)")
    for key in sorted(examples):
        print("  %s %s:" % key)
        for e in examples[key][:8]:
            print("    " + e)
    print()

    print("Sound effects (ours vs remaster WAV): count")
    for k in sorted(sounds):
        print("  %-60s %4d" % (k, sounds[k]))

    return 0


if __name__ == "__main__":
    sys.exit(main())
