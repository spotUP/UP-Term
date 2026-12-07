#!/usr/bin/env python3
"""B7, the one reachability test of tools/gen_dopus_toolbar.py: the generator's own command line (what `make
dopus-toolbar` runs) turns the md5-checked upstream Buttons/Toolbar of DOpus5_104_os3.lha and dist/dopus-toolbar.txt
into Images/<name> and Buttons/Patina-toolbar. Asserts: every image path the bank names exists in the drawer, each
image decodes as ILBM at the measured upstream size (its set's size) with depth 3 and has glyph pixels (the sentinel: the
generator ran), the Borderless flag is set, and the bank differs from upstream only in the image paths and that flag.
DT-1: size sets 16, 24, 32 x square and tall pixel, depth 3, one bank per set.
DT-8: glyphs come from the Lucide SVG source on the pixel grid (tools/svg_raster.py): the share of partial pixels
(levels 1-2 over all glyph pixels) of every set's images stays under its ceiling (font-outline baseline measured
2026-11-08: 16 0.56, 16t 0.66, 24 0.34, 24t 0.47, 32 0.36, 32t 0.43; SVG path 0.35, 0.35, 0.20, 0.31, 0.20, 0.31), and
a straight horizontal or vertical stroke is full level only, its round caps aside.
DT-9: two families, "outline-<size>" from Lucide and "filled-<size>" from Phosphor Fill (the default), twelve sets and
banks; the filled share measured 2026-11-08: 16 0.10, 16t 0.15, 24 0.08, 24t 0.12, 32 0.07, 32t 0.09. The default bank
checked byte for byte against upstream is DOPUS_TOOLBAR_SET (patina/menu_theme.h), filled-24.
Run: python3 -I tests/test_dopus_toolbar.py   (skips when the vendored archive, build/lucide or build/phosphor is absent)"""
import hashlib, pathlib, re, struct, subprocess, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
sys.path.insert(0, str(ROOT / 'tools' / 'rig'))
# Patina's icon tools (patina split S9): the pinned Patina source the patina-src target extracts
PATINA_SRC = ROOT / 'build/patina' / dict(l.split(None, 1) for l in (ROOT / "tools/patina.rev").read_text().splitlines() if l.strip() and not l.startswith("#"))["commit"].strip() / 'src'
sys.path.append(str(PATINA_SRC / 'tools'))
import ilbm_decode, paths, svg_raster, gen_lucide_icons

ARCHIVE = pathlib.Path(paths.VENDOR) / 'dopus5-5.104' / 'DOpus5_104_os3.lha'
MD5 = '0800b7b3bf02c83bd45a84d038ee483e'
TGZ = ROOT / 'build' / 'lucide' / 'lucide-static-1.66.0.tgz'
TTF = ROOT / 'build' / 'phosphor' / 'Phosphor-Fill.ttf'
TABLE = ROOT / 'dist' / 'dopus-toolbar.txt'
HAND = ROOT / 'dist' / 'dopus-toolbar-hand'
CEILING = {'outline-16': 0.42, 'outline-16t': 0.40, 'outline-24': 0.25, 'outline-24t': 0.36, 'outline-32': 0.25, 'outline-32t': 0.36,
           'filled-16': 0.15, 'filled-16t': 0.20, 'filled-24': 0.12, 'filled-24t': 0.17, 'filled-32': 0.12, 'filled-32t': 0.14}
DEFAULT = re.search(r'#define DOPUS_TOOLBAR_SET "([^"]+)"', (PATINA_SRC / 'patina' / 'menu_theme.h').read_text()).group(1)
FLAGS_OFF = 12 + 8 + 128   # FORM header, BTNW chunk header, CFG_BTNW flags (dopus5.h)


def chunks(buf):
    pos, out = 12, []
    while pos < len(buf):
        tag, size = buf[pos:pos + 4], struct.unpack('>L', buf[pos + 4:pos + 8])[0]
        out.append((tag, buf[pos + 8:pos + 8 + size]))
        pos += 8 + size + (size & 1)
    return out


