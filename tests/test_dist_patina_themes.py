#!/usr/bin/env python3
"""The up-patina kit carries every Patina theme the repo defines: its install.dos copies the kit's Files/patina-themes to
UP-Term:Patina/Themes (UPTREAL:), so the dist-patina recipe must fill that drawer from dist/patina-themes (dist-base once
did not, and Style > Patina theme listed only the built-in tokyo-night). The themes left the base kit with the Patina
split (a60c6561): they ship in the up-patina add-on, dist/addons/patina."""
import pathlib, re, unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
ADDON = ROOT / 'dist' / 'addons' / 'patina'


class PatinaThemes(unittest.TestCase):
    def test_the_repo_defines_more_than_one_theme(self):
        self.assertGreater(len(list((ROOT / 'dist' / 'patina-themes').glob('*.theme'))), 1)

    def test_dist_base_fills_the_drawer_install_dos_copies_from(self):
        dos = (ADDON / 'install.dos').read_text(encoding='latin-1')
        m = re.search(r'^Copy (\S+) UPTREAL:Patina/Themes ', dos, re.M)
        self.assertTrue(m, 'install.dos no longer copies the Patina themes')
        mk = (ROOT / 'Makefile').read_text(encoding='latin-1')
        recipe = mk[mk.index('\ndist-patina:'):]
        recipe = recipe[:recipe.index('\n\n')]
        self.assertRegex(recipe, r'cp -R dist/patina-themes \$\(KIT_patina\)/Files/%s\b' % re.escape(m.group(1)))

    def test_parts_txt_claims_the_themes_drawer_so_dist_does_not_stop(self):
        # kitsize and mkmanifest stop `make dist` on a kit file no line of dist/parts.txt claims
        claimed = {l.split()[1] for l in (ADDON / 'parts.txt').read_text(encoding='latin-1').splitlines()
                   if l.strip() and not l.startswith('#') and len(l.split()) > 1}
        self.assertIn('Files/patina-themes', claimed)


if __name__ == '__main__':
    unittest.main()
