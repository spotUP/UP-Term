#!/usr/bin/env python3
"""Patina theme save rig: the drawn menu (Left Amiga + Space) > Style > Patina theme > Down n > Return must
rewrite the theme line of BOTH ENV:Patina/prefs and ENVARC:Patina/prefs to the picked theme, and switch live:
the menu stays open, recolours in the picked theme (PATINA_THEME) and marks it (current) with the cursor on it.
The header text is drawn in the picked theme's accent (menu_theme.h MT_HEAD_ROLE; owner 2026-10-28), read from the
window's pixels: accent pixels in rows that are not mostly accent (the border and the selected row's box are).

Every key waits for what it acts on: the menu window must exist and its box AND pixels must be identical on two
reads before the first key (the drawn menu takes seconds to open and resizes while opening); after each submenu
step the script waits for the level change (box or pixels differ from the level before) and then for it to be stable
again. No fixed sleeps stand in for a state. The stable-box wait per open is printed.

Per select: theme line of both prefs files before/after, both must name the picked theme; any requester or window
other than the menu and the host terminal that appears is a failure (its text quoted). Stages UP-Term:Patina/Themes
from dist/patina-themes when the rig has fewer than 6 themes there.

Rig up (UPTERM_RIG=<n> tools/rig/rig.py start --max), handler + Patina commodity running with the binaries under
test. Run: UPTERM_RIG=7 python3 tools/rig/patina_theme_save_rig.py [--selects 1-5] [--preview <downs>] [--no-build]
--preview walks the theme list without picking (one_preview) instead of the selects.
Exit status 1 on any [FAIL]."""
import os, re, struct, sys, time, hashlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import paths
import ami, condev_rig as c
import patina_gui_rig as g

STYLE_DOWNS = 3          # fallback only: Style is the 4th entry of the 3.1 top level; style_downs() reads the live menu env
NEED_THEMES = 6
STABLE_READS = 2
POLL = 0.5
OPEN_SECS = 60
STEP_SECS = 30
SHIPPED = ('UP-Term:Patina/Themes', 'Flat:Themes')   # the rig kit's drawer, then the up-flat package's
PREFS = ('ENV:Patina/prefs', 'ENVARC:Patina/prefs')
APPLY_DONE = 'PATINA_WBCLOSES'   # lf_gt_select (patina/leaf.c) writes it once gt_dos_select, desk_dos_apply included, returned
APPLY_SECS = 60
KEEP_SECS = 60   # upper bound of the wait for the FP-1 requester; the wait ends earlier on a measured signal (apply_settled)
PENDING = 'T:patina-revert/pending'   # desk_dos.c DK_PENDING: holds a mask while an applied theme waits for Keep or Revert


def menu_state():
    """(box, pixel digest) of the menu window; (None, None) when it is not there."""
    s, w = g.where(g.TITLE)
    if not w:
        return None, None
    box = g.box_of(s, w)
    left, top, ww, hh = box
    _, _, rows = ami.grab((left, top, ww, hh))
    return box, hashlib.md5(b''.join(rows)).hexdigest()


def wait_stable(secs, differ_from=None, what='menu'):
    """Wait until the menu state is identical on STABLE_READS consecutive reads (and, with `differ_from`, differs
    from it). Returns (state, seconds waited); raises TimeoutError naming `what`."""
    t0 = time.time()
    last, same = None, 0
    while time.time() - t0 < secs:
        st = menu_state()
        if st[0] is None:
            last, same = None, 0
        elif differ_from is not None and st == differ_from:
            last, same = None, 0
        elif st == last:
            same += 1
            if same >= STABLE_READS - 1:
                return st, time.time() - t0
        else:
            last, same = st, 0
        time.sleep(POLL)
    raise TimeoutError('%s: no stable state within %ds (last %s)' % (what, secs, last and last[0]))


def step(key, what):
    """One key, then wait for the level to change and settle."""
    before = menu_state()
    ami.key(key)
    try:
        return wait_stable(STEP_SECS, differ_from=before, what=what)
    except TimeoutError:
        if menu_state()[0] is not None:
            raise
        # the menu vanished: a DOpus reopen hides it (measured rig 45). One bounded wait for it to come back, else fail loudly
        print('[INFO] %s: menu gone, waiting up to %d s for it to return' % (what, OPEN_SECS))
        return wait_stable(OPEN_SECS, what=what + ' (after menu vanished)')


