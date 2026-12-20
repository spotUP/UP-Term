#!/usr/bin/env python3
"""test_patina_gui_rig_close_menu.py -- close_menu() sends Escape only while the menu window is open.

  python3 -I tests/test_patina_gui_rig_close_menu.py

s66: a blind Escape answered the theme-pick confirm requester with Revert. With no menu window close_menu() must send
no key; with one it sends Escape until it is gone. Exit 1 on failure."""
import pathlib, sys, time, types

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'tools' / 'rig'))
for name in ('paths', 'ami', 'condev_rig', 'stage_rig', 'patina_window_rig', 'upkg_rig'):
    sys.modules.setdefault(name, types.ModuleType(name))
import patina_gui_rig as g

state = {'open': False, 'keys': []}
g.ami.key = lambda code, qual=0: (state['keys'].append(code), state.update(open=False))
g.where = lambda title: (None, {'title': title}) if state['open'] else (None, None)
time.sleep = lambda s: None

if not g.close_menu() or state['keys']:
    sys.exit('FAIL: close_menu() with no menu sent keys %s' % state['keys'])
state['open'] = True
if not g.close_menu() or state['keys'] != [g.ESC]:
    sys.exit('FAIL: close_menu() with the menu open sent %s' % state['keys'])
print('OK close_menu() sends Escape only while the menu is open')
