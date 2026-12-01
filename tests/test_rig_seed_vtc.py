#!/usr/bin/env python3
"""rig.seed_rig_vtc: a rig N>1 drawer that already exists (made by a kit install before setup) still gets
rig 1's files it lacks (VTC:etc, the boot's ETC: assign) and keeps what it holds."""
import pathlib, sys, tempfile, unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/rig"))
import rig

class SeedVtc(unittest.TestCase):
    def test_partial_drawer_is_filled_not_replaced(self):
        d = pathlib.Path(tempfile.mkdtemp())
        src, dst = d / "src", d / "dst"
        (src / "etc").mkdir(parents=True)
        (src / "etc/hosts").write_text("src")
        (src / "vsh").write_text("rig1")
        (dst / "kit-orig").mkdir(parents=True)
        (dst / "vsh").write_text("mine")
        rig.seed_rig_vtc(src, dst)
        self.assertEqual((dst / "etc/hosts").read_text(), "src")
        self.assertEqual((dst / "vsh").read_text(), "mine")
        self.assertTrue((dst / "kit-orig").is_dir())

    def test_missing_drawer_is_copied(self):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "src/etc").mkdir(parents=True)
        rig.seed_rig_vtc(d / "src", d / "dst")
        self.assertTrue((d / "dst/etc").is_dir())

    def test_missing_source_is_skipped_not_a_crash(self):
        """no build/rig (rig 1 never ran in this checkout): rig N>1 setup must not crash; stage_rig_vtc fills the drawer"""
        d = pathlib.Path(tempfile.mkdtemp())
        rig.seed_rig_vtc(d / "no-such-rig1/vtc", d / "dst")
        self.assertFalse((d / "dst").exists())
        (d / "dst").mkdir()
        rig.seed_rig_vtc(d / "no-such-rig1/vtc", d / "dst")

class StageThemes(unittest.TestCase):
    def test_setup_path_stages_every_patina_theme_into_the_drawer(self):
        """stage_rig_vtc (setup's call) fills VTC:patina-themes with every pinned Patina dist/patina-themes file, without `install`"""
        vtc = pathlib.Path(tempfile.mkdtemp())
        (vtc / rig.paths.UPTERM_DRAWER / "bin").mkdir(parents=True)
        (vtc / rig.paths.UPTERM_DRAWER / "bin/vsh").write_text("x")   # skip stage_upterm: it needs the built vsh
        rig.stage_rig_vtc(vtc)
        want = sorted(p.name for p in (rig.paths.PATINA_PIN / "src/dist/patina-themes").glob("*.theme"))   # Patina's (S9)
        self.assertGreater(len(want), 1)
        self.assertEqual(sorted(p.name for p in (vtc / "patina-themes").glob("*.theme")), want)

class StageEtc(unittest.TestCase):
    def test_setup_path_makes_vtc_etc_with_the_termcap(self):
        """stage_rig_vtc alone (rig 1 setup, no hand-made etc) gives VTC:etc for the ETC: assign and /etc/termcap"""
        vtc = pathlib.Path(tempfile.mkdtemp())
        (vtc / rig.paths.UPTERM_DRAWER / "bin").mkdir(parents=True)
        (vtc / rig.paths.UPTERM_DRAWER / "bin/vsh").write_text("x")
        rig.stage_rig_vtc(vtc)
        self.assertTrue((vtc / "etc").is_dir())
        self.assertEqual((vtc / "etc/termcap").read_bytes(), (ROOT / "terminfo/vtcon.termcap").read_bytes())

    def test_an_existing_termcap_is_kept(self):
        vtc = pathlib.Path(tempfile.mkdtemp())
        (vtc / rig.paths.UPTERM_DRAWER / "bin").mkdir(parents=True)
        (vtc / rig.paths.UPTERM_DRAWER / "bin/vsh").write_text("x")
        (vtc / "etc").mkdir()
        (vtc / "etc/termcap").write_text("mine")
        rig.stage_rig_vtc(vtc)
        self.assertEqual((vtc / "etc/termcap").read_text(), "mine")

class StageIcat(unittest.TestCase):
    def test_setup_path_stages_icat_in_vtc_and_the_drawer_bin(self):
        """ICAT-STACK: a fresh rig had no icat; stage_rig_vtc copies build/amiga/icat to VTC:icat and Apps/bin/icat"""
        from unittest import mock
        root = pathlib.Path(tempfile.mkdtemp())
        (root / "terminfo").mkdir()
        (root / "terminfo/vtcon.termcap").write_text("t")
        (root / "build/amiga").mkdir(parents=True)
        (root / "build/amiga/icat").write_bytes(b"icat-binary")
        vtc = pathlib.Path(tempfile.mkdtemp())
        (vtc / rig.paths.UPTERM_DRAWER / "bin").mkdir(parents=True)
        (vtc / rig.paths.UPTERM_DRAWER / "bin/vsh").write_text("x")
        with mock.patch.object(rig, "ROOT", root):
            rig.stage_rig_vtc(vtc)
        self.assertEqual((vtc / "icat").read_bytes(), b"icat-binary")
        self.assertEqual((vtc / rig.paths.UPTERM_DRAWER / "bin/icat").read_bytes(), b"icat-binary")

    def test_icat_stack_and_cookie_agree(self):
        """vtcon rule 6: icat's __stack and its $STACK cookie name the same size, so launchers that honour the
        cookie give icat the stack it was built for"""
        import re
        src = (ROOT / "pic/icat.c").read_text()
        stack = re.search(r"long __stack = (\d+);", src)
        cookie = re.search(r'"\$STACK: (\d+)"', src)
        self.assertTrue(stack and cookie)
        self.assertEqual(stack.group(1), cookie.group(1))

if __name__ == "__main__":
    unittest.main()