def wait_apply_done(secs=None):
    """True once the pick's apply finished: APPLY_DONE, deleted before the pick, exists again. The theme list recolours
    ~5 s before desk_dos_apply returns (rig 11, 3.2: Palette USE, IPrefs reset, Workbench USE); a pen read before that
    sees the old pens (S28-PENS-NOT-LIVE-AGAIN). The apply also hides the menu window (gui_hide) and opens it again on the
    same level when it returns (gui_show): Escape sent while it is hidden reaches no menu, close_menu sees no window and
    stops, the menu comes back open, and the next pick's hotkey closes it (MENU-TOGGLE): "open menu: no stable state"
    (THEME-PICK-MENU-STABLE). So the menu is closed only after this returned."""
    end = time.time() + (APPLY_SECS if secs is None else secs)
    while time.time() < end:
        if c.run('GetEnv >NIL: %s' % APPLY_DONE)[0] == 0:
            return True
        time.sleep(0.5)
    return False


def apply_settled():
    """True when the pick's apply finished (APPLY_DONE written, deleted before the pick) and nothing waits for Keep or Revert
    (PENDING absent). desk_dos_confirm_ask writes PENDING inside the apply, before the requester opens, so a finished apply
    with no marker is a pick that asks nothing: no requester will come."""
    return (c.run('GetEnv >NIL: %s' % APPLY_DONE)[0] == 0
            and c.run('Type >NIL: %s' % PENDING)[0] != 0)


REQUESTER = 'Patina desktop theme'
LAST_KEEP = {}   # what the last keep_requester call measured: seen_at, kept_at (seconds from t0, None = never), gone


def requester_open():
    """True while a window titled REQUESTER exists on any screen (`ami.py requesters` does not list it, the window list does)."""
    return g.where(REQUESTER)[1] is not None


def keep_requester(secs=5, t0=None, settled=None, expect=False):
    """FP-1: every desktop theme apply opens the 15 s requester "Patina desktop theme"; unanswered it reverts the apply. Click Keep
    (wasabi ui_click) so the picked theme stays. True when Keep was clicked; False when no requester came within secs (an apply that
    changed no desktop part asks nothing). With `settled` (a callable, apply_settled for a pick) the wait also ends False as soon as
    it returns True and no requester window exists: the apply is done and asked nothing. Without it the wait runs the full secs.
    expect=True (a pick that must be kept): `settled` is ignored, the wait ends on the click or after the full secs, because
    apply_settled can be True before the requester opens (DT-9: Keep missed, Patina reverted the theme after 15 s).
    A click exception other than "no window yet" is printed once per message, never swallowed silently.
    The one place that clicks it: the other rig scripts call this.
    Measures as it goes into LAST_KEEP (seconds from t0, default the call): when the requester window was first seen, when the
    click returned, and whether the window was gone 2 s after the click."""
    t0 = time.time() if t0 is None else t0
    LAST_KEEP.clear()
    LAST_KEEP.update(seen_at=None, kept_at=None, gone=None)
    end = time.time() + secs
    logged = set()
    while time.time() < end:
        try:
            if LAST_KEEP['seen_at'] is None and requester_open():
                LAST_KEEP['seen_at'] = time.time() - t0
            with ami._conn(30) as cn:
                ami._m().ui_click(cn, 'Keep', REQUESTER, nth=1)
            LAST_KEEP['kept_at'] = time.time() - t0
            time.sleep(2)
            LAST_KEEP['gone'] = not requester_open()
            return True
        except AttributeError:
            return False   # a stub ami (the unit test of the pick order) has no wasabi connection
        except Exception as e:
            if 'no window titled' not in str(e) and str(e) not in logged:   # "no window yet" is the normal poll before the requester opens
                logged.add(str(e))
                print('[INFO] keep_requester: Keep click raised %s: %s' % (type(e).__name__, e), flush=True)
            if not expect and settled is not None and settled() and not requester_open():
                return False
            time.sleep(0.5)
    return False


