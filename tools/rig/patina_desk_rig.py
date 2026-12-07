#!/usr/bin/env python3
"""Patina native desktop theme rig (plan 2026-10-29-patina-p1a-native-theme.md, RX1 first steps).

Real entry point: the drawn menu (Left Amiga + Space) > Style > Patina theme > Return, the path that runs
gt_dos_select (there is no `desk` ARexx verb or hotkey action yet: R1.12). The steps:
  1. Baseline: ENV:Sys and ENVARC:Sys prefs bytes, Workbench colours 0-3 (T:wbpens).
  2. Master switch off (written explicitly: the key defaults ON): pick a theme. PATINA_DESKS must not rise, no desktop prefs file may change,
     T:patina-revert must not appear.
  3. Master switch on (desktop-theme = on in ENV:Patina/prefs): pick another theme. PATINA_DESKS +1, PATINA_DESKMASK 15;
     the THEMED FIELDS of ENV:Sys palette, wbpattern, pointer, font equal those of the bytes desk_core makes for that theme
     (tools/rig/desk_expect.c, built on the host from the same sources, prints the fields of both files); Workbench colours 0-3 changed; T:patina-revert holds the step-1 bytes of every
     file that existed; ENVARC:Sys unchanged (persist is R1.10).
The stock editors rewrite ENV:Sys files after USE in their own layout (the plan: USE writes ROOT, DRAWER and SCREEN always),
so the files settle first and only the themed fields are compared; byte exactness of desk_core stays with tests/test_desk.c.
A differing field prints its name, the expected value and the got value.

Rig up on AmigaOS 3.2 (owner decision 2026-10-29; 3.1 has no stock Pointer/Wbpattern editors the steps need):
  UPTERM_RIG=<n> tools/rig/rig.py start --max --os 32 --purpose "<session>: desk theme"   (tree build/rig/os-322)
then stage and start this branch's Patina (the 3.2 kit does not auto-start it; on 3.1 too):
  python3 tools/rig/patina_gui_rig.py --setup
Delete ENV:Sys/{palette,wbpattern,font,pointer}.prefs and ENV:Patina/prefs between runs for a clean baseline.
Run: UPTERM_RIG=3 python3 tools/rig/patina_desk_rig.py
FLAT-C9 case (the theme pick reaches the flat_state block of a running patina-flat; no flatwin, no desktop-theme needed):
  make patina-flat build/amiga/Patina; python3 tools/rig/patina_gui_rig.py --setup
  UPTERM_RIG=<n> python3 tools/rig/patina_desk_rig.py --flat
FLAT-ABSENT-AT-BOOT case (the Patina start makes patina-flat resident when a flat switch is on and none runs):
  make patina-flat build/amiga/Patina; python3 tools/rig/patina_gui_rig.py --setup
  UPTERM_RIG=<n> python3 tools/rig/patina_desk_rig.py --flat-ensure
Exit status 1 on any [FAIL]."""
import os, re, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, '..', '..')
sys.path.insert(0, HERE)
import paths
import ami, condev_rig as c
import patina_gui_rig as g
import patina_rig as ar
import patina_theme_save_rig as t
import patina_tile_rig as tile
from patina_geom_src import PATINA_MOVED

SYS_FILES = ['palette', 'wbpattern', 'pointer', 'font']
PREFS = 'ENV:Patina/prefs'
DESK_DATA = os.path.join(ROOT, str(paths.PATINA_PIN), 'src/tests/data/desk')   # Patina's goldens since the split (S9)
THEMES = os.path.join(ROOT, str(paths.PATINA_PIN), 'src/dist/patina-themes')   # Patina's since the split (S9)
failed = 0


def say(ok, what, detail=''):
    global failed
    failed += not ok
    print('%s %s%s' % ('[OK]' if ok else '[FAIL]', what, '' if ok or not detail else ': ' + detail), flush=True)
    return ok


def sysfile(where, name):
    return ami.read_file('%s:Sys/%s.prefs' % (where, name))


def snapshot():
    return {(w, n): sysfile(w, n) for w in ('ENV', 'ENVARC') for n in SYS_FILES}


def wb_colours():
    """(idx -> 'rrggbb') of the Workbench screen colours 0-3 from build/amiga/wbpens on the rig (T:wbpens)."""
    rc, out = c.run('T:wbpens')
    cols = {}
    for l in out.splitlines():
        m = re.match(r'RGB (\d+) ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+)', l.strip())
        if m and int(m.group(1)) < 4:
            cols[int(m.group(1))] = ''.join(x.zfill(2) for x in m.groups()[1:])
    return cols


def wb_depth():
    for l in c.run('T:wbpens')[1].splitlines():
        m = re.match(r'DEPTH (\d+)', l.strip())
        if m:
            return int(m.group(1))
    return 2


def settle(names):
    """The ENV:Sys files of `names` identical on two reads 2 s apart (the editors rewrite them after USE)."""
    last = None
    for _ in range(15):
        cur = {n: sysfile('ENV', n) for n in names}
        if cur == last:
            return cur
        last = cur
        time.sleep(2)
    return last


