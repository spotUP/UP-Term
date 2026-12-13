#!/usr/bin/env python3
"""Rig case for the Patina theme editor, plan row TE-9.1 (reachability): patina-gui > Settings > Theme Editor >
open tokyo-night, Save As te-test, Apply it, set a swatch to #ff8800 (the editor autosaves), Apply again, then assert
the saved file, both prefs files, the gt_dos_edit_applies sentinel and the measured title bar pixels. One [OK]/[FAIL] line per assert, each verdict appended to
the log as it completes; exit 1 on any FAIL.  Run: UPTERM_RIG=<n> python3 tools/rig/patina_theme_editor_rig.py --case te91"""
import argparse, collections, os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ami
import condev_rig as c
import patina_gui_rig as g
import keymap_rig

CASES = {}
FAILS = []
LOG = os.environ.get('TE_LOG', '')
FILE = 'ENVARC:Patina/themes/te-test.theme'
PREFS = ('ENV:Patina/prefs', 'ENVARC:Patina/prefs')
SENTINEL = 'PATINA_EDIT_APPLIES'
SWATCH = 'background'
PEN_BUDGET_INDEX = 3
TE_LAST_INDEX = 17     # Screens, the last Theme Editor child when no Pen Share row shows
OPEN_OTHER_INDEX = 5
SAVE_AS_INDEX = 6
APPLY_INDEX = 8
SWATCHES_INDEX = 9
CUSTOM_INDEX = 19       # swatch picker (Patina menu_tree.c choice_rows): Red, Green, Blue bars, palette 0-15, Custom...


def case(name):
    def deco(fn):
        CASES[name] = fn
        return fn
    return deco


def say(ok, text):
    line = '[%s] %s' % ('OK' if ok else 'FAIL', text)
    print(line, flush=True)
    if LOG:
        with open(LOG, 'a') as f:
            f.write(line + '\n')
    if not ok:
        FAILS.append(text)
    return ok


def getenv(name):
    rc, out = c.run('GetEnv ' + name)
    return out.strip() if rc == 0 else None


def type_text(text):
    with ami._conn() as conn:
        ami._type(conn, text.encode('latin-1'))


def level():
    rows = g.rows_now()
    print('  rows: %s' % rows, flush=True)
    return rows


def walk(label):
    rows = g.rows_now()
    ok = g.walk_to(label, rows)
    print('  walk %-22s %s (rows were %s)' % (label, ok, rows), flush=True)
    return ok


def prompt_set(text, back=40, raw=False):
    """Return on the focused row opened a prompt: wipe the prefilled text, type `text`, Return (0x44)."""
    for _ in range(back):
        ami.key(0x41)
    if raw:                                 # ami._type drops '-' at this prompt: raw keys, '-' from the rig's keymap
        minus = keymap_rig.symbol_raw('minus')[0] or 0x0B     # Swedish 0x0B is '+': it saved te+test.theme
        for ch in text:
            ami.key(minus if ch == '-' else g.RAW_KEYS[ch])
            time.sleep(.3)
    else:
        type_text(text)
    ami.key(g.RETURN)
    time.sleep(2)


def title_bar_colour(shot):
    """Modal RGB of the active Patina window's title strip, measured from a screen grab: (rgb, box, count)."""
    s, w = g.where(g.TITLE)
    if not w:
        return (0, 0, 0), None, 0
    left, top, ww, hh = g.box_of(s, w)
    # only the band's top row: below it the strip is window content in the text pen
    _, _, rows = ami.grab((left, top, ww, 1))
    cnt = collections.Counter()
    for r in rows:
        for x in range(0, len(r) - 2, 3):
            cnt[tuple(r[x:x + 3])] += 1
    rgb, n = cnt.most_common(1)[0]
    return rgb, (left, top, ww, 1), n


def back():
    """One level up (Escape) and wait for the row sentinel to be republished."""
    ami.key(g.ESC)
    time.sleep(1.5)


