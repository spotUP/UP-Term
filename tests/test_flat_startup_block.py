"""LEGW-W2: the flat look's start entry is a marked block in S:Startup-Sequence (before IPrefs), not in S:User-Startup.
Since PFP-4 the stand-alone Flat package owns it: Flat's install writes the Flat block through patina-flat SSBLOCK ADD
with the absolute install path (assigning Flat: itself) and takes out up-patina 1.2's old Patina-Flat block, Flat's
uninstall strips the Flat block, unstartup.sh still strips an old Patina-Flat block by name (and plainly), and Flat's
kit ships the binary."""
import pathlib, re, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
# Flat's drawer and its kit rule are in the pinned Patina source (patina split S9, PFP-4)
PATINA_SRC = ROOT / "build/patina" / dict(l.split(None, 1) for l in (ROOT / "tools/patina.rev").read_text().splitlines() if l.strip() and not l.startswith("#"))["commit"].strip() / "src"
ADDON = PATINA_SRC / "dist/addons/flat"
DOS = (ADDON / "install.dos").read_text()
BLOCK = [";BEGIN UP-Term Patina-Flat", "If EXISTS Work:UP-Term/bin/patina-flat",
         "  Run >NIL: Work:UP-Term/bin/patina-flat BOOT", "EndIf", ";END UP-Term Patina-Flat"]


def run(script, args, t):
    s = (ROOT / "dist" / script).read_text().replace("S:", "S_").replace("T:", "T_").replace("ENV:", "E_")
    r = subprocess.run(["sh", "-c", s, "x", *args], cwd=t, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return r


class FlatStartupBlock(unittest.TestCase):
    def test_install_writes_no_flat_line_to_user_startup(self):
        # the icon pens block's guard and its one-shot "patina-flat PENS" (S92e) start nothing resident
        self.assertNotRegex(DOS, r'Echo >>S:User-Startup "\s*(Run >NIL: )?\S*patina-flat(\s+BOOT)?"')

    def test_install_inserts_the_block_before_iprefs_with_the_absolute_path(self):
        self.assertIn('Flat:patina-flat SSBLOCK ADD Flat IPrefs "If EXISTS $UPTOPTDEST/patina-flat" '
                      '"  Assign >NIL: Flat: $UPTOPTDEST" "  Run >NIL: Flat:patina-flat BOOT" "EndIf"', DOS)
        self.assertIn("Flat:patina-flat SSBLOCK DEL Patina-Flat S:Startup-Sequence", DOS)  # up-patina 1.2's block

    def test_install_still_strips_the_old_user_startup_block(self):
        # the base install keeps stripping it (an old kit's copy), whether or not the add-on is installed
        self.assertIn('vsh unstartup.sh "Patina-Flat"', (ROOT / "dist/install.dos").read_text())

    def test_kit_ships_the_binary(self):
        self.assertRegex((ADDON / "parts.txt").read_text(), r"(?m)^flat\s+Files/patina-flat$")
        self.assertRegex(DOS, r"(?m)^Copy patina-flat .*Flat: CLONE")

    def test_uninstall_strips_the_block_from_both_files(self):
        u = (ADDON / "uninstall-body.dos").read_text()
        self.assertIn('"$flatdir/patina-flat" SSBLOCK DEL Flat S:Startup-Sequence', u)
        self.assertIn('"$flatdir/patina-flat" SSBLOCK DEL Flat-Pens S:User-Startup', u)

    def test_unstartup_strips_the_block_from_the_sequence_by_name_and_plainly(self):
        keep = "; stock\nEcho keep\n"
        text = keep + "\n".join(BLOCK) + "\nIPrefs\n"
        with tempfile.TemporaryDirectory() as t:
            pathlib.Path(t, "S_Startup-Sequence").write_text(text)
            run("unstartup.sh", ["Patina-Flat", "S_Startup-Sequence"], t)
            self.assertEqual(pathlib.Path(t, "T_Startup-Sequence.up-term").read_text(), keep + "IPrefs\n")
            run("unstartup.sh", ["", "S_Startup-Sequence"], t)
            self.assertEqual(pathlib.Path(t, "T_Startup-Sequence.up-term").read_text(), keep + "IPrefs\n")

    def test_base_uninstall_keeps_flats_blocks_while_up_flat_is_installed(self):
        # PFP-20: the base's plain unstartup.sh call stripped Flat's blocks, so Flat did not start after the reboot
        flat = [";BEGIN UP-Term Flat", "Run >NIL: Flat:patina-flat BOOT", ";END UP-Term Flat",
                ";BEGIN UP-Term Flat-Pens", "Flat:patina-flat PENS", ";END UP-Term Flat-Pens"]
        ours = [";BEGIN UP-Term", "Assign GG: UP-Term:", ";END UP-Term"]
        text = "\n".join(["; stock"] + ours + flat + BLOCK + ["IPrefs"]) + "\n"
        with tempfile.TemporaryDirectory() as t:
            pathlib.Path(t, "S_Startup-Sequence").write_text(text)
            run("unstartup.sh", ["", "S_Startup-Sequence", "Flat"], t)
            self.assertEqual(pathlib.Path(t, "T_Startup-Sequence.up-term").read_text(),
                             "\n".join(["; stock"] + flat + ["IPrefs"]) + "\n")
            run("unstartup.sh", ["", "S_Startup-Sequence"], t)
            self.assertEqual(pathlib.Path(t, "T_Startup-Sequence.up-term").read_text(), "; stock\nIPrefs\n")
        u = (ROOT / "dist/Uninstall").read_text()
        self.assertIn("If EXISTS ENVARC:upkg/upkg-patina\n  Set unkeep Flat\n", u)
        self.assertIn('$unvsh "$unst" "" S:User-Startup "$unkeep"\n', u)
        self.assertIn('$unvsh "$unst" "" S:Startup-Sequence "$unkeep"\n', u)
        self.assertNotIn("If EXISTS ENVARC:upkg/Flat\n  Skip flatdone", u)
        self.assertIn('If NOT "$unkeep" EQ ""\n  Skip flatdone\n', u)


if __name__ == "__main__":
    unittest.main()