def editor_version(name):
    """Version number of SYS:Prefs/<name> on the rig (0 when absent)."""
    m = re.search(r'(\d+)\.\d+', c.run('Version SYS:Prefs/%s' % name)[1])
    return int(m.group(1)) if m else 0


def pointer_editor_version():
    """The Pointer write needs 47+."""
    return editor_version('Pointer')


def n_env(name):
    return int(t.env(name) or 0)


def put_prefs(local):
    """Put the prefs file. wasabid's rename into place fails on ENV:Patina/prefs once Patina has saved it (Delete
    works), so the old file is deleted first."""
    c.run('Delete >NIL: %s QUIET' % PREFS)
    ami.put(local, PREFS)


STOCK_PALETTE = os.path.join(DESK_DATA, 'palette-gui-save.prefs')   # DrawInfo pens 0 1 1 2 1 3 1 0 2 1 2 1 2: not the desk pens


def requester_text(r):
    """Every label of the requester window (the windows IPrefs names: "Please close the following windows: ..."), '' when unreadable."""
    try:
        with ami._conn(30) as conn:
            for sc in ami._m().read_ui(conn, every_screen=True):
                for w in sc['windows']:
                    if w['addr'] == r['addr']:
                        return ' / '.join(g['label'] for g in w['gadgets'] if g['kind'] == 'label' and g['label'])
    except Exception as e:   # the text is evidence, never the verdict
        return 'unreadable: %s' % e
    return ''


def ifaces_blocked():
    return [r for r in ami.requesters() if r['task'].strip(' \xab\xbb').lower() == 'iprefs' or r['title'].lower() == 'system request']


def wb_pens():
    """(pens of the Workbench screen's DrawInfo slots 0..11, screen address) from build/amiga/dripens, ('', '') when unreadable."""
    out = c.run('T:dripens Workbench')[1]
    pens = scr = ''
    for l in out.splitlines():
        if l.startswith('pens:'):
            pens = l[5:].strip()
        elif l.startswith('scr:'):
            scr = l[4:].strip()
    return pens, scr


def desk_pen_line(os31=False):
    """The DrawInfo pens the desk palette produces (flat pens when flat-system-look is on). os31: the form IPrefs 40.7 reads (pens31 hunt)."""
    args = [desk_expect_exe(), '-', 'pens', 'flat' if g.flat_prefs_on() else 'desk'] + (['31', str(wb_depth())] if os31 else [])
    return subprocess.check_output(args).decode().split(':', 1)[1].strip()


def probe_state(tag):
    import hashlib
    env = ami.read_file('ENV:Sys/palette.prefs') or b''
    work = ami.read_file('T:patina-desk/palette.prefs') or b''
    wins = []
    try:
        with ami._conn(30) as cc:
            for sc in ami._m().read_ui(cc, every_screen=True):
                for w in sc['windows']:
                    wins.append('%s/%s' % (sc['title'][:20], w['title'][:24]))
    except Exception as e:
        wins = ['err %s' % e]
    print('[PROBE] %s env md5 %s len %d work md5 %s; windows %s' % (tag, hashlib.md5(env).hexdigest()[:8], len(env), hashlib.md5(work).hexdigest()[:8], wins))


def watch_reset(scr0, secs=20):
    """R1.17: poll the Workbench DrawInfo pens every 2 s up to secs; true once they equal the desk pens (IPrefs applied the palette; the
    screen address is not asserted: 3.2 resets in place, the address never changes). Slot 11 is not compared: IPrefs leaves it at the
    live value (1 on the stock palette) while the desk pens say 2; slots 0..10 are the ones desk_palette sets in palette.prefs."""
    want, t0, last = desk_pen_line(editor_version('Palette') < 47), time.time(), ('', '')
    probe_state('+0')
    while time.time() - t0 < secs:
        last = wb_pens()
        print('[INFO] +%d s: pens %s screen %s requesters %s' % (time.time() - t0, last[0], last[1], [ami.describe_requester(r) for r in ifaces_blocked()]))
        if last[0].split() == want.split() if editor_version('Palette') < 47 else last[0].split()[:11] == want.split()[:11]:
            return True, last, want
        time.sleep(2)
    probe_state('+end')
    return False, last, want