def keep_line(name):
    """One line per pick: was the requester seen and when, did the Keep click return and when, was the requester gone 2 s after."""
    k = LAST_KEEP
    def at(v):
        return 'no' if v is None else 'yes at %.1f s' % v
    return 'keep %s: requester seen %s | Keep returned %s | requester gone %s' % (
        name, at(k.get('seen_at')), 'False' if k.get('kept_at') is None else 'True at %.1f s' % k['kept_at'],
        {None: 'unknown', True: 'yes', False: 'no'}[k.get('gone')])


def theme_line(path):
    rc, out = c.run('Type %s' % path)
    if rc != 0:
        return None
    m = re.search(r'^\s*patina-gui-theme\s*=\s*(\S+)', out, re.M)
    return m.group(1) if m else ''


def shipped_themes():
    """Themes the rig boot copied from VTC:patina-themes (rig.py stages them at install), or those of up-flat."""
    have = []
    for drawer in SHIPPED:
        rc, out = c.run('List %s LFORMAT=%%n' % drawer)
        have = [l for l in out.splitlines() if l.strip().endswith('.theme')] if rc == 0 else []
        if len(have) >= NEED_THEMES:
            break
    return have


def stem(title):
    """A window title without its live numbers: a Directory Opus lister retitles itself with free memory
    ("Ram Disk,  1,023.3M free, ..."), so only the part before the first comma names the window."""
    return title.split(',')[0].strip()


def strangers(allowed):
    """Requesters and windows on any screen that are neither the menu nor in `allowed` (titles) -> list of text."""
    out = [ami.describe_requester(r) for r in ami.requesters()]
    for s in g.screens():
        for w in s['windows']:
            t = w['title'] or ''
            if t != g.TITLE and stem(t) not in {stem(a) for a in allowed}:
                out.append('window "%s" on screen "%s"' % (t, s['title']))
    return out


def style_downs():
    """Downs from the cursor to the Style row, read from the menu env (the top level differs per rig); STYLE_DOWNS if unreadable."""
    top = env('PATINA_ROWS').split('|')
    if 'Style' not in top:
        return STYLE_DOWNS
    return top.index('Style') - int(env('PATINA_SEL') or 0)


def env(name):
    rc, out = c.run('GetEnv %s' % name)
    return out.strip() if rc == 0 else ''


def term_profile():
    """The theme the console tabs were last told to wear: the `[profile NAME]` of ENV:up-term/theme-active, written only
    by gt_dos_term_send (the bridge the tabs' watch_worker reads; THEME-PREVIEW-SHELL)."""
    rc, out = c.run('Type ENV:up-term/theme-active')
    m = re.search(r'^\[profile ([^\]]+)\]', out, re.M) if rc == 0 else None
    return m.group(1) if m else ''


def theme_accent(name):
    """The accent of the shipped theme `name` as an (r, g, b) tuple, from dist/patina-themes."""
    t = os.path.join(str(paths.PATINA_PIN), 'src', 'dist', 'patina-themes', name + '.theme')
    with open(t, encoding='latin-1') as f:
        m = re.search(r'^accent\s*=\s*"#([0-9a-fA-F]{6})"', f.read(), re.M)
    v = int(m.group(1), 16)
    return v >> 16, (v >> 8) & 255, v & 255


def theme_roles(name):
    """The colours 0-3 desk_palette writes for theme `name` (desk_pen_rgb of pens 0-3) as 'rrggbb',
    printed by the host build of desk_core (desk_expect roles): the C stays the one source of the role maths."""
    import patina_desk_rig as d
    return d.expect(name, 'roles', []).decode().split()


def workbench_cols():
    """Palette entries 0-3 of the Workbench screen (build/amiga/dripens 'cols:' line, put to T: as patina_desk_rig does), as 'rrggbb' strings."""
    ami.put(str(paths.VTCON / 'build/amiga/dripens'), 'T:dripens')
    c.run('Protect T:dripens +e')
    for l in c.run('T:dripens Workbench')[1].splitlines():
        if l.startswith('cols:'):
            return [x.lower() for x in l.split()[1:]]
    return []


