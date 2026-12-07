#!/usr/bin/env python3
"""dist/S/safe-off names only commands the kit installs (plan 2026-10-29-patina-p4-capture-notify-power.md R4.12).
Every command word in the script is an AmigaDOS script keyword or a program an install.dos copies to UP-Term:bin or C:
(Reboot; amnotify, which the up-patina add-on installs since the Patina split a60c6561, as it does the System menu that
runs safe-off); the script itself ships in the base kit's S drawer and is copied to UP-Term:S."""
import pathlib, re, unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]
KEYWORDS = {"if", "else", "endif"}
SCRIPT = (ROOT / "dist/S/safe-off").read_text()
DOS = (ROOT / "dist/install.dos").read_text()
PARTS = (ROOT / "dist/parts.txt").read_text()
# up-patina's drawer is in the pinned Patina source (patina split S9)
PATINA_SRC = ROOT / "build/patina" / dict(l.split(None, 1) for l in (ROOT / "tools/patina.rev").read_text().splitlines() if l.strip() and not l.startswith("#"))["commit"].strip() / "src"
ADDON_DOS = (PATINA_SRC / "dist/addons/patina/install.dos").read_text()


def words():
    out = []
    for line in SCRIPT.splitlines():
        line = line.strip()
        if line and not line.startswith(";"):
            out.append(line.split()[0])
    return out


class SafeOff(unittest.TestCase):
    def test_only_installed_commands(self):
        copy = [l for l in map(str.strip, (DOS + ADDON_DOS).splitlines())
                if l.startswith("Copy") and any(d in l for d in ("UP-Term:bin", "UPTREAL:bin", "C:"))]
        installed = {"reboot", "amnotify"}
        for w in words():
            w = w.split("/")[-1] if w.lower() == "up-term:bin/amnotify" else w
            if w.lower() in KEYWORDS:
                continue
            self.assertIn(w.lower(), installed, w)
            self.assertTrue(any(re.search(r"\b%s\b" % re.escape(w), l, re.I) for l in copy), "install.dos copies %s" % w)

    def test_amnotify_by_full_path(self):
        # an Execute from the menu has no UP-Term:bin on its path: a bare amnotify would not be found
        for line in SCRIPT.splitlines():
            if "amnotify" in line and not line.strip().startswith(";"):
                self.assertTrue(line.strip().startswith("UP-Term:bin/amnotify"), line)
        self.assertRegex(ADDON_DOS, r"(?m)^Copy Patina .*\bamnotify\b.* UPTREAL:bin\b")

    def test_menu_row_and_key(self):
        km = (ROOT / "dist/keymap").read_text()
        self.assertRegex(km, r"(?m)^system\.safeoff\s*=\s*Safe to switch off\s*\|\s*detach:Execute UP-Term:S/safe-off$")
        self.assertRegex(km, r"(?m)^super\+esc\s*=\s*menu:system\b")
        self.assertRegex((ROOT / "dist/menu-icons").read_text(), r"(?m)^system\.safeoff\s*=")

    def test_uninstall_takes_amnotify_and_the_s_drawer_with_the_kit_drawer(self):
        # both live inside UP-Term: (bin, S); Uninstall deletes that whole drawer and nothing is copied outside it
        un = (ROOT / "dist/Uninstall").read_text()
        self.assertIn('Delete >NIL: "$updest" ALL QUIET', un)
        for l in (DOS + ADDON_DOS).splitlines():
            if "amnotify" in l or "safe-off" in l:
                self.assertNotRegex(l, r"\b(C|SYS|S):\S*", l)

    def test_uses_dry_run_and_both_outcomes(self):
        self.assertIn("Reboot DRYRUN", SCRIPT)
        self.assertIn("Safe to switch off", SCRIPT)
        self.assertIn("Not all disks answered", SCRIPT)
        self.assertIn("BODYFILE T:safeoff.txt", SCRIPT)

    def test_script_is_shipped_and_installed(self):
        self.assertIn("Files/S", PARTS)
        self.assertIn("UP-Term:S", DOS)


if __name__ == "__main__":
    unittest.main()