def live_pens_differ():
    """R1.17 trigger: with the bar closed, make the live Workbench pens differ from the desk pens (the stock Palette editor USEs a
    palette whose DrawInfo pens are not the desk ones), so the next desk apply must reset the screen. The bar comes back after."""
    if editor_version('Palette') < 47:
        # S56-PALETTE-31-SAFE: STOCK_PALETTE is a 3.2 file (13 pens per list); IPrefs 40.7 applying it overwrites ExecBase. The desk
        # apply writes the 3.1-safe form and resets the screen itself (stock pens differ from the desk pens), so no trigger is needed
        print('[INFO] trigger: SYS:Prefs/Palette < 47, no stock Palette USE (3.2-format file; the stock pens already differ)')
        return
    rc, _ = tile.send('PATINA', 'BAR OFF')
    say(rc == 0 and tile.bar_box() is None, 'trigger: bar closed before the stock palette USE', str(rc))
    ami.put(STOCK_PALETTE, 'T:stockpal.prefs')
    c.run('SYS:Prefs/Palette FROM T:stockpal.prefs USE')
    time.sleep(10)   # IPrefs resets the screen (nothing of ours is on it now)
    c.run('Delete >NIL: ENV:Sys/palette.prefs ENVARC:Sys/palette.prefs QUIET')   # only the live pens matter: keep the baseline clean
    for r in ifaces_blocked():
        print('[INFO] trigger: requester with the bar closed: %s | %s' % (ami.describe_requester(r), requester_text(r)))
    rc, _ = tile.send('PATINA', 'BAR ON')
    say(rc == 0 and tile.bar_box() is not None, 'trigger: bar open again before the desk apply', str(rc))


def pick(up=None, keep=True):
    """Style > Patina theme > a row next to the cursor that is not the current theme > Return. The menu stays open on the pick: close it.
    Returns once Patina finished the apply (t.wait_apply_done), so the Workbench pens read next are the ones the pick set;
    the menu is closed only after that (the apply hides and reopens it: THEME-PICK-MENU-STABLE)."""
    c.run('Delete >NIL: ENV:%s ENV:PATINA_ROWS ENV:PATINA_SEL QUIET' % t.APPLY_DONE)   # stale rows from an earlier run make style_downs() guess
    t.open_menu()
    time.sleep(4)
    if t.menu_state()[0] is None:   # the first hotkey after a Patina start is lost (measured rig 89: the second one opens it)
        print('[INFO] menu did not open on the first hotkey, again')
        t.open_menu()
    st, _ = t.wait_stable(t.OPEN_SECS, what='open menu')
    # the top level differs per rig (3.1: Style is the 4th entry; the 3.2 rig lists Apps, Settings, Style): read where it is
    for _ in range(t.style_downs()):
        st, _ = t.step(g.DOWN, 'Down to Style')
    t.step(g.RETURN, 'enter Style')
    t.step(g.RETURN, 'enter Patina theme')
    rows = t.env('PATINA_ROWS').split('|')
    sel = int(t.env('PATINA_SEL') or 0)
    print('[INFO] theme list %d rows, cursor on %d (%s)' % (len(rows), sel, rows[sel] if sel < len(rows) else '?'))
    if up is None:
        up = sel + 1 >= len(rows)
    key = g.UP if up else g.DOWN
    print('[INFO] direction %s' % ('Up' if up else 'Down'))
    for _ in range(2):
        st, _ = t.step(key, 'move in theme list')
        sel = int(t.env('PATINA_SEL') or 0)
        if not rows[sel].endswith(' (current)'):
            break
    print('[INFO] picking row %d (%s)' % (sel, rows[sel]))
    kept = []
    if keep:   # FP-1: the apply asks "Keep?" for 15 s and reverts otherwise; the waits below can take longer, so a thread clicks it as it appears
        import threading
        kt = threading.Thread(target=lambda: kept.append(t.keep_requester(t.APPLY_SECS, None, t.apply_settled, expect=True)), daemon=True)
        kt.start()
    ami.key(g.RETURN)
    try:
        t.wait_stable(t.STEP_SECS, differ_from=st, what='recoloured theme list')
    except TimeoutError:
        if t.menu_state()[0] is not None:  # the pick may also close the menu; only a menu still showing the old state is a failure
            raise
    if not t.wait_apply_done():
        g.close_menu()
        raise TimeoutError('the theme apply did not finish within %d s (%s never written)' % (t.APPLY_SECS, t.APPLY_DONE))
    if keep:
        kt.join(t.APPLY_SECS)
        if not (kept and kept[0]):
            g.close_menu()
            raise RuntimeError('FP-1 Keep was not clicked for the pick of %s: Patina reverts the theme after 15 s and the next pick '
                               'would land on the same theme (see t.LAST_KEEP: %s)' % (rows[sel].split(' (')[0], dict(t.LAST_KEEP)))
    g.close_menu()
    return rows[sel].split(' (')[0], up


def pal_pen_counts(data):
    """(pens in the 4-colour list, pens in the 8-colour list) of a palette.prefs PALT body: words before the ffff terminator
    (32 if none). Offsets are desk_core.c PAL_4PENS 16 / PAL_8PENS 80 into the body."""
    import struct
    i = data.find(b'PALT')
    if i < 0 or len(data) < i + 8 + 144:
        return None
    body = data[i + 8:]
    def count(off):
        for n in range(32):
            if struct.unpack('>H', body[off + 2 * n:off + 2 * n + 2])[0] == 0xffff:
                return n
        return 32
    return count(16), count(80)


