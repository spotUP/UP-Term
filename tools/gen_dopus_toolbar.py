#!/usr/bin/env python3
"""Flat toolbar banks for Directory Opus 5.104 (task B7), in two icon families (DT-9).

usage: gen_dopus_toolbar.py <table> <lucide-static.tgz> <Phosphor-Fill.ttf> <upstream Buttons/Toolbar> <out dir> [<hand dir>]
       gen_dopus_toolbar.py --export-hand <out dir> <hand dir>

DT-12 (owner 2026-11-09): the tall sets (HAND_SETS) are drawn by hand, not by the rasteriser: a 1-row bar can not sit
centred on a 1:2 pixel grid (the + of folder-plus), so the owner touches every tall brush up. <hand dir>/<set>/<name> is
the owner's ILBM (any paint program: any CMAP, compression or masking); it is decoded (tools/ilbm_decode.py), checked
for the set's size and pens 0-6, and written back as this generator's own brush (CMAP, masking 2, uncompressed), so DOpus
and dopustb_core.c dt_cmap see the same format as for a generated set. A tall set image with no hand file is an error.
--export-hand copies a built <out dir>'s tall images into <hand dir> as starting files (existing hand files are kept).

Writes <out>/Images/<set>/<name> (IFF ILBM brushes, FORM ILBM / BMHD / CMAP of 8 pens / BODY, pens 0-6) and
<out>/Buttons/Patina-toolbar-<set>, one per set. A set is a family and a size: "outline-16" ... "outline-32t" and
"filled-16" ... "filled-32t" (sizes 16, 24, 32, each square and tall; patina/dopustb_core.c dt_set_name makes the same
names). Both families are drawn by tools/svg_raster.py on the pixel grid (DT-8: design grid to whole pixels, straight
edges whole pixels), levels by gen_lucide_icons.level:
  outline  the Lucide SVG source (package/icons/<glyph>.svg in the lucide-static tarball), stroke STROKE_PX;
  filled   the Phosphor Fill glyph (codepoints.json beside the font names its code point), its outline turned into an SVG
           path on the font's 1024 em square (y = ascent 960 - font y) and filled, the default family (icon-style filled).
The bank is the upstream default toolbar bank with only two differences, the image paths
(dopus5:images/X -> dopus5:images/Patina/<set>/X) and the Borderless Buttons flag (BTNWF_BORDERLESS, dopus5.h CFG_BTNW
flags). The glyph map is the table file (`<image name> <lucide glyph> <phosphor glyph>` per line), nothing is named here.

Bank format (dopus5 source include/dopus/dopus5.h CFG_BTNW, config/): FORM EPUS { BTNW, then BUTN and FUNC chunks }.
BUTN chunks carry NUL terminated strings (image path, button name); only the image paths change, so each BUTN
size and the FORM size are recomputed (chunks stay padded to even)."""
import json
import pathlib
import re
import struct
import sys
import tarfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
ROOT = pathlib.Path(__file__).resolve().parents[1]
# Patina's icon tools (patina split S9): the pinned Patina source the patina-src target extracts
sys.path.append(str(ROOT / 'build/patina' / dict(l.split(None, 1) for l in (ROOT / "tools/patina.rev").read_text().splitlines() if l.strip() and not l.startswith("#"))["commit"].strip() / 'src/tools'))
import gen_lucide_icons as gl  # noqa: E402
import ilbm_decode  # noqa: E402
import svg_raster  # noqa: E402
from fontTools.pens.svgPathPen import SVGPathPen  # noqa: E402
from fontTools.pens.transformPen import TransformPen  # noqa: E402
from fontTools.ttLib import TTFont  # noqa: E402

