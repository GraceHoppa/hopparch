#!/usr/bin/env python3
"""Turn a hoppix --dump file into PPM frames on stdout (for ffmpeg), drawn with
the Linux console font Terminus, so the GIFs look like the real thing.
Usage: render.py FRAMES.dump [FONT.psfu.gz] | ffmpeg -f image2pipe -c:v ppm -i - ..."""
import gzip, sys

FONT = sys.argv[2] if len(sys.argv) > 2 else "/usr/share/kbd/consolefonts/Lat2-Terminus16.psfu.gz"
BG = (22, 22, 30)
PAL = [  # 0-7 normal, 8-15 bright (the game's BRIGHT bit)
    (59, 63, 81), (224, 85, 106), (139, 209, 122), (217, 150, 78),
    (82, 98, 190), (180, 110, 224), (79, 184, 204), (184, 188, 200),
    (110, 115, 140), (255, 110, 130), (166, 240, 143), (255, 224, 102),
    (122, 162, 255), (215, 140, 255), (126, 224, 240), (255, 255, 255),
]
PAD = 12

def load_psf2(path):
    data = gzip.open(path).read() if path.endswith(".gz") else open(path, "rb").read()
    assert data[:4] == b"\x72\xb5\x4a\x86", "not a PSF2 font"
    hdr = [int.from_bytes(data[4 + 4 * i: 8 + 4 * i], "little") for i in range(7)]
    _, hsize, flags, count, csize, height, width = hdr
    glyphs = [data[hsize + i * csize: hsize + (i + 1) * csize] for i in range(count)]
    cmap = {}
    if flags & 1:  # unicode table: per glyph, UTF-8 chars, 0xFE sequences, 0xFF end
        pos = hsize + count * csize
        for i in range(count):
            end = data.index(b"\xff", pos)
            entry = data[pos:end].split(b"\xfe")[0]
            for ch in entry.decode("utf-8", "ignore"):
                cmap.setdefault(ch, i)
            pos = end + 1
    return glyphs, cmap, width, height

glyphs, cmap, GW, GH = load_psf2(FONT)
ROWB = (GW + 7) // 8
cache = {}

def glyph_rows(ch, at):
    key = (ch, at)
    if key not in cache:
        g = glyphs[cmap.get(chr(ch), cmap.get("?", 0))]
        fg = bytes(PAL[at & 15]); bg = bytes(BG)
        rows = []
        for r in range(GH):
            bits = int.from_bytes(g[r * ROWB:(r + 1) * ROWB], "big")
            rows.append(b"".join(fg if bits >> (ROWB * 8 - 1 - c) & 1 else bg for c in range(GW)))
        cache[key] = rows
    return cache[key]

def main():
    d = open(sys.argv[1], "rb").read()
    assert d[:4] == b"HXD1"
    w, h = d[4], d[5]
    size = w * h * 2
    W, H = w * GW + 2 * PAD, h * GH + 2 * PAD
    head = b"P6 %d %d 255\n" % (W, H)
    padrow = bytes(BG) * W
    side = bytes(BG) * PAD
    out = sys.stdout.buffer
    for off in range(6, len(d) - size + 1, size):
        f = d[off:off + size]
        parts = [head] + [padrow] * PAD
        for y in range(h):
            cells = [glyph_rows(f[(y * w + x) * 2], f[(y * w + x) * 2 + 1]) for x in range(w)]
            for r in range(GH):
                parts.append(side + b"".join(c[r] for c in cells) + side)
        parts += [padrow] * PAD
        out.write(b"".join(parts))

main()