def dopus_reply(cmd):
    """The ARexx reply of one Directory Opus command, or None when the port is absent."""
    b = ami.req(0x12, ("OPTIONS RESULTS; ADDRESS DOPUS.1 '%s'; RETURN result" % cmd).encode('latin-1'))
    res = b[4:].decode('latin-1').strip()
    return res if struct.unpack('>I', b[:4])[0] == 0 and res != 'RESULT' else None


# The one DOpus mapping (menu_theme.c dopus_theme_commands, FLAT-D2): palette 0 bg, 1 fg, 2 dim, 3 accent. icons reads back more numbers.
DOPUS_PENS = ('icons', 'files', 'dirs', 'selfiles', 'seldirs', 'devices', 'assigns', 'source', 'dest', 'gauge')
DOPUS_WANT = {'files': '1 0', 'dirs': '3 0', 'selfiles': '0 3', 'seldirs': '0 3', 'devices': '1 0', 'assigns': '1 0',
              'source': '0 3', 'dest': '1 2', 'gauge': '3 0'}


def dopus_pens_reset():
    """Set every lister pen to a value no theme sends, so a later read-back proves the theme switch wrote them."""
    for key in DOPUS_PENS:
        dopus_reply('dopus set pens %s %s' % (key, '2 2 2 2 2 2' if key == 'icons' else '2 2'))


def pens_applied(wbpens, deskmask):
    """Patina gthemes_dos.c gt_dos_apply_saved: the native desktop theme (desktop-theme = on, the default) writes pens
    0-3 through the Palette editor and sets DT_PALETTE (bit 0) in PATINA_DESKMASK; only when that is off or refused
    does the SetRGB32 fallback run and PATINA_WBPENS count. Either path is a pen apply."""
    return int(wbpens or 0) >= 1 or bool(int(deskmask or 0) & 1)


def wb_pens_check(name):
    """The pen apply after the pick (D14 + Workbench pens, owner 2026-10-29): the sentinel counted it, Workbench
    colours 0-3 are the ones desk_palette writes for the theme, and the Directory Opus listers read back the theme pens.
    Returns a failure text or None."""
    got, refused, mask = env('PATINA_WBPENS'), env('PATINA_WBREFUSED'), env('PATINA_DESKMASK')
    print('  [INFO] %s: PATINA_WBPENS=%s PATINA_WBREFUSED=%s PATINA_DESKMASK=%s' % (name, got or '-', refused or '-', mask or '-'))
    if not pens_applied(got, mask):
        return 'no pen apply after picking %s: PATINA_WBPENS=%s, PATINA_DESKMASK=%s without DT_PALETTE (refused=%s)' % (
            name, got or '-', mask or '-', refused or '-')
    # S84-WB-TITLE-PENS: the stock pen order desk_palette writes (gthemes_core.c pen_role_tab), dark pen 1 below the face
    want = theme_roles(name)
    cols = workbench_cols()
    print('  [INFO] %s: Workbench colours 0-3 %s, theme %s' % (name, cols, want))
    if cols != want:
        return 'Workbench colours 0-3 %s are not the theme\'s %s' % (cols, want)
    for key in DOPUS_PENS:
        r = dopus_reply('dopus query pens %s' % key)
        print('  [INFO] %s: dopus query pens %s = %r' % (name, key, r))
        pens = DOPUS_WANT.get(key)
        if r is None or (pens is not None and r.split() != pens.split()) or (pens is None and not r.split()[:2] == ['1', '0']):
            return 'dopus query pens %s reads %r, want %r' % (key, r, pens or '1 0 ...')
    return None