def desk_expect_exe():
    exe = os.path.join(tempfile.gettempdir(), 'desk_expect_rig')
    srcs = ['tools/rig/desk_expect.c', PATINA_MOVED + '/render/desk_core.c', PATINA_MOVED + '/render/gthemes_core.c', 'handler/be32.c',
            'config/upconf.c', 'config/upconf_rows.c', 'prefs/settings_def.c', 'prefs/prefs_core.c',
            'config/amconf_keys.c', 'handler/kcmode.c', 'handler/slash.c']
    paths = [os.path.join(ROOT, s) for s in srcs]
    if not os.path.exists(exe) or os.path.getmtime(exe) < max(os.path.getmtime(p) for p in paths):
        subprocess.check_call(['cc', '-std=c89', '-I', os.path.join(ROOT, PATINA_MOVED), '-I', ROOT, '-o', exe] + paths)
    return exe


def expect(theme, part, extra):
    exe = desk_expect_exe()
    return subprocess.check_output([exe, os.path.join(THEMES, theme + '.theme'), part] + extra)


def fields(part, data, ncol=8):
    """{field: value} of the themed fields of a prefs file, parsed by desk_expect (the same parser for expected and got)."""
    with tempfile.NamedTemporaryFile(delete=False) as f:
        f.write(data)
    try:
        out = subprocess.run([desk_expect_exe(), '-', 'fields', part, f.name, str(ncol)], capture_output=True)
    finally:
        os.unlink(f.name)
    if out.returncode:
        return None
    return dict(l.split(' ', 1) for l in out.stdout.decode('latin-1').splitlines())


def compare(part, got, want, what, ncol=8, skip=()):
    """One [OK]/[FAIL] for a part: every themed field of `want` against `got`; each difference names field, expected, got."""
    if got is None:
        return say(False, what, 'file missing')
    g, w = fields(part, got, ncol), fields(part, want, ncol)
    if g is None or w is None:
        return say(False, what, 'cannot parse the %s file (%s)' % (part, 'got' if g is None else 'expected'))
    if part == 'wbpattern':
        # an all-zero pattern is pen 0 on every plane at any depth: the stock 3.2 Wbpattern editor rewrites the flat
        # DRAWER chunk (pen 0) with depth 0 after USE (observed rig 4, 2026-10-29); the pixels are what is compared
        for k in list(w):
            if k.endswith('.depth') and w.get(k[:-6] + '.data', 'x').strip('0 ') == '' and g.get(k[:-6] + '.data') == w[k[:-6] + '.data']:
                g[k] = w[k]
    diffs = ['%s: expected %s got %s' % (k, w[k], g.get(k, '<absent>')) for k in w if k not in skip and g.get(k) != w[k]]
    print('[INFO] %s: %d themed fields compared' % (part, len(w)))
    return say(not diffs, what, '; '.join(diffs[:12]))


def flat_pens():
    """(STATUS flat word, calls, pens dict) from `patina-flat STATUS`: `flat=on calls=N ...` and `pens text=T line=L back=B outline=O`."""
    out = c.run('RAM:patina-flat STATUS')[1]
    m = re.search(r'flat=(\w+) calls=(\d+)', out)
    p = re.search(r'pens text=(\d+) line=(\d+) back=(\d+) outline=(\d+)', out)
    pens = dict(zip(('text', 'line', 'back', 'outline'), map(int, p.groups()))) if p else None
    return (m.group(1) if m else None), (int(m.group(2)) if m else None), pens, out.strip()


def flat_stop(secs=15):
    """Break (Ctrl-C) every running patina-flat, then wait until `patina-flat STATUS` says flat=absent and no such
    process is left. flat.c refuses to unload while a patch of ours is still chained (it prints and keeps running), so
    one Break is not proof: the verdict is the program's own STATUS. True when it is gone."""
    deadline = time.time() + secs
    while True:
        pids = [m.group(1) for m in re.finditer(r'Process\s+(\d+):.*patina-flat', c.run('Status')[1])]
        if not pids and 'flat=absent' in c.run('RAM:patina-flat STATUS')[1]:
            return True
        if time.time() > deadline:
            return False
        for pid in pids:
            c.run('Break %s C' % pid)
        time.sleep(2)


def put_flat_prefs(on):
    with tempfile.NamedTemporaryFile(delete=False) as f:
        f.write(('; Patina preferences.\n[profile default]\nflat-system-look = %s\nflat-window-gadgets = %s\n' % (('on',) * 2 if on else ('off',) * 2)).encode('latin-1'))
    put_prefs(f.name)
    os.unlink(f.name)