def shot(name):
    """A screenshot to the scratch dir and ~/Desktop/upterm-shots (pixel checks read the grab, not the file)."""
    try:
        w, h, rows = ami.grab()
        path = os.path.join(os.environ.get('TE_SHOTS', '.'), name + '.png')
        ami.png(path, w, h, rows)
        d = os.path.expanduser('~/Desktop/upterm-shots')
        os.makedirs(d, exist_ok=True)
        import shutil
        shutil.copy(path, d)
    except Exception as e:
        print('  shot %s failed: %s' % (name, e), flush=True)


def walk_path(*labels):
    for lab in labels:
        if not walk(lab):
            say(False, 'step: row "%s" not reachable' % lab)
            return False
        time.sleep(1)
    return True


def enter_te():
    """Menu closed and reopened at Settings > Theme Editor, Advanced mode; True when the level is shown."""
    for _ in range(3):
        g.close_menu()
        time.sleep(1)
        g.open_menu()
        time.sleep(3)
        if not g.rows_now(8):
            continue
        if walk('Settings') and (time.sleep(1) or level()) and walk('Theme Editor'):
            time.sleep(1)
            rows = level()
            if rows and rows[0].startswith('Mode: Simple'):
                g.walk_to('Mode', rows)
                time.sleep(2)
                level()
            return True
    return say(False, 'step: menu path Settings > Theme Editor not reachable')


def goto(index, what, te=True):
    """Return on child `index` of the Theme Editor level. ENV:PATINA_ROWS is capped at 256 bytes (gui.c sentinel_rows),
    so the late rows (Presets and Files and the rest) cannot be found by label: Up to the top, `index` Downs, checked
    against PATINA_SEL. Child order (Patina gthemes_core.c, the editor autosaves since S87 so there is no Save row):
    Mode, Base Theme, Contrast, Pen Budget, Edit Current Theme, Open Other Theme..., Save As..., Revert,
    Apply to Desktop, Swatches, Groups, Elements, Type, Shape, States, Desktop, Presets and Files, Screens.
    Pen Share rows (gthemes_core.c er_build, TE-8.3) come and go after Pen Budget: shown only for the groups that share
    a pen on a shallow screen, so an opened theme (tokyo-night on 4 colours) shifts every later child. `te`: count them
    from the last row's PATINA_SEL and step past them; te=False for a level without them (the swatch picker)."""
    if te and index > PEN_BUDGET_INDEX:
        for _ in range(45):                 # 18 fixed children + at most one Pen Share row per group; set_sel clamps
            ami.key(g.DOWN)
            time.sleep(.15)
        time.sleep(1)
        last = getenv('PATINA_SEL')
        shares = int(last) - TE_LAST_INDEX if last and last.strip().isdigit() else 0
        if shares:
            print('  goto %s: %d Pen Share rows (last child %s)' % (what, shares, last), flush=True)
        index += max(shares, 0)
    for _ in range(45):
        ami.key(g.UP)
        time.sleep(.15)
    for _ in range(index):
        ami.key(g.DOWN)
        time.sleep(.3)
    sel = getenv('PATINA_SEL')
    print('  goto %s: child %d, PATINA_SEL=%s' % (what, index, sel), flush=True)
    c.run('Delete >NIL: ENV:PATINA_ROWS QUIET')
    ami.key(g.RETURN)
    time.sleep(2)


THEME_DIRS = ('Flat:Themes', 'UP-Term:Patina/Themes', 'ENVARC:Patina/themes')   # Patina gthemes_core.c gt_scan


def theme_row(name):
    """The row of `name` in Open Other's pick list: gt_scan's names (*.theme of THEME_DIRS), one per name, sorted
    without case (gt_list_add). None when the rig has no such theme."""
    seen = {}
    for d in THEME_DIRS:
        rc, out = c.run('List %s PAT=#?.theme LFORMAT %%N' % d)   # QUIET would suppress the LFORMAT lines; a missing drawer prints an error, no .theme name
        for f in out.split():
            if f.lower().endswith('.theme'):
                seen.setdefault(f[:-6].lower(), f[:-6])
    names = sorted(seen, key=str.lower)
    print('  pick list (%d): %s' % (len(names), ' '.join(names)), flush=True)
    return names.index(name.lower()) if name.lower() in seen else None