def header_accent_pixels(rgb):
    """Pixels of the header text drawn in colour `rgb`: in the open menu, outside the rows that are mostly `rgb`
    (the top and bottom border and the selected row's box), between the side borders. The text is anti-aliased,
    so a thin stroke seldom reaches full coverage: a pixel counts when it lies on the blend from the menu
    background (the commonest colour) to `rgb` at half coverage or more. Grey pens nearest the theme are off
    that line, so they do not count."""
    s, w = g.where(g.TITLE)
    left, top, ww, hh = g.box_of(s, w)
    _, _, rows = ami.grab((left, top, ww, hh))
    x0, x1 = ww * 5 // 100, ww * 95 // 100
    seen = {}
    for r in rows:
        for x in range(x0, x1):
            k = bytes(r[3 * x:3 * x + 3])
            seen[k] = seen.get(k, 0) + 1
    bg = max((k for k in seen if k != bytes(rgb)), key=seen.get)
    d = [rgb[i] - bg[i] for i in range(3)]
    dd = sum(v * v for v in d) or 1
    n = 0
    for r in rows:
        px = [bytes(r[3 * x:3 * x + 3]) for x in range(x0, x1)]
        if px.count(bytes(rgb)) * 2 >= x1 - x0:
            continue
        for p in px:
            t = sum((p[i] - bg[i]) * d[i] for i in range(3)) / dd
            if t >= 0.5 and all(abs(p[i] - bg[i] - t * d[i]) <= 12 for i in range(3)):
                n += 1
    return n


def walk_key(rows, at, steps):
    """The list opens with the cursor on the current theme (row `at` of `rows`), which may sit near the end: walk
    towards the side with room for every step. Returns (key, word)."""
    return (g.DOWN, 'Down') if at + steps < len(rows) else (g.UP, 'Up')