def flat_case():
    """FLAT-C9 reachability: the theme pick (menu Style > Patina theme, desk_dos_apply) writes the flat_state block of the
    running patina-flat from the prefs (desk_flat_state) and redraws the window frames (win_refresh_frames).
    DK_FG=2, DK_ACCENT=3, DK_BG=0 are the pens desk_flat_glyph_pens / desk_flat_state define (render/desk_core.h)."""
    if not g.patina_up():
        print('[FAIL] the Patina commodity is not running')
        return 1
    g.close_menu()
    ami.put(os.path.join(ROOT, 'build', 'amiga', 'patina-flat'), 'RAM:patina-flat')
    c.run('Protect RAM:patina-flat +e')
    c.run('MakeDir >NIL: ENV:Patina')
    if not flat_stop():                       # a leftover instance would answer STATUS with old bytes
        print('[FAIL] a resident patina-flat did not unload before the case (Break refused: patch still chained?)')
        return 1
    put_flat_prefs(False)
    c.run('Run >NIL: RAM:patina-flat')       # the resident block, started with both flat switches off
    time.sleep(3)
    w0, n0, p0, raw = flat_pens()
    print('[INFO] before: %s' % raw)
    say(w0 == 'off', 'flat off: the block starts disabled', raw)
    put_flat_prefs(True)
    pick()                                    # the real entry point: the drawn theme menu -> gt_dos_select -> desk_dos_apply
    w1, n1, p1, raw = flat_pens()
    print('[INFO] after pick, flat on: %s' % raw)
    say(w1 == 'on', 'flat on: the theme pick set enabled=1', raw)
    say(p1 is not None and p1['text'] == 2 and p1['line'] == 3 and p1['back'] == 0 and p1['outline'] == 3,
        'flat on: pens text=2 line=3 back=0 outline=3 (desk_flat_glyph_pens, outline = the accent pen)', str(p1))
    say(n1 is not None and n0 is not None and n1 > n0, 'flat on: the glyph counter rose (the frame refresh drew flat glyphs)', 'calls %r -> %r' % (n0, n1))
    put_flat_prefs(False)
    pick()
    w2, n2, p2, raw = flat_pens()
    print('[INFO] after pick, flat off: %s' % raw)
    say(w2 == 'off', 'flat off: the theme pick set enabled=0', raw)
    say(flat_stop(), 'flat restored: the resident patina-flat is gone (STATUS flat=absent)', c.run('RAM:patina-flat STATUS')[1].strip())
    print('[%s] %d failed' % ('OK' if not failed else 'FAIL', failed))
    return 1 if failed else 0


def flat_start_count():
    """PATINA_FLAT_START (dk_flat_start, am_sentinel): the times this Patina started patina-flat; 0 when unset."""
    rc, out = c.run('GetEnv PATINA_FLAT_START')
    return int(out.strip()) if rc == 0 and out.strip().isdigit() else 0


def patina_restart(tag):
    """QUIT the running Patina and start the build's again: the start gate (desk_start_gate) runs on the new one."""
    port = g.patina_window_rig.port
    port('QUIT', 10)
    for _ in range(20):
        if port('STATUS', 5)[0] is None:
            break
        time.sleep(0.5)
    else:
        return say(False, '%s: port PATINA still up 10 s after QUIT' % tag)
    c.run('Delete >NIL: ENV:PATINA_FLAT_START')   # each Patina counts from 0; the old value must not pass for a new start
    return g.start_patina(tag)


def flat_procs():
    return re.findall(r'Process\s+(\d+):.*patina-flat', c.run('Status')[1])


def flat_ensure_case():
    """FLAT-ABSENT-AT-BOOT reachability (owner 2026-11-07, rig 93/94: Installer buttons and window bottom without borders).
    A system with flat prefs on and no patina-flat running (no S:User-Startup BOOT line: a rig, an older master) gets flat
    pens but nothing redraws the bevels. The real entry point is the Patina start: desk_start_gate -> desk_dos_flat_ensure.
      1. prefs on, patina-flat gone, Patina restarted: one patina-flat resident, STATUS flat=on|off, PATINA_FLAT_START >= 1.
      2. prefs on, patina-flat already resident, Patina restarted: PATINA_FLAT_START stays 0, still one process.
      3. prefs off, patina-flat gone, Patina restarted: nothing resident, PATINA_FLAT_START 0 (the switch moves the output).
    Before the fix step 1 failed: STATUS flat=absent after the Patina start (rig 93, installer-borders-rig-measure.md)."""
    if not g.patina_up():
        print('[FAIL] the Patina commodity is not running')
        return 1
    g.close_menu()
    ami.put(os.path.join(ROOT, 'build', 'amiga', 'patina-flat'), 'RAM:patina-flat')   # STATUS probe of flat_stop / flat_pens
    c.run('Protect RAM:patina-flat +e')
    c.run('MakeDir >NIL: ENV:Patina')
    print('[INFO] UP-Term:bin/patina-flat (what Patina starts): %s' % c.run('List UP-Term:bin/patina-flat LFORMAT "%p%n %l %d %t"')[1].strip())
    put_flat_prefs(True)
    if not say(flat_stop(), 'step 1: no patina-flat resident before the restart'):
        return 1
    patina_restart('step 1')
    for _ in range(15):
        if flat_procs():
            break
        time.sleep(1)
    w, n, pens, raw = flat_pens()
    print('[INFO] step 1 STATUS: %s' % raw)
    say(w in ('on', 'off'), 'step 1: flat prefs on, the Patina start left patina-flat resident (STATUS flat=on|off)', raw)
    say(len(flat_procs()) == 1, 'step 1: exactly one patina-flat process', str(flat_procs()))
    say(flat_start_count() >= 1, 'step 1: PATINA_FLAT_START >= 1 (desk_dos_flat_ensure started it)', str(flat_start_count()))
    patina_restart('step 2')
    time.sleep(3)
    say(flat_start_count() == 0, 'step 2: patina-flat already resident, the start gate started none (PATINA_FLAT_START 0)', str(flat_start_count()))
    say(len(flat_procs()) == 1, 'step 2: still exactly one patina-flat process', str(flat_procs()))
    put_flat_prefs(False)
    say(flat_stop(), 'step 3: patina-flat stopped before the restart', c.run('RAM:patina-flat STATUS')[1].strip())
    patina_restart('step 3')
    time.sleep(5)
    say(not flat_procs() and 'flat=absent' in c.run('RAM:patina-flat STATUS')[1],
        'step 3: flat prefs off, the Patina start left nothing resident', str(flat_procs()))
    say(flat_start_count() == 0, 'step 3: PATINA_FLAT_START 0', str(flat_start_count()))
    put_flat_prefs(True)                       # the default (settings_def.c): leave the rig as a kit boot has it
    c.run('Run >NIL: UP-Term:bin/patina-flat BOOT')
    print('[%s] %d failed' % ('OK' if not failed else 'FAIL', failed))
    return 1 if failed else 0