@unittest.skipUnless(ARCHIVE.exists() and TGZ.exists() and TTF.exists(),
                     'vendored DOpus archive, build/lucide or build/phosphor missing (make lucide phosphor)')
def walk(buf):
    pos = 0
    while pos < len(buf):
        n = struct.unpack('>L', buf[pos + 4:pos + 8])[0]
        yield buf[pos:pos + 8 + n + (n & 1)]
        pos += 8 + n + (n & 1)


def check_arrow(self, d, w, h):
    """Each arrow file is a FORM ANIM of 3 ILBM frames: the first a depth 3, 8 pen, masking 2 image of the set's size (+2 for _frame)
    with ink, the other two ANIM-5 deltas that change nothing."""
    import gen_dopus_toolbar as gd
    for name, grow in zip(gd.ARROW_NAMES, (0, 2)):
        b = (d / name).read_bytes()
        self.assertEqual((b[:4], b[8:12], struct.unpack('>L', b[4:8])[0]), (b'FORM', b'ANIM', len(b) - 8), name)
        pos, frames = 12, []
        while pos < len(b):
            n = struct.unpack('>L', b[pos + 4:pos + 8])[0]
            frames.append(b[pos + 8:pos + 8 + n])
            pos += 8 + n + (n & 1)
        self.assertEqual([f[:4] for f in frames], [b'ILBM'] * 3, name)
        self.assertIn(b'DPAN', frames[0])
        self.assertIn(b'CMAP' + struct.pack('>L', 24), frames[0])
        self.assertEqual(frames[1], frames[2])
        self.assertEqual(frames[1][4:8 + 4], b'ANHD' + struct.pack('>L', 40))
        self.assertEqual(frames[1][12], 5)   # ANHD op 5
        body = b''.join(c for c in walk(frames[0][4:]) if c[:4] in (b'BMHD', b'CMAP', b'BODY'))
        img = b'FORM' + struct.pack('>L', 4 + len(body)) + b'ILBM' + body
        iw, ih, depth, _, cmap, rows = ilbm_decode.decode(img)
        self.assertEqual((iw, ih, depth), (w + grow, h + grow, 3), name)
        self.assertTrue(sum(1 for r in rows for v in r if v) > 20, name)


