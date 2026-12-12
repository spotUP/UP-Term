#!/usr/bin/env python3
"""test_patina_theme_save_rig_roles.py -- the Workbench pen check of patina_theme_save_rig expects the colours
desk_palette writes (S84), not the raw theme hex: the stock pen order (Patina 5fe3cea), vantablack fg ffffff -> bebebe, and its
pen 1 000000, not the role's 222222, because pen 1 stays below the face.

  python3 -I tests/test_patina_theme_save_rig_roles.py     (builds the host desk_expect with cc; exit 1 on failure)"""
import pathlib, sys, types

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'tools' / 'rig'))
for name in ('ami', 'condev_rig', 'stage_rig', 'patina_window_rig', 'upkg_rig',
             'patina_gui_rig', 'patina_tile_rig', 'patina_rig'):
    sys.modules.setdefault(name, types.ModuleType(name))
import patina_theme_save_rig as t

bad = []
v, s = t.theme_roles('vantablack'), t.theme_roles('starship')
if v != ['000000', '000000', 'bebebe', '8d8d8d']:
    bad.append('vantablack roles %s' % v)
if s != ['1c1c1e', '0e0e10', 'f5f5f7', 'ff9f0a']:
    bad.append('starship roles %s' % s)
# PFP-19: a pen apply is the SetRGB32 fallback (PATINA_WBPENS) or the native Palette path (DT_PALETTE, bit 0 of PATINA_DESKMASK)
for wb, mask, want in (('0', '15', True), ('0', '1', True), ('1', None, True), ('0', '14', False), (None, None, False)):
    if t.pens_applied(wb, mask) != want:
        bad.append('pens_applied(%r, %r) != %r' % (wb, mask, want))
for b in bad:
    print('[FAIL] ' + b)
print('[FAIL]' if bad else '[OK] theme_roles match the colours desk_palette writes')
sys.exit(1 if bad else 0)