# DT-1: size sets. SIZES are the brush widths (upstream's is 24, measured on DOpus5/Images/*.small); each set is square
# (width x width) or tall pixel (width x width/2, for a 2:1 pixel aspect, as gen_lucide_icons.VARIANTS (32, 16)).
# Theme apply picks the set (patina/dopustb_core.c dt_pick_set, which mirrors set_name below).
SIZES = (16, 24, 32)
FAMILIES = ("outline", "filled")   # DT-9: Lucide strokes, Phosphor Fill (the default, dopustb_core dt_set.outline 0)
DEPTH = 3                      # 8 pens
# DT-8 (owner 2026-11-08): the pen in target columns per width; tall sets get half as many rows (svg_raster.coverage).
STROKE_PX = {16: 1, 24: 2, 32: 2}
# Pens: 0 ground (transparent), 1-3 glyph at 33/66/100 percent, 4-6 accent at 33/66/100 percent, 7 ground. Levels map
# 1:1 to pens 1-3.
PEN_OF_LEVEL = (0, 1, 2, 3)
# Placeholder CMAP (Tokyo Night, the blend of render/iconpen_core.c ip_colours). DOpus remaps a brush to the screen by
# its CMAP; theme apply rewrites these 24 bytes from ip_colours itself (dopustb_core.c dt_cmap), so nothing here is a
# second blend: these literals only serve until the first theme apply.
CMAP = ((0x1A, 0x1B, 0x26), (0x49, 0x4D, 0x60), (0x78, 0x7E, 0x9A), (0xA9, 0xB1, 0xD6), (0x3A, 0x48, 0x6B), (0x59, 0x74, 0xB0), (0x7A, 0xA2, 0xF7), (0x1A, 0x1B, 0x26))
OLD_PREFIX = b"dopus5:images/"
BTNW_FLAGS_OFF = 128           # CFG_BTNW: name[32] IBox[8] font[80] pad[3] size[1] columns[2] rows[2] flags[4] = 132 bytes
BORDERLESS = 0x10              # BTNWF_BORDERLESS = 1 << 4


def parse_map(path):
    rows = []
    for line in pathlib.Path(path).read_text().splitlines():
        line = line.split(";", 1)[0].strip()
        if line:
            m = re.fullmatch(r"(\S+)\s+([a-z0-9-]+)\s+([a-z0-9-]+)", line)
            if not m:
                raise SystemExit("%s: bad line: %s" % (path, line))
            rows.append(m.groups())
    if not rows:
        raise SystemExit("%s: no rows" % path)
    return rows


def selected_name(name, rows):
    """NAME_s.small for NAME.small unless the table has its own such row (All_s) or NAME is itself a _s row, else None."""
    stem, _, ext = name.rpartition(".")
    sel = "%s_s.%s" % (stem, ext)
    return None if stem.endswith("_s") or any(r[0] == sel for r in rows) else sel


def set_name(family, width, tall):
    return "%s-%d%s" % (family, width, "t" if tall else "")