class DopusToolbar(unittest.TestCase):
    def test_generated_bank_is_complete_and_flat(self):
        self.assertEqual(hashlib.md5(ARCHIVE.read_bytes()).hexdigest(), MD5)
        with tempfile.TemporaryDirectory() as t:
            t = pathlib.Path(t)
            subprocess.run(['lha', '-xqw=' + str(t / 'up'), str(ARCHIVE), 'DOpus5/Buttons/Toolbar'], check=True)
            up = (t / 'up' / 'DOpus5' / 'Buttons' / 'Toolbar').read_bytes()
            # DT-12: the tall sets come from the hand drawer (a copy of dist/dopus-toolbar-hand, the drawer make passes);
            # one brush gets a sentinel pixel, accent pen 5 at (0, 0), that the rasteriser never draws
            import shutil
            import gen_dopus_toolbar as gd
            shutil.copytree(HAND, t / 'hand')
            sent = t / 'hand' / 'filled-24t' / 'Makedir.small'
            sw, sh, _, _, _, srows = ilbm_decode.decode(sent.read_bytes())
            srows[0][0] = 5
            sent.write_bytes(gd.ilbm(sw, sh, srows))
            subprocess.run([sys.executable, '-I', str(ROOT / 'tools' / 'gen_dopus_toolbar.py'), str(TABLE), str(TGZ), str(TTF),
                            str(t / 'up' / 'DOpus5' / 'Buttons' / 'Toolbar'), str(t / 'out'), str(t / 'hand')], check=True)
            self.assertEqual(ilbm_decode.decode((t / 'out' / 'Images' / 'filled-24t' / 'Makedir.small').read_bytes())[5][0][0], 5)
            for hs in gd.HAND_SETS:
                for f in (t / 'hand' / hs).iterdir():
                    self.assertEqual(ilbm_decode.decode((t / 'out' / 'Images' / hs / f.name).read_bytes())[5],
                                     ilbm_decode.decode(f.read_bytes())[5], f)
            self.assertEqual(DEFAULT, 'filled-24')
            bank = (t / 'out' / 'Buttons' / ('Patina-toolbar-' + DEFAULT)).read_bytes()
            drawer = t / 'out' / 'Images' / DEFAULT

            # every image the bank names exists, decodes at the upstream size and carries glyph pixels
            paths_in_bank = set()
            for tag, data in chunks(bank):
                if tag == b'BUTN':
                    paths_in_bank |= set(re.findall(rb'dopus5:images/[^\0]+', data, re.I))
            self.assertEqual(len(paths_in_bank), 22)
            for p in paths_in_bank:
                self.assertTrue(p.lower().startswith(('dopus5:images/patina/%s/' % DEFAULT).encode()), p)
                f = drawer / p.decode().split('/')[-1]
                self.assertTrue(f.exists(), f)
                w, h, depth, _, cmap, rows = ilbm_decode.decode(f.read_bytes())
                self.assertEqual((w, h), (24, 24))
                self.assertEqual(depth, 3)
                self.assertEqual(len(cmap), 3 * 8)
                self.assertGreater(sum(1 for r in rows for v in r if v), 20, f)   # not blank
                self.assertTrue(any(v == 3 for r in rows for v in r), f)   # levels map 1:1 to pens: full glyph is pen 3
                self.assertTrue(set(v for r in rows for v in r) <= {0, 1, 2, 3}, f)   # no accent pen in the glyph levels

            # DT-1 / DT-9: every size set of both families exists, square and tall pixel (half the height), one bank per
            # set, bank paths name the set, and nothing else is written
            want = [(f + '-' + s, w, h) for f in ('outline', 'filled')
                    for s, w, h in [('16', 16, 16), ('16t', 16, 8), ('24', 24, 24), ('24t', 24, 12), ('32', 32, 32), ('32t', 32, 16)]]
            self.assertEqual(sorted(p.name for p in (t / 'out' / 'Images').iterdir()), sorted(n for n, _, _ in want))
            self.assertEqual(sorted(p.name for p in (t / 'out' / 'Buttons').iterdir()), sorted('Patina-toolbar-' + n for n, _, _ in want))
            # every table row yields its image in every set, plus NAME_s.small for each row without its own _s row
            rows = gd.parse_map(TABLE)
            expect = sorted({r[0] for r in rows} | ({gd.selected_name(r[0], rows) for r in rows} - {None}))
            arrows = sorted(gd.ARROW_NAMES)
            self.assertEqual(len(expect), len(rows) + sum(1 for r in rows if gd.selected_name(r[0], rows)))
            for name, _, _ in want:
                self.assertEqual(sorted(p.name for p in (t / 'out' / 'Images' / name).iterdir()), sorted(expect + arrows), name)
                check_arrow(self, t / 'out' / 'Images' / name, *[x for x in want if x[0] == name][0][1:])
            for name, w, h in want:
                b = (t / 'out' / 'Buttons' / ('Patina-toolbar-' + name)).read_bytes()
                self.assertIn(('dopus5:images/Patina/%s/' % name).encode(), b)
                w2, h2, d2, _, _, rows2 = ilbm_decode.decode((t / 'out' / 'Images' / name / 'Directory').read_bytes() if (t / 'out' / 'Images' / name / 'Directory').exists() else next(p for p in (t / 'out' / 'Images' / name).iterdir() if p.name not in gd.ARROW_NAMES).read_bytes())
                self.assertEqual((w2, h2, d2), (w, h, 3), name)
                self.assertTrue(any(v for r in rows2 for v in r), name)
                # DT-8: partial-pixel share of the whole set under its ceiling (the font path is over every one); the
                # hand-drawn sets (DT-12) are the owner's pixels, not the rasteriser's, so the ceiling is not theirs
                if name in gd.HAND_SETS:
                    continue
                part = tot = 0
                for f in (p for p in (t / 'out' / 'Images' / name).iterdir() if p.name not in gd.ARROW_NAMES):
                    lv = [v for r in ilbm_decode.decode(f.read_bytes())[5] for v in r]
                    tot += sum(1 for v in lv if v)
                    part += sum(1 for v in lv if v in (1, 2))
                self.assertLess(part / tot, CEILING[name], name)

            # Borderless Buttons set; nothing else of the BTNW chunk changed
            self.assertEqual(struct.unpack('>L', up[FLAGS_OFF:FLAGS_OFF + 4])[0] & 0x10, 0)
            self.assertEqual(struct.unpack('>L', bank[FLAGS_OFF:FLAGS_OFF + 4])[0], struct.unpack('>L', up[FLAGS_OFF:FLAGS_OFF + 4])[0] | 0x10)
            self.assertEqual(struct.unpack('>L', bank[4:8])[0], len(bank) - 8)
            # same chunks in the same order, same payload once the drawer and the flag are put back
            uc, bc = chunks(up), chunks(bank)
            self.assertEqual([c[0] for c in uc], [c[0] for c in bc])
            for (tag, ud), (_, bd) in zip(uc, bc):
                if tag == b'BTNW':
                    ud = ud[:128] + struct.pack('>L', struct.unpack('>L', ud[128:132])[0] | 0x10) + ud[132:]
                self.assertEqual(bd.replace(('dopus5:images/Patina/%s/' % DEFAULT).encode(), b'dopus5:images/'), ud)