def open_menu():
    """The hotkey with the desktop active: over a full-width terminal (the condev UP-Term window) the commodity
    opens the text menu inside that terminal instead (cxdesc.c cx_menu_style), so a click on the empty desktop
    below it comes first, as the demo recording does. The click sits 7/8 down the front screen: a fixed y=560 fell
    off a 640x512 screen and the hotkey then went to the terminal."""
    scr = g.screens()[0]
    ami.click_px(int(scr['width']) * 5 // 8, int(scr['height']) * 7 // 8)
    time.sleep(1)
    g.clear_zombie_menu()
    ami.key(g.SPACE, g.LAMIGA)


STYLE_LEVEL_ROWS = ('Patina theme', 'Terminal')   # PATINA_ROWS of the Style level (THEME-PICK-MENU-LEVEL)


def menu_level(rows):
    """'style' when the menu rows are the Style level, else 'themes' (the theme list). After a pick the menu may sit on
    either: returning to Style level is the product's behaviour (owner, 2026-11-01), the theme list is the older one."""
    return 'style' if all(r in rows for r in STYLE_LEVEL_ROWS) else 'themes'


def current_verdict(name, rows_before, rows_after, sel_before, sel_after):
    """None when the reopened/recoloured theme list marks `name` "(current)" on the picked row with the cursor still on
    it, else the failure text."""
    want = name + ' (current)'
    at = [i for i, r in enumerate(rows_before) if r.split(' (')[0] == name]
    if want not in rows_after or not at or rows_after.index(want) != at[0]:
        return 'rows after the pick do not mark %r: %s' % (want, rows_after)
    if sel_after != sel_before:
        return 'cursor moved from row %s to %s' % (sel_before, sel_after)
    return None


def one_select(n, allowed):
    """Returns (ok, detail, open_wait_seconds). The pick switches live (owner, 2026-10-28): the menu stays open on
    the theme list, PATINA_THEME (set where gui.c pens_get takes the colours) names the picked theme, the picked
    row reads "(current)" and the cursor stays on it. The menu may instead return to Style level after the apply
    (product behaviour, owner 2026-11-01): then the theme list is reopened and checked the same way."""
    before = {p: theme_line(p) for p in PREFS}
    dopus_pens_reset()
    c.run('Delete >NIL: ENV:%s QUIET' % APPLY_DONE)
    open_menu()
    picked_at = kept = False
    try:
        st, open_wait = wait_stable(OPEN_SECS, what='open menu')
        for _ in range(style_downs()):
            st, _ = step(g.DOWN, 'Down to Style')
        step(g.RETURN, 'enter Style')
        step(g.RETURN, 'enter Patina theme')
        rows = env('PATINA_ROWS').split('|')
        key, word = walk_key(rows, next((i for i, r in enumerate(rows) if r.endswith(' (current)')), 0), n)
        for _ in range(n):
            st, _ = step(key, '%s in theme list' % word)
        rows_before, sel_before = env('PATINA_ROWS').split('|'), env('PATINA_SEL')
        ami.key(g.RETURN)
        t_ret = time.time()
        picked_at = True
        # The apply returns, the menu window comes back, and only then the FP-1 requester opens and takes the focus (measured
        # rig 149; on a fresh rig the first one can take longer than 12 s). Answer it before the menu state is read, inside its
        # 15 s window (THEME-SAVE-RIG-SELECTS-FAIL). The wait ends on the requester, or on apply_settled (nothing will be asked).
        kept = keep_requester(KEEP_SECS, t_ret, apply_settled)
        if LAST_KEEP:
            print(keep_line(rows_before[int(sel_before)].split(' (')[0] if sel_before.isdigit() and int(sel_before) < len(rows_before) else 'row %s' % n), flush=True)
        wait_stable(STEP_SECS, differ_from=st, what='recoloured theme list')
    except TimeoutError as e:
        kept = (keep_requester(2) if picked_at else False) or kept
        note = ' (Keep answered)' if kept else '' if not picked_at else ' (FP-1 requester not answered: the apply was left to revert)'
        if not g.where(g.TITLE)[1]:
            return False, 'no menu window after the pick%s: %s' % (note, e), 0.0
        g.close_menu()
        return False, str(e) + note, 0.0
    if not wait_apply_done():
        g.close_menu()
        keep_requester(2)
        return False, 'the theme apply did not finish within %d s (%s never written)' % (APPLY_SECS, APPLY_DONE), open_wait
    keep_requester(2)
    if not g.where(g.TITLE)[1]:
        return False, 'the menu closed on the pick (it must stay open and recolour)', open_wait
    after = {}
    for _ in range(10):
        after = {p: theme_line(p) for p in PREFS}
        if all(after[p] != before[p] for p in PREFS):
            break
        time.sleep(1)
    drew, rows_after, sel_after = env('PATINA_THEME'), env('PATINA_ROWS').split('|'), env('PATINA_SEL')
    head = header_accent_pixels(theme_accent(drew)) if drew else 0
    if menu_level(rows_after) == 'style':
        # the pick left the menu on Style level (SEL 0 = "Patina theme"): reopen the theme list, the cursor opens on the current theme
        try:
            now = menu_state()
            ami.key(g.RETURN)
            wait_stable(STEP_SECS, differ_from=now, what='reopen theme list')
        except TimeoutError as e:
            g.close_menu()
            return False, str(e), open_wait
        rows_after, sel_after = env('PATINA_ROWS').split('|'), env('PATINA_SEL')
    g.close_menu()
    bad = strangers(allowed)
    if bad:
        return False, 'unexpected: ' + '; '.join(bad), open_wait
    picked = {after[p] for p in PREFS}
    if len(picked) != 1 or None in picked or '' in picked:
        return False, 'ENV/ENVARC differ or unreadable: %s' % after, open_wait
    unchanged = [p for p in PREFS if after[p] == before[p]]
    if unchanged:
        return False, 'theme line unchanged in %s (before %s, after %s)' % (unchanged, before, after), open_wait
    name = picked.pop()
    if drew != name:
        return False, 'the open menu drew theme %r after picking %r (PATINA_THEME)' % (drew, name), open_wait
    bad = current_verdict(name, rows_before, rows_after, sel_before, sel_after)
    if bad:
        return False, bad, open_wait
    if head < 10:
        return False, 'the header is not drawn in %s\'s accent (%d accent pixels outside border and selection)' % (
            name, head), open_wait
    bad = wb_pens_check(name)
    if bad:
        return False, bad, open_wait
    return True, 'theme %s -> %s live (ENV, ENVARC, PATINA_THEME, rows, header accent %d px)' % (before['ENV:Patina/prefs'], name, head), open_wait


def one_preview(steps, allowed):
    """Preview on cursor move (owner, 2026-10-28): each cursor move in Style > Patina theme recolours the open menu in
    the theme under the cursor (PATINA_THEME names it, the header is in its accent) without saving it (both prefs
    lines unchanged); Esc out of the list draws the saved theme again. Returns (ok, detail)."""
    before = {p: theme_line(p) for p in PREFS}
    open_menu()
    seen, tabs = [], []
    try:
        st, _ = wait_stable(OPEN_SECS, what='open menu')
        for _ in range(style_downs()):
            st, _ = step(g.DOWN, 'Down to Style')
        step(g.RETURN, 'enter Style')
        st, _ = step(g.RETURN, 'enter Patina theme')
        saved = env('PATINA_THEME')
        rows = env('PATINA_ROWS').split('|')
        cur = [i for i, r in enumerate(rows) if r.endswith(' (current)')]
        if not cur or rows[cur[0]].split(' (')[0] != saved:
            g.close_menu()
            return False, 'the theme list does not mark the drawn theme %r (current): %s' % (saved, rows)
        shift = int(env('PATINA_SEL')) - cur[0]
        key, word = walk_key(rows, cur[0], steps)
        for _ in range(steps):
            st, _ = step(key, '%s in theme list' % word)
            drew, sel = env('PATINA_THEME'), int(env('PATINA_SEL'))
            under = rows[sel - shift].split(' (')[0] if 0 <= sel - shift < len(rows) else ''
            seen.append((under, drew, header_accent_pixels(theme_accent(drew)) if drew else 0))
            tabs.append(term_profile())
        st, _ = step(g.ESC, 'Esc out of the theme list')
        tabs_back = term_profile()
        back, back_head = env('PATINA_THEME'), header_accent_pixels(theme_accent(saved))
    except TimeoutError as e:
        g.close_menu()
        return False, str(e)
    g.close_menu()
    after = {p: theme_line(p) for p in PREFS}
    bad = strangers(allowed)
    if bad:
        return False, 'unexpected: ' + '; '.join(bad)
    for (under, _, _), tab in zip(seen, tabs):
        if tab.lower() != under.lower():
            return False, 'cursor on %r but the console tabs were told %r (ENV:up-term/theme-active); walk %s' % (under, tab, tabs)
    if tabs_back.lower() != saved.lower():
        return False, 'Esc left the console tabs on %r, want the saved %r' % (tabs_back, saved)
    for under, drew, head in seen:
        if drew != under:
            return False, 'cursor on %r but the menu drew %r (PATINA_THEME); walk %s' % (under, drew, seen)
        if head < 10:
            return False, 'previewing %r: header has %d accent pixels' % (drew, head)
    if after != before:
        return False, 'the preview saved a theme: before %s, after %s' % (before, after)
    if back != saved or back_head < 10:
        return False, 'Esc drew %r (header %d px), want the saved %r' % (back, back_head, saved)
    return True, 'walked %s, Esc restored %s (header %d px), console tabs followed every move %s and Esc, prefs unchanged' % (
        ' '.join('%s/%dpx' % (d, h) for _, d, h in seen), saved, back_head, tabs)


def main():
    lo, hi = 1, 5
    if '--selects' in sys.argv:
        lo, hi = map(int, sys.argv[sys.argv.index('--selects') + 1].split('-'))
    have = shipped_themes()
    if len(have) < NEED_THEMES:
        print('[FAIL] %s holds %d themes, need %d: rebuild the rig kit (rig.py stages '
              'dist/patina-themes at install, the boot copies them)' % (' and '.join(SHIPPED), len(have), NEED_THEMES))
        return 1
    print('[INFO] %d shipped themes' % len(have))
    if not g.patina_up():
        print('[FAIL] the Patina commodity is not running')
        return 1
    g.close_menu()
    allowed = {w['title'] or '' for s in g.screens() for w in s['windows']}
    if '--preview' in sys.argv:
        ok, detail = one_preview(int(sys.argv[sys.argv.index('--preview') + 1]), allowed)
        print('%s preview: %s' % ('[OK]' if ok else '[FAIL]', detail), flush=True)
        return 0 if ok else 1
    results, waits = [], []
    for n in range(lo, hi + 1):
        ok, detail, wt = one_select(n, allowed)
        results.append(ok)
        waits.append(wt)
        print('%s select %d: %s (stable-box wait %.1f s)' % ('[OK]' if ok else '[FAIL]', n, detail, wt), flush=True)
    good = sum(results)
    print('%s %d of %d selects; stable-box waits (s): %s' % ('[OK]' if good == len(results) else '[FAIL]', good,
                                                          len(results), ' '.join('%.1f' % w for w in waits)))
    return 0 if good == len(results) else 1


if __name__ == '__main__':
    sys.exit(main())
