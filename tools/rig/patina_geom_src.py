"""Sources of the host tool tools/rig/patina_geom.c: one list for the gui rig (patina_gui_rig.py) and its host
test (tests/test_patina_geom_term.py), so a new link dependency of the menu code is added in one place."""
import pathlib
_ROOT = pathlib.Path(__file__).resolve().parents[2]
# The menu code is Patina's (patina split S9): read from the pinned Patina source the patina-src target extracts
_PIN = 'build/patina/' + [l.split()[1] for l in (_ROOT / 'tools/patina.rev').read_text().splitlines() if l.startswith('commit')][0]
PATINA_SRC, PATINA_MOVED = _PIN + '/src', _PIN + '/moved'
GEOM_SRC = ['tools/rig/patina_geom.c', PATINA_SRC + '/patina/menu_geom.c', PATINA_SRC + '/patina/menu_core.c', PATINA_SRC + '/patina/menu_tree.c',
            PATINA_SRC + '/patina/menu_icon.c', 'config/keymap.c', 'config/upconf_rows.c', 'render/emoji.c',
            'prefs/settings_def.c', 'prefs/prefs_core.c', 'config/upconf.c', 'handler/kcmode.c', 'handler/slash.c',
            'config/amconf_keys.c', 'config/win_core.c',
            PATINA_MOVED + '/render/gthemes_core.c']