class HandBrushes(unittest.TestCase):
    """DT-12, where it lives (gen_dopus_toolbar.hand_brush): the owner's brush from any paint program is re-encoded as
    the generator's own (its CMAP, masking 2), and a wrong size or a pen above 6 stops the build."""
    def brush(self, w, h, rows, cmap=b'\xff' * 24):
        import gen_dopus_toolbar as gd
        b = bytearray(gd.ilbm(w, h, rows))
        i = b.index(b'CMAP') + 8
        b[i:i + 24] = cmap
        return bytes(b)

    def test_reencoded_with_generator_cmap(self):
        import gen_dopus_toolbar as gd
        rows = [[(x + y) % 7 for x in range(24)] for y in range(12)]
        with tempfile.TemporaryDirectory() as t:
            f = pathlib.Path(t) / 'b'
            f.write_bytes(self.brush(24, 12, rows))
            out = gd.hand_brush(f, 24, 12)
        self.assertEqual(out, gd.ilbm(24, 12, rows))

    def test_wrong_size_or_pen_stops(self):
        import gen_dopus_toolbar as gd
        with tempfile.TemporaryDirectory() as t:
            f = pathlib.Path(t) / 'b'
            f.write_bytes(self.brush(24, 24, [[0] * 24] * 24))
            with self.assertRaisesRegex(SystemExit, '24x24, the set needs 24x12'):
                gd.hand_brush(f, 24, 12)
            f.write_bytes(self.brush(24, 12, [[7] * 24] * 12))
            with self.assertRaisesRegex(SystemExit, r'pens \[7\]'):
                gd.hand_brush(f, 24, 12)

    def test_tall_sets_only(self):
        import gen_dopus_toolbar as gd
        self.assertEqual(sorted(gd.HAND_SETS), sorted(f + '-' + s for f in ('outline', 'filled') for s in ('16t', '24t', '32t')))
        self.assertEqual(sorted(p.name for p in HAND.iterdir()), sorted(gd.HAND_SETS))