def pick(row):
    """Open Other's pick list (patina-gui M_PICK) ignores typed letters: cursor to the top, `row` Downs, Return."""
    for _ in range(66):                     # GT_MAX 64 rows; pick_sel clamps at the top
        ami.key(g.UP)
        time.sleep(.1)
    for _ in range(row):
        ami.key(g.DOWN)
        time.sleep(.3)
    ami.key(g.RETURN)
    time.sleep(2)


@case("te91")
def case_te91(args):
    c.run('Delete >NIL: ' + FILE + ' QUIET')
    row = theme_row('tokyo-night')
    if row is None:
        return say(False, 'step: no tokyo-night.theme in %s' % ', '.join(THEME_DIRS))
    if not enter_te():
        return False
    # Open Other and Save As in one drawn-menu session: reopening by hotkey can land in the text menu
    goto(OPEN_OTHER_INDEX, 'Open Other Theme...')
    pick(row)
    goto(SAVE_AS_INDEX, 'Save As...')           # refused ("no theme is open") unless Open Other opened the editor
    prompt_set('te-test', raw=True)
    print('  ' + c.run('List ' + FILE)[1].strip().replace('\n', ' ; '), flush=True)
    say(ami.read_file(FILE) is not None, '0: Save As te-test wrote %s' % FILE)
    if not enter_te():
        return False
    goto(APPLY_INDEX, 'Apply to Desktop')
    time.sleep(4)
    args.before = getenv(SENTINEL)
    print('  sentinel before: %s' % args.before, flush=True)
    if not enter_te():
        return False
    goto(SWATCHES_INDEX, 'Swatches')
    time.sleep(1)
    rows = level()
    if not g.walk_to(SWATCH, rows):
        return say(False, 'step: swatch row "%s" not reachable' % SWATCH)
    time.sleep(1)
    level()
    goto(CUSTOM_INDEX, 'Custom...', te=False)           # PATINA_ROWS (256 bytes) cuts the picker before Custom...: go by index
    prompt_set('ff8800')
    time.sleep(2)
    level()
    if not enter_te():                          # the autosave applied the current theme; Apply publishes the sentinel
        return False
    goto(APPLY_INDEX, 'Apply to Desktop')
    time.sleep(5)
    shot('te91-after-save')
    return True


def finish(args):
    # asserts that need the saved file
    data = ami.read_file(FILE)
    text = data.decode('latin-1') if data else ''
    say('background = #ff8800' in text.replace('"', '') and 'patina-theme = 2' in text,
        '1: %s holds background = #ff8800 and patina-theme = 2 (file %s, %d bytes)' % (FILE, 'present' if data else 'MISSING', len(text)))
    for p in PREFS:
        d = ami.read_file(p)
        t = d.decode('latin-1') if d else ''
        say('te-test' in t, '2: %s names te-test (%s)' % (p, t.strip().replace('\n', ' ; ')[:120] if d else 'MISSING'))
    after = getenv(SENTINEL)
    try:
        up = int(after) - int(args.before)
    except (TypeError, ValueError):
        up = None
    say(up == 1, '3: sentinel %s went up by exactly 1 across the autosaved edit (before=%s after=%s)' % (SENTINEL, args.before, after))
    # Patina draws the active title band in the ACCENT role pen (render/desk_core.c FILLPEN and pen_outline,
    # render/flat_core.c flat_title_decide), never the surface; and a background edit is reset-bound (gte_close asks
    # for a Workbench reset), so the band shows the theme's accent, not #ff8800
    m = re.search(r'^\s*accent\s*=\s*"?#([0-9a-fA-F]{6})', text, re.M)
    want = tuple(int(m.group(1)[i:i + 2], 16) for i in (0, 2, 4)) if m else None
    rgb, box, n = title_bar_colour(None)
    say(want is not None and rgb == want, '4: active title band modal pixel #%02x%02x%02x (%d px in strip %s), want theme accent %s' %
        (rgb[0], rgb[1], rgb[2], n, box, ('#' + m.group(1)) if m else 'MISSING from ' + FILE))

def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument('--case', default='te91')
    ap.add_argument('--rig', type=int, default=0)
    args = ap.parse_args(argv)
    if args.rig:
        os.environ['UPTERM_RIG'] = str(args.rig)
    args.before = None
    CASES[args.case](args)
    finish(args)
    return 1 if FAILS else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
