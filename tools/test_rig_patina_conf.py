"""tools/rig/patina_menu_rig.py writes each key to the store that owns it.

Since 5270f4ba Patina reads ENV:Patina/prefs before ENV:up-term/up-term, so a case that Echoes one of the
product table's keys (am_keys[] in config/amconf_keys.c) into the up-term file is ignored and the menu stays text.
Static guard: no line of the rig that names X9_CONF names an am_keys key. Behaviour: x9_conf() sends Patina keys to
ENV:Patina/prefs, the window manager's own (AM_OWN_WM) to ENV:Winner/prefs and the rest to ENV:up-term/up-term. Usage: test_rig_patina_conf.py [rig-source-to-scan]
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools' / 'rig'))
import patina_menu_rig as r

src = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'tools' / 'rig' / 'patina_menu_rig.py'
keys = r.am_key_names()
# the parser must find every SD_PATINA row of the settings table: count the rows independently (one store tag per
# row) instead of pinning a number, so a new Patina key does not break the guard
rows = r.AM_KEYS_C.read_text().count('SD_PATINA,')
assert len(keys) == rows and {'menu-style', 'patina-gui-theme', 'menu-in-terminal'} <= keys, (rows, keys)
bad = [n + 1 for n, l in enumerate(src.read_text().splitlines()) if 'X9_CONF' in l and any(re.search(r'["\s]%s\s*=' % re.escape(k), l) for k in keys)]
assert not bad, '%s writes an am_keys key to the up-term file at lines %s' % (src.name, bad)

# a case that expects the drawn menu must write menu-in-terminal = graphical (x9_drawn does); a bare x9_conf( call
# leaves the default text and Super+Space over the rig's terminal opens patina-menu
bare = [n + 1 for n, l in enumerate(src.read_text().splitlines()) if re.search(r'\bx9_conf\(', l) and not l.startswith('def ') and 'menu-in-terminal' not in l and 'DRAWN' not in l and 'TEXT' not in l]
assert not bare, '%s: drawn-menu cases call x9_conf without menu-in-terminal = graphical at lines %s' % (src.name, bare)

# x9_open_menu waits for the text menu's Filter line: a case that sets the drawn menu (x9_drawn) and opens the menu with it
# never sees the menu (ledger 2070: app_index 17/30 and app_categories, since cb8f3b68 made them drawn)
cases = re.split(r'\n(?=def )', src.read_text())
mixed = [b.split('(')[0][4:] for b in cases if b.startswith('def ') and 'x9_drawn(' in b and 'x9_open_menu()' in b]
assert not mixed, '%s: cases set the drawn menu but wait for the text menu: %s' % (src.name, mixed)

calls = []
r.c.run = lambda cmd, *a, **k: calls.append(cmd) or (0, '')
r.x9_conf('menu-style = text', 'fg = E0E0A0', 'patina-gui-theme = nord')
am = [x for x in calls if r.X9_AMCONF in x]
up = [x for x in calls if r.X9_CONF in x]
assert any('menu-style = text' in x for x in am) and any('patina-gui-theme = nord' in x for x in am), calls
assert not any('fg = ' in x for x in am) and any('fg = E0E0A0' in x for x in up), calls
assert not any('menu-style' in x or 'gui-theme' in x for x in up), calls
calls.clear()
r.x9_conf('tile-gap = 4', 'menu-style = text')
assert any('tile-gap = 4' in x and r.X9_WMCONF in x for x in calls), calls
assert not any('tile-gap' in x and (r.X9_AMCONF in x or r.X9_CONF in x) for x in calls), calls
assert not any('menu-style' in x and r.X9_WMCONF in x for x in calls), calls
print('rig patina conf: ok')
