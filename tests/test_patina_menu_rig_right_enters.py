#!/usr/bin/env python3
"""test_patina_menu_rig_right_enters.py -- r_right_enters leaves the text menu without a stray Esc in the vsh host.

  python3 -I tests/test_patina_menu_rig_right_enters.py

Rig 4 2026-12-18: right_enters reported km-hits -4. The case is 2 levels deep (Style > Terminal, no filter), so 3 Esc
close the menu; x9_leave sent 4, and the 4th reached the vsh host. Its line editor takes Esc as a Meta prefix
(handler/lineedit.c le_key), which ate the "C" of tabstate's "C:UPTerm state": no counter file, km-hits read 0. Fake
rig: a text menu with a depth, Esc closes one level while it shows, else arms the host's Meta prefix, and the counter
read returns 0 while that prefix is armed. Exit 1 on failure."""
import pathlib, sys, types

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'tools' / 'rig'))
import patina_menu_rig as m

st = {'depth': 0, 'meta': False}


def key(code, qual=0):
    if code != m.RAW['esc']:
        return
    if st['depth']:
        st['depth'] -= 1                       # Terminal -> Style -> root -> closed
    else:
        st['meta'] = True                      # lands in the vsh host's line editor


def km_hits():
    eaten, st['meta'] = st['meta'], False      # the Meta prefix eats the first typed character
    return 0 if eaten else 4


def open_menu():
    st['depth'] = 3                            # after x9_level('Style', 'right') and Right on Terminal: 2 levels deep
    return True


m.ensure_terminal = lambda: None
m.x9_open_menu = open_menu
m.x9_level = lambda label, key='return': ''
m.km_hits = km_hits
m.text_menu_windows = lambda windows=None: [{'addr': 1}] if st['depth'] else []
m.ami.key = key
m.ami.click_px = lambda x, y: None
m.c.run = lambda cmd: (5, '')
m.time.sleep = lambda s: None
rows = iter([['Patina theme', 'Terminal', 'Font'], ['Theme', 'Font', 'Background']])
sys.modules['patina_gui_rig'] = types.SimpleNamespace(rows_now=lambda: next(rows))

ok, detail = m.r_right_enters()
if not ok:
    sys.exit('FAIL: r_right_enters on a clean fake: ' + detail)
if st['depth'] or st['meta']:
    sys.exit('FAIL: menu depth %d, stray Esc in the host %s' % (st['depth'], st['meta']))
print('OK r_right_enters closes the text menu with no stray Esc: ' + detail)