def main():
    if '--flat' in sys.argv:
        return flat_case()
    if '--flat-ensure' in sys.argv:
        return flat_ensure_case()
    if not g.patina_up():
        print('[FAIL] the Patina commodity is not running')
        return 1
    g.close_menu()
    for tgt in ('build/amiga/wbpens', 'build/amiga/dripens'):    # rig helpers: make builds them, so the run needs no manual step
        subprocess.check_call(['make', tgt], cwd=ROOT, stdout=subprocess.DEVNULL)
    ami.put(os.path.join(ROOT, 'build', 'amiga', 'wbpens'), 'T:wbpens')
    # the rig image has no pointer.prefs: seed ENV:Sys with the OS 3.2.2 file (Patina's tests/data/desk, the host golden) as the baseline
    if sysfile('ENV', 'pointer') is None and sysfile('ENVARC', 'pointer') is None:
        ami.put(os.path.join(DESK_DATA, 'pointer-os322.prefs'), 'ENV:Sys/pointer.prefs')
        print('[INFO] seeded ENV:Sys/pointer.prefs from tests/data/desk/pointer-os322.prefs')
    # desktop-theme defaults ON (amconf_core.h AM_DESK): the off step must write it off explicitly, or it is not the off step
    hdr = ('; Patina preferences. Written by the Patina preferences window (Exchange: Show Interface).\n'
           '[profile default]\ndesktop-theme = off\n'
           # flat-system-look and flat-window-gadgets default ON as well, and the resident flat look writes ENV:/ENVARC: palette,
           # wbpattern and font prefs itself (FLAT-PENS-LIVE, FLAT-BACKDROP-SAME-AS-WINDOW, icon text); with them on the
           # off step could not tell the desktop theme from the flat look. This rig tests the desktop theme: flat off.
           'flat-system-look = off\nflat-window-gadgets = off\n')
    with tempfile.NamedTemporaryFile(delete=False) as f:
        f.write(hdr.encode('latin-1'))
    c.run('MakeDir >NIL: ENV:Patina')    # a fresh rig has no ENV:Patina yet; the put cannot create it
    put_prefs(f.name)
    os.unlink(f.name)
    prefs = (ami.read_file(PREFS) or b'').decode('latin-1')
    print('[INFO] %s before:\n%s' % (PREFS, prefs))
    say(re.search(r'^\s*desktop-theme\s*=\s*off\b', prefs, re.M) is not None, 'off: ENV:Patina/prefs holds desktop-theme = off before the first pick')
    c.run('Delete T:patina-revert ALL QUIET')
    time.sleep(8)           # the prefs notify reaches Patina and the flat resident (flat off may restore files): then the baseline
    # PATINA_DESKS and the other counters are per-process (desk_dos_applies) but published as ENV: globals that outlive the process, and
    # only after a pick: a baseline read here is the previous Patina's last value (3), the first pick of a restarted Patina publishes 0 and
    # the next 1. A fresh process with the globals deleted makes the baseline 0 and every published value this run's own.
    c.run('Delete >NIL: ENV:PATINA_DESKS ENV:PATINA_DESKMASK ENV:PATINA_WBCLOSES ENV:PATINA_WBPENS ENV:PATINA_WBREFUSED QUIET')
    ar.arexx('QUIT')
    time.sleep(3)
    if not g.start_patina('desk rig: fresh Patina process for the counters'):
        return 1
    time.sleep(8)
    base = snapshot()
    cols0 = wb_colours()
    print('[INFO] baseline Workbench colours %s; ENV:Sys %s' % (cols0, {n: (len(base[('ENV', n)]) if base[('ENV', n)] else None) for n in SYS_FILES}))

    # step 2: master off
    desks0 = n_env('PATINA_DESKS')
    closes0 = n_env('PATINA_WBCLOSES') # the counters live as long as Patina: compare the change of this run
    name1, up1 = pick()
    after = snapshot()
    say(n_env('PATINA_DESKS') == desks0, 'off: PATINA_DESKS did not rise', 'was %r now %r' % (desks0, t.env('PATINA_DESKS')))
    say(after == base, 'off: no desktop prefs file changed (theme %s)' % name1,
        ', '.join('%s:%s' % k for k in base if base[k] != after[k]))
    say(c.run('List T:patina-revert')[0] != 0, 'off: T:patina-revert does not exist')

    # step 3: master on
    # the file as the first pick left it (it holds the picked theme), not the step-1 copy: the cursor then starts on that theme
    saved = (ami.read_file(PREFS) or b'').decode('latin-1').rstrip('\n') + '\n'
    if re.search(r'^\s*desktop-theme\s*=', saved, re.M):
        new = re.sub(r'^(\s*desktop-theme\s*=).*$', r'\1 on', saved, flags=re.M)
    else:
        # the keys belong to "[profile default]" (amconf_core.h); a key before the header is ignored
        new = saved + ('' if re.search(r'^\[profile default\]', saved, re.M) else '[profile default]\n') + 'desktop-theme = on\n'
    with tempfile.NamedTemporaryFile(delete=False) as f:
        f.write(new.encode('latin-1'))
    put_prefs(f.name)
    os.unlink(f.name)
    base_on = snapshot()
    cols_on = wb_colours()
    live_pens_differ()
    ami.put(os.path.join(ROOT, 'build', 'amiga', 'dripens'), 'T:dripens')
    c.run('Protect T:dripens +e')
    scr0 = wb_pens()[1]
    import threading
    tl, stop = [], []
    def poll():
        t1 = time.time()
        while not stop:
            try:
                tl.append(('%.1f' % (time.time() - t1), tile.bar_box() is not None, (ami.read_file('ENV:Sys/palette.prefs') or b'')[:0] == b'' and len(ami.read_file('ENV:Sys/palette.prefs') or b'')))
            except Exception as e:
                tl.append(('err', str(e)[:30]))
    th = threading.Thread(target=poll); th.start()
    name2, _ = pick(up=False)  # the list cursor starts on row 0 again; a current row is stepped over
    stop.append(1); th.join(); print('[PROBE] timeline', tl)
    say(bool(name2) and name2 != name1, 'on: picked a second theme', '%s then %s' % (name1, name2))
    say(n_env('PATINA_DESKS') == desks0 + 1, 'on: PATINA_DESKS +1', 'was %r now %r' % (desks0, t.env('PATINA_DESKS')))
    # S56-PALETTE-31-SAFE: the palette bit stays on 3.1 (mask 15 everywhere)
    say(t.env('PATINA_DESKMASK') == '15', 'on: PATINA_DESKMASK 15', t.env('PATINA_DESKMASK'))
    # R1.17: IPrefs resets the Workbench screen after the USE and cannot while the bar is on it ("Please close the following windows: Patina bar")
    reset_ok, got_pens, want_pens = watch_reset(scr0)
    say(reset_ok, 'on: IPrefs applied the palette (DrawInfo pens 0..10 == desk pens)',
        'screen %s -> %s, pens %r want %r' % (scr0, got_pens[1], got_pens[0], want_pens))
    blocked = ['%s | %s' % (ami.describe_requester(r), requester_text(r)) for r in ifaces_blocked()]
    say(not blocked, 'on: no System Request from IPrefs after the desk apply', '; '.join(blocked))
    if blocked:
        print('[INFO] dismissed: %s (rig is dirty: stop it, do not reuse)' % ami.dismiss_requesters())
        tile.send('PATINA', 'BAR ON')
    say(n_env('PATINA_WBCLOSES') == closes0 + 1, 'on: the apply closed the windows around the reset (PATINA_WBCLOSES +1)', 'was %r now %r' % (closes0, t.env('PATINA_WBCLOSES')))
    rc, st = tile.send('PATINA', 'BAR STATUS')
    say(rc == 0 and st.startswith('bar=1') and tile.bar_box() is not None, 'on: the bar is open again after the desk apply', '%r %r' % (rc, st))
    got = settle(SYS_FILES)
    # 38923fcf: dk_put wrote ENV:Sys/<x>.prefs itself and the stock editor's USE wrote it again: SYS:Prefs/Pointer raised
    # "Error accessing file ENV:Sys/Pointer.prefs, object is in use" (requester "Program Error", task SYS:Prefs/Pointer).
    # The Pointer editor runs after the palette reset and the other editors: the requester comes late, so watch for it.
    errs = []
    for _ in range(10):
        errs = ['%s | %s' % (ami.describe_requester(r), requester_text(r)) for r in ami.requesters()
                if 'program error' in r['title'].lower() or 'prefs/' in r['task'].lower() or 'in use' in requester_text(r).lower()]
        if errs:
            break
        time.sleep(1)
    say(not errs, 'on: no Program Error requester from a stock prefs editor after the desk apply', '; '.join(errs))
    if errs:
        print('[INFO] dismissed: %s (rig is dirty: stop it, do not reuse)' % ami.dismiss_requesters())
    say(sysfile('ENV', 'font') is not None, 'on: ENV:Sys/font.prefs present after the desk apply')
    depth = wb_depth()
    ncol = 8 if depth >= 3 else 4
    print('[INFO] Workbench depth %d: palette compared at %d colours' % (depth, ncol))
    pal31 = editor_version('Palette') < 47      # S56-PALETTE-31-SAFE: below 47 desk_core writes desk_palette_31safe, so compare that form
    compare('palette', got['palette'], expect(name2, 'palette', [str(ncol)] + (['31'] if pal31 else [])),
            'on: ENV:Sys/palette.prefs themed fields equal desk_core output' + (' (3.1: minus the fields Palette 40.2 USE rewrites)' if pal31 else ''), ncol,
            # Palette 40.2 USE rewrites the file: pen 5 -> PEN_C2 0xFEFD, slot 11 -> 2, colour 7 (s57 pens31 hunt); the DrawInfo pens
            # check above is the product check on 3.1
            skip=('pen8[1]', 'pen8[4]', 'pen4[11]', 'pen8[11]', 'color[7]') if pal31 else ())
    if pal31:
        pens31 = pal_pen_counts(got['palette'])
        say(pens31 == (12, 12), 'on: ENV:Sys/palette.prefs is the 3.1-safe form (12 pens then ffff in both PALT lists)', str(pens31))
    compare('wbpattern', got['wbpattern'], expect(name2, 'wbpattern', [str(min(depth, 3))]),
            'on: ENV:Sys/wbpattern.prefs ROOT and DRAWER fields equal desk_core output')
    ptr = base_on[('ENV', 'pointer')] or base_on[('ENVARC', 'pointer')]
    if pointer_editor_version() < 47:       # desk_pointer_editor_ok (b375c835): below 47 the Pointer write is skipped
        say(got['pointer'] == ptr, 'on: SYS:Prefs/Pointer < 47, ENV:Sys/pointer.prefs not written (equals its baseline)')
    else:
        with tempfile.NamedTemporaryFile(delete=False) as f:
            f.write(ptr)
        w = expect(name2, 'pointer', [f.name])
        os.unlink(f.name)
        compare('pointer', got['pointer'], w, 'on: ENV:Sys/pointer.prefs RGB tables equal desk_core output')
    fbase = base_on[('ENV', 'font')] or base_on[('ENVARC', 'font')]
    fdir = tempfile.mkdtemp()  # no theme names a font here; an empty FONTS: stand-in keeps the user's name and size
    if fbase:
        with tempfile.NamedTemporaryFile(delete=False) as f:
            f.write(fbase)
        w = expect(name2, 'font', [f.name, fdir, '0'])
        os.unlink(f.name)
    else:
        w = expect(name2, 'font', ['-', fdir, '0'])
    os.rmdir(fdir)
    compare('font', got['font'], w, 'on: ENV:Sys/font.prefs WBFONT pens, modes, name and size equal desk_core output')
    cols = wb_colours()
    print('[INFO] Workbench colours before %s after %s' % (cols_on, cols))
    say(cols != cols_on, 'on: Workbench colours 0-3 changed live')
    for p, b in base_on.items():
        if p[0] == 'ENVARC' and p[1] == 'palette' and pal31:
            # the 3.1-safe write changes ENVARC by design (pal31-rig-pass.md): ENVARC:Sys/palette.prefs ends identical to ENV:Sys's
            say(sysfile(*p) == got['palette'], 'on: ENVARC:Sys/palette.prefs equals ENV:Sys/palette.prefs (3.1-safe write persists)')
        elif p[0] == 'ENVARC':
            say(sysfile(*p) == b, 'on: ENVARC:Sys/%s.prefs unchanged' % p[1])
    rev = c.run('List T:patina-revert')[1]
    print('[INFO] T:patina-revert:\n%s' % rev)
    for (w, n), b in base_on.items():
        cp = ami.read_file('T:patina-revert/%s-Sys-%s.prefs' % (w, n)) if True else None
        if b is None:
            say(cp is None, 'on: no revert copy for missing %s:Sys/%s.prefs' % (w, n))
        else:
            say(cp == b, 'on: T:patina-revert copy of %s:Sys/%s.prefs holds the old bytes' % (w, n))
    ami.put_back = None
    print('[%s] %d failed' % ('OK' if not failed else 'FAIL', failed))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
