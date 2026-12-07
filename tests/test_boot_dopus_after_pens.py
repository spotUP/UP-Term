"""S92-TBCOLOUR (rig 98, KS 3.1 planar AGA depth 4, DOpus 5 as Workbench): the boot apply sent the DOpus theme before dk_live_pens, so
Opus remapped its toolbar brushes (once, L_RemapImage) against pens that changed under it, and the Workbench ColorMap had no free pen
for the icon holder, so icon slots 8..15 kept the graphics defaults (pen 10 7f007f magenta). Invariants: (1) desk_dos_start sends the
DOpus theme only after dk_live_pens, with dopus_tb_ops.force set so the kept bank is set again; (2) dk_live_pens writes the icon pens
8..15 (ipd_icon_pens_direct) for a theme, after its role pens; (3) dopus_theme_send honours force. Amiga-only code: read as structure."""
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
# Patina's source, drawer and its body() helper test are in the pinned Patina source (patina split S9);
# the rig text it is checked against (tools/rig/rig.py) stays vtcon's
PATINA_SRC = ROOT / "build/patina" / dict(l.split(None, 1) for l in (ROOT / "tools/patina.rev").read_text().splitlines() if l.strip() and not l.startswith("#"))["commit"].strip() / "src"
DESK = (PATINA_SRC / "patina" / "desk_dos.c").read_text()
MT = (PATINA_SRC / "patina" / "menu_theme.c").read_text()
IPD = (PATINA_SRC / "patina" / "iconpen_dos.c").read_text()

sys.path.insert(0, str(PATINA_SRC / "tests"))
from test_revert_live_pens_deferred import body  # noqa: E402


class BootDopusAfterPens(unittest.TestCase):
    def test_boot_send_after_live_pens_forced(self):
        k = DESK.index("PATINA_DESK_START_LIVE_PAL")
        tail = DESK[k:DESK.index("PATINA_DESK_START_WRITES", k)]
        live = tail.index("dk_live_pens(")
        self.assertNotIn("dopus_theme_send(", tail[:live], "boot sends the DOpus theme before the pens are final")
        self.assertNotIn("desk_dos_dopus_theme(", tail[:live], "boot sends the DOpus theme before the pens are final")
        send = tail.index("dopus_theme_send(", live)
        self.assertIn("tb.force = 1", tail[live:send], "the boot send must force the bank re-set (Opus remaps once)")

    def test_live_pens_writes_icon_pens_after_role_pens(self):
        b = body(DESK, "static void dk_live_pens(const gtheme *th, int flat)")
        self.assertLess(b.rindex("SetRGB32("), b.index("ipd_icon_pens_direct()"), "icon pens 8..15 written before the role pens")

    def test_icon_pens_direct_rules(self):
        b = body(IPD, "int ipd_icon_pens_direct(void)")
        self.assertIn("ipd_pen_not_exclusive(", b, "a pen another client holds exclusive must be skipped")
        self.assertIn("ip_holder_owns_roles(depth", b, "only depth 4/5 maps slots 8..15 onto pens 8..15 (ip_fold)")
        self.assertLess(b.index("ipd_icon_rgb("), b.index("LockPubScreenList()"), "theme read (DOS) under the list lock")

    def test_theme_send_honours_force(self):
        head = "int dopus_theme_send(const gtheme *th, long (*send)(const char *port, const char *line, char *result, int cap, void *ud),\n" \
               "                     void *ud, const dopus_tb_ops *tb)"
        self.assertIn("tb->force", body(MT, head))

    def test_holder_syncs_while_opus_hidden(self):
        """S92d-PENS-HIDE-FIRST: Reveal hands Opus the pens Hide freed; the holder must take 4-15 between the two."""
        head = "int dopus_theme_send(const gtheme *th, long (*send)(const char *port, const char *line, char *result, int cap, void *ud),\n" \
               "                     void *ud, const dopus_tb_ops *tb)"
        b = body(MT, head)
        hide, hook, reveal = b.index('"command wait Hide"'), b.index("tb->hidden(th)"), b.index('"command wait Reveal"')
        self.assertLess(hide, hook)
        self.assertLess(hook, reveal)
        h = body(DESK, "static void dk_dopus_hidden(const gtheme *th)")
        self.assertLess(h.index("ipd_resync()"), h.index("dk_live_pens("), "the holder owns the pens before the live writes")
        self.assertIn("tb.hidden = dk_dopus_hidden", DESK)


class PensBeforeLister(unittest.TestCase):
    """S92e PENS-BEFORE-LISTER: the holder syncs on an open Workbench before LoadWB (DOpus LoadDB) runs."""
    FLAT = (PATINA_SRC / "patina" / "flat.c").read_text()
    DOS = (PATINA_SRC / "dist" / "addons" / "patina" / "install.dos").read_text()
    UNINST = (PATINA_SRC / "dist" / "addons" / "patina" / "uninstall-body.dos").read_text()

    def test_pens_form_opens_the_workbench_then_syncs(self):
        k = self.FLAT.index("if (is_pens(args)) {")
        b = self.FLAT[k:self.FLAT.index("return 0;", k)]
        self.assertLess(b.index("OpenWorkBench()"), b.index("ipd_resync()"))
        self.assertLess(k, self.FLAT.index("if (is_boot(args)"), "PENS must return before the resident start")

    def test_patina_install_appends_the_block_with_the_rig_text(self):
        import re
        sys.path.insert(0, str(ROOT / "tools" / "rig"))
        import rig
        k = self.DOS.index('Echo >>S:User-Startup ";BEGIN UP-Term Patina-Pens"')
        self.assertIn("unstartup.sh Patina-Pens", self.UNINST)
        body = re.findall(r'(?m)^  Echo >>S:User-Startup "(.*)"$', self.DOS[k - 40:self.DOS.index(";END UP-Term Patina-Pens", k) + 40])
        self.assertEqual("\n".join(body) + "\n", rig.KIT_PENS_BLOCK_TEXT)
        once = rig.user_startup_with_kit_pens_block(b";BEGIN UP-Term assign\n;END UP-Term assign")
        self.assertTrue(once.endswith(rig.KIT_PENS_BLOCK_TEXT.encode()))
        self.assertEqual(rig.user_startup_with_kit_pens_block(once), once)


if __name__ == "__main__":
    unittest.main()