def sets():
    """[(set name, family, width, height)]: outline-16, outline-16t, ... filled-32t."""
    return [(set_name(f, w, t), f, w, w // 2 if t else w) for f in FAMILIES for w in SIZES for t in (False, True)]


# DT-12: the sets drawn by hand (dist/dopus-toolbar-hand/<set>), the tall ones.
HAND_SETS = tuple(n for n, _, w, h in sets() if h != w)


def hand_brush(path, w, h):
    """The owner's brush at path, re-encoded as this generator's ILBM; SystemExit unless w x h with pens 0-6."""
    try:
        bw, bh, _, _, _, rows = ilbm_decode.decode(path.read_bytes())
    except (ValueError, TypeError, struct.error) as e:
        raise SystemExit("%s: not a readable ILBM: %s" % (path, e))
    if (bw, bh) != (w, h):
        raise SystemExit("%s: %dx%d, the set needs %dx%d" % (path, bw, bh, w, h))
    bad = sorted({p for row in rows for p in row if p > 6})
    if bad:
        raise SystemExit("%s: pens %s, only 0-6 (0 ground, 1-3 glyph, 4-6 accent)" % (path, bad))
    return ilbm(w, h, rows)


def export_hand(out, hand):
    for sname in HAND_SETS:
        (hand / sname).mkdir(parents=True, exist_ok=True)
        for f in sorted((out / "Images" / sname).iterdir()):
            if not (hand / sname / f.name).exists():   # never overwrite the owner's touched-up brush
                (hand / sname / f.name).write_bytes(f.read_bytes())
    print("[OK] exported %s to %s" % (", ".join(HAND_SETS), hand))


def phosphor_svg(font, cp):
    """The Phosphor Fill glyph of code point cp as an SVG document on the 1024 em square (font y up, SVG y down)."""
    gs = font.getGlyphSet()
    pen = SVGPathPen(gs)
    gs[font.getBestCmap()[cp]].draw(TransformPen(pen, (1, 0, 0, -1, 0, font["hhea"].ascent)))
    em = font["head"].unitsPerEm
    return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d"><path d="%s"/></svg>' % (em, em, pen.getCommands())


def chunk(tag, data):
    return tag + struct.pack(">L", len(data)) + data + (b"\0" if len(data) & 1 else b"")


def ilbm(w, h, pens):
    """FORM ILBM of h rows of w pens 0..7 (uncompressed, masking 2: pen 0 transparent, as upstream's brushes)."""
    art = ["".join(chr(p) for p in row) for row in pens]
    body = gl.mkicon.planes(art, DEPTH, {chr(i): i for i in range(1 << DEPTH)})
    # mkicon.planes is plane after plane; ILBM wants each row's planes together
    wb = ((w + 15) // 16) * 2
    rows = [[body[(p * h + y) * wb:(p * h + y + 1) * wb] for p in range(DEPTH)] for y in range(h)]
    body = b"".join(b"".join(r) for r in rows)
    bmhd = struct.pack(">HHhhBBBBHBBhh", w, h, 0, 0, DEPTH, 2, 0, 0, 0, 44, 44, w, h)
    cmap = b"".join(bytes(c) for c in CMAP)
    return chunk(b"FORM", b"ILBM" + chunk(b"BMHD", bmhd) + chunk(b"CMAP", cmap) + chunk(b"BODY", body))


# The lister toolbar's "<<" arrow: DOpus opens DOpus5:Images/ToolbarArrow.image (and .image_frame, one pixel larger on every
# side) by that fixed name, upstream FORM ANIM of 3 frames (a base ILBM, then two ANIM-5 deltas), 24x24 d8. Ours is the same
# FORM ANIM shape with 3 identical frames (the deltas change nothing: all plane offsets 0), so whichever frame DOpus shows is
# the flat chevron pair. Patina's theme apply copies the file of the picked set over the stock one (dopustb_dos.c).
ARROW_NAMES = ("ToolbarArrow.image", "ToolbarArrow.image_frame")
ARROW_GLYPH = ("chevrons-left", "caret-double-left")   # Lucide, Phosphor Fill: two chevrons pointing left, as upstream's


def anhd(op, w, h, bits):
    return chunk(b"ANHD", struct.pack(">BBHHhhIIBBI16x", op, 0, w, h, 0, 0, 0, 1, 1, 0, bits))


def anim(w, h, pens):
    """FORM ANIM of 3 identical frames of the w x h pens: ILBM (ANHD op 0, DPAN, CMAP, BODY), then 2 ANIM-5 deltas that change nothing."""
    base = ilbm(w, h, pens)[12:]     # the ILBM's chunks: BMHD CMAP BODY
    bmhd_end = 8 + 20
    frame1 = b"ILBM" + base[:bmhd_end] + anhd(0, w, h, 0) + chunk(b"DPAN", struct.pack(">HH4x", 3, 2)) + base[bmhd_end:]
    delta = b"ILBM" + anhd(5, w, h, 2) + chunk(b"DLTA", bytes(64))
    return chunk(b"FORM", b"ANIM" + chunk(b"FORM", frame1) + chunk(b"FORM", delta) + chunk(b"FORM", delta))


def arrow_files(svg, w, h):
    """{file name: FORM ANIM bytes}: the chevrons in the set's w x h, and the _frame one in a ring of ground (pen 0) one pixel wide."""
    cov = svg_raster.coverage(svg, w, h, STROKE_PX[w])
    pens = [[PEN_OF_LEVEL[gl.level(cov[y][x])] for x in range(w)] for y in range(h)]
    ring = [[0] * (w + 2)] + [[0] + r + [0] for r in pens] + [[0] * (w + 2)]
    return {ARROW_NAMES[0]: anim(w, h, pens), ARROW_NAMES[1]: anim(w + 2, h + 2, ring)}


def glyph(svg, w, h):
    cov = svg_raster.coverage(svg, w, h, STROKE_PX[w])
    return ilbm(w, h, [[PEN_OF_LEVEL[gl.level(cov[y][x])] for x in range(w)] for y in range(h)])


def rewrite_bank(src, name):
    """The upstream bank with the image drawer and the Borderless flag changed, nothing else."""
    if src[:4] != b"FORM" or src[8:12] != b"EPUS":
        raise SystemExit("not an Opus bank (FORM EPUS)")
    out, pos, seen = [], 12, 0
    while pos < len(src):
        tag, size = src[pos:pos + 4], struct.unpack(">L", src[pos + 4:pos + 8])[0]
        data = src[pos + 8:pos + 8 + size]
        pos += 8 + size + (size & 1)
        if tag == b"BTNW":
            flags = struct.unpack(">L", data[BTNW_FLAGS_OFF:BTNW_FLAGS_OFF + 4])[0] | BORDERLESS
            data = data[:BTNW_FLAGS_OFF] + struct.pack(">L", flags) + data[BTNW_FLAGS_OFF + 4:]
            seen += 1
        elif tag == b"BUTN":
            data = re.sub(re.escape(OLD_PREFIX), b"dopus5:images/Patina/" + name.encode() + b"/", data, flags=re.I)
        out.append(chunk(tag, data))
    if seen != 1:
        raise SystemExit("bank has %d BTNW chunks" % seen)
    return chunk(b"FORM", b"EPUS" + b"".join(out))


def main():
    if len(sys.argv) == 4 and sys.argv[1] == "--export-hand":
        return export_hand(pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3]))
    if len(sys.argv) not in (6, 7):
        raise SystemExit(__doc__)
    table, tgz, ttf, bank, dest = sys.argv[1:6]
    hand = pathlib.Path(sys.argv[6]) if len(sys.argv) == 7 else None
    with tarfile.open(tgz) as tf:
        by_name = {pathlib.PurePosixPath(m.name).stem: m for m in tf.getmembers()
                   if m.isfile() and re.fullmatch(r"package/icons/[a-z0-9-]+\.svg", m.name)}
        rows = parse_map(table)
        for name, g, _ in rows:
            if g not in by_name:
                raise SystemExit("%s: unknown Lucide glyph: %s" % (table, g))
        svgs = {"outline": {name: tf.extractfile(by_name[g]).read().decode() for name, g, _ in rows}}
        if ARROW_GLYPH[0] not in by_name:
            raise SystemExit("unknown Lucide glyph: %s" % ARROW_GLYPH[0])
        arrow = {"outline": tf.extractfile(by_name[ARROW_GLYPH[0]]).read().decode()}
    font = TTFont(ttf)
    cps = json.loads((pathlib.Path(ttf).parent / "codepoints.json").read_text())
    for name, _, g in rows:
        if g not in cps:
            raise SystemExit("%s: unknown Phosphor glyph: %s" % (table, g))
    if ARROW_GLYPH[1] not in cps:
        raise SystemExit("unknown Phosphor glyph: %s" % ARROW_GLYPH[1])
    arrow["filled"] = phosphor_svg(font, cps[ARROW_GLYPH[1]])
    svgs["filled"] = {name: phosphor_svg(font, cps[g]) for name, _, g in rows}
    dest = pathlib.Path(dest)
    (dest / "Buttons").mkdir(parents=True, exist_ok=True)
    upstream = pathlib.Path(bank).read_bytes()
    for sname, fam, w, h in sets():
        (dest / "Images" / sname).mkdir(parents=True, exist_ok=True)
        for name, _, _ in rows:
            if hand is not None and sname in HAND_SETS:
                if not (hand / sname / name).exists():
                    raise SystemExit("%s: missing; the tall sets are drawn by hand (DT-12)" % (hand / sname / name))
                img = hand_brush(hand / sname / name, w, h)
            else:
                img = glyph(svgs[fam][name], w, h)
            (dest / "Images" / sname / name).write_bytes(img)
            if selected_name(name, rows):
                (dest / "Images" / sname / selected_name(name, rows)).write_bytes(img)
        for fname, data in arrow_files(arrow[fam], w, h).items():
            (dest / "Images" / sname / fname).write_bytes(data)
        (dest / "Buttons" / ("Patina-toolbar-" + sname)).write_bytes(rewrite_bank(upstream, sname))
    print("[OK] %d images x %d sets and Buttons/Patina-toolbar-<set> in %s" % (len(rows), len(sets()), dest))


if __name__ == "__main__":
    main()