class StraightStrokes(unittest.TestCase):
    """DT-8, where it lives (svg_raster.coverage at the generator's STROKE_PX): a horizontal and a vertical Lucide
    stroke land on whole pixels at every set. Inside the stroke (between the cap pixels) every pixel is level 3; a
    level 1-2 pixel exists only in the cap pixel at each end; nothing outside the stroke's rows (or columns) is inked."""
    def check(self, svg, w, h, pen, horizontal):
        lv = [[gen_lucide_icons.level(c) for c in r] for r in svg_raster.coverage(svg, w, h, pen)]
        if not horizontal:   # transpose: the vertical stroke read as a horizontal one
            lv = [list(c) for c in zip(*lv)]
        inked = [i for i, r in enumerate(lv) if any(r)]
        cols = [x for x in range(len(lv[0])) if any(r[x] for r in lv)]
        for i in inked:
            self.assertEqual(lv[i][cols[0] + 1:cols[-1]], [3] * (cols[-1] - cols[0] - 1), (w, h, horizontal, lv[i]))
        return len(inked)

    def test_straight_strokes_full_level(self):
        import gen_dopus_toolbar as gd
        for name, fam, w, h in gd.sets():
            if fam != 'outline':   # only the Lucide family is stroked
                continue
            pen = gd.STROKE_PX[w]
            rows = self.check('<svg viewBox="0 0 24 24" fill="none" stroke="currentColor"><path d="M4 12h16"/></svg>', w, h, pen, True)
            cols = self.check('<svg viewBox="0 0 24 24" fill="none" stroke="currentColor"><path d="M12 4v16"/></svg>', w, h, pen, False)
            self.assertEqual(cols, pen, name)                                   # whole columns, the pen's width
            self.assertEqual(rows, pen if h == w else max(1, pen * h // w), name)   # whole rows (tall: half, at least 1)


class FilledStemsKeepAspect(unittest.TestCase):
    """DT-12 (owner, rig 63 32t: "the + has different line thickness on the horizontal line and vertical line"):
    a filled glyph's bars and cut-outs keep one physical thickness both ways at every filled set. A + cut out of a
    filled square, arms 1.5/24 of the design thick (as Phosphor's folder-plus at 32x16: 0.75 rows, 1.5 columns), comes
    out with its horizontal arm r whole rows high and its vertical arm r * w / h whole columns wide, r at least 1:
    the cut-out stays open and the + is not twice as thick one way."""
    SVG = ('<svg viewBox="0 0 24 24"><path d="M2 2H22V22H2Z'
           'M11.25 5V11.25H5V12.75H11.25V19H12.75V12.75H19V11.25H12.75V5Z"/></svg>')   # hole wound the other way

    def test_plus_cut_out_same_thickness_both_ways(self):
        import gen_dopus_toolbar as gd
        for name, fam, w, h in gd.sets():
            if fam != 'filled':
                continue
            lv = [[gen_lucide_icons.level(c) for c in r] for r in svg_raster.coverage(self.SVG, w, h, gd.STROKE_PX[w])]
            mid_r, mid_c = h // 4, w // 4    # a row / column through the vertical / horizontal arm, off the crossing
            gap_cols = [x for x in range(w) if lv[mid_r][x] == 0 and 0 < x < w - 1 and any(lv[mid_r][:x]) and any(lv[mid_r][x:])]
            gap_rows = [y for y in range(h) if lv[y][mid_c] == 0 and 0 < y < h - 1 and any(r[mid_c] for r in lv[:y]) and any(r[mid_c] for r in lv[y:])]
            self.assertTrue(gap_rows and gap_cols, (name, lv))
            self.assertEqual(len(gap_cols), len(gap_rows) * (w // h), (name, gap_rows, gap_cols))


class InstallScript(unittest.TestCase):
    """dist/addons/dopus/install.dos carries one installer body: one CHECKFRAG include, one Lab dopus, and the old bank
    names (Patina-toolbar with no set, and the DT-1 sets 16 ... 32t with no family) only in Deletes of the old banks."""
    def test_body_once_and_old_bank_only_deleted(self):
        t = (ROOT / 'dist' / 'addons' / 'dopus' / 'install.dos').read_text()
        self.assertEqual(t.count('@include dist/common/@CHECKFRAG@'), 1)
        self.assertEqual(t.count('Lab dopus'), 1)
        self.assertEqual(t.count('record.dos'), 1)
        for line in t.splitlines():
            if re.search(r'Patina-toolbar(-\d+t?)?(?![-\w])|Patina/\d+t?(?![-\w])', line) and not line.lstrip().startswith(';'):
                self.assertIn('Delete', line, line)


if __name__ == '__main__':
    unittest.main()
