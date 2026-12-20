#!/usr/bin/env python3
"""ami.py -- the rig's Amiga client, a client of wasabid (https://github.com/creep-ltx/wasabi, `make wasabi`).
   ami.py ping | info | reboot | exec "cmd" [secs] | menus [win] | uitree | requesters | ui verb win gadget [text]
          | shot out.png [x y w h] [--square] | rexx "program" | get path out | put local path
          | key code [qual] | type text | screens
          | gclick win gadget   (clicks a uitree gadget by its id, matched exactly: '90' is not '290'; 'string:2' = the 2nd
                                 String gadget of the window, any kind works: MUI gadgets all have id 0; also ui click/settext)
          | open [icon]   (opens a window the way a Workbench double-click does: default SYS:System/UP-Term; prints the new window)
          | long script [secs] [title]   (Executes an Amiga script in a window on the Amiga's screen, waits for its rc)

The importers (72 files) keep the API they were written against: req(opcode, payload) with the legacy opcode
numbers and answer shapes (UITREE and MENUS text, SHOT bytes, EXEC rc + output), key, script, window, grab, put,
read_file, restore_file, pointer_scale, click_px, png, main. Underneath, every call is wasabi's own client code
(tools/rig/wasabi.py load_client: Conn, do_run, put/get, read_ui, list_windows, grab_pixels, ui_click, arexx): this
file translates, it does not speak the protocol itself. There is no other agent to fall back to.

Coordinates: wasabi's mouse and window lists are in grab space (rows doubled on a 640x256 screen), which is exactly
the pointer units the old INPUT calls took. UITREE text is rebuilt in screen pixels (rows divided back), so
pointer_scale() is (1, row_scale) and every script that scales a uitree box by it keeps working.

BREAK (0x09) is Ctrl-C to every command running in a run slot (SLOTS, then FREE with the Ctrl-C-only flag: reaches
exactly that command, not a same-named task).
POINTER (0x0B) is the front screen's MouseX and MouseY in screen pixels (u16 each, rows not doubled, as the
amiagent answered): wasabid 0.10 appends them to the WINDOWS reply's S line (two more tab fields; PROTOCOL.md does not
say so), wasabi's list_windows() reads them as the screen's 'pointer' in grab space.
Gaps (raise Gap, named, SystemExit): POINTER from a wasabid older than 0.9 (its S line has no pointer fields), and
any INPUT sub-operation or UIACT verb that has no wasabi command.
Mapped to the nearest command: raw key codes -> KEY frame with raw (code, qualifier) events; region grab -> crop
of the full grab (raw, rows not doubled); gadget by id -> id from the gadget list, then a mouse click; tick-timed
input script -> mouse move/down/up frames with the waits timed on the host (50 ticks per second): a held button
crosses TCP round trips, so a very short wait can stretch.

Requesters: a command that opens a requester (DOS "insert volume", ixemul's panic "free: start of block corrupt!")
blocks until someone answers it, and the daemon keeps answering pings, so an EXEC would wait forever. While an EXEC
runs, a second connection looks at every screen's windows every REQUESTER_POLL (10) seconds; a requester that was not
there when the command started and is still there on the next look ends the EXEC with an ERR naming its title,
owning task and buttons (also appended to build/rig<N>/requesters.log). It is never answered for the caller: the
requester is the finding. The EXEC ends within wasabi's RUN_CHECK (10 s) of that. A timeout ERR names any requester open at that moment. UPTERM_REQUESTER_WATCH=0 turns the
watch off for a run that opens requesters on purpose. `ami.py requesters` lists the open ones."""
import contextlib, json, os, socket, struct, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kitstamp
import paths   # the one reader of UPTERM_RIG: rig 2's wasabid is on 1235
import wasabi as rigwasabi

# the emulator by default; a real Amiga running wasabid with AMI_HOST and AMI_TOKEN (its key: never in this repo)
# set in the environment
HOST = os.environ.get('AMI_HOST', '127.0.0.1')
PORT = int(os.environ.get('AMI_PORT') or paths.WASABI_PORT)
TOKEN = os.environ.get('AMI_TOKEN', paths.WASABI_KEY)

NOPOS = -32768          # MOUSE: keep the pointer where it is
TICKS = 50.0            # Amiga ticks per second (script waits)


class Gap(SystemExit):
    """A call wasabi cannot do; the message says which gap."""
    def __init__(self, what):
        super().__init__('ami.py gap: ' + what)


def _m():
    return rigwasabi.load_client()


@contextlib.contextmanager
def _conn(timeout=None, touch=True):
    """Every connection to a rig's wasabid stamps its last-command clock (paths.touch_command, read by gc), AMI_HOST runs not."""
    m = _m()
    if touch and not os.environ.get('AMI_HOST'): paths.touch_command()
    try:
        c = m.Conn(HOST, PORT, TOKEN, timeout=timeout)
    except m.WasabiError as e:
        raise SystemExit('auth failed: %s' % e)
    try:
        if not os.environ.get('AMI_HOST'): rigwasabi.check_identity(HOST, PORT, c.banner)   # a real Amiga has no rig name
        yield c
    finally:
        c.close()


def _err(e):
    return SystemExit('ERR: ' + str(e))


def _mouse(c, action, button=0, count=0, x=NOPOS, y=NOPOS):
    c.send(_m().MOUSE, struct.pack('>HHHhh', action, button, count, x, y))
    c.expect_ok()


def _keys(c, events):
    """KEY op 0: raw (code, qualifier) events, key-up = code | 0x80."""
    c.send(_m().KEY, struct.pack('>H', 0) + b''.join(struct.pack('>HH', code, q) for code, q in events))
    c.expect_ok()


# Typed text: wasabid's `key type` (KEY op 1) maps characters with MapANSI(), which answers for keymap.library's own
# default (US) and not for the keymap the Amiga's consoles use (the rig's input.prefs names "s", Swedish). So ';'
# went out as the US ';' key (raw 0x29), which the Swedish console reads as 'o with diaeresis' (2026-10-26, the
# upkg-ask rig). The text is therefore turned into raw keys here, from the table of the keymap the console really
# has (RawKeyConvert with the default map, the way UP-Term and CON: convert): the same characters whatever the layout.
KEYMAP_TABLE = {}      # char code -> (raw key, qualifier), filled once per process
_QUAL_PREFERENCE = (0, 0x0001, 0x0010, 0x0011, 0x0008)      # none, Shift, Alt, Shift+Alt, Ctrl: a plain key beats a shifted one
# the numeric keypad's raw keys: an application keypad mode reads them as keypad keys, so a main-block key is preferred
_KEYPAD = frozenset((0x0F, 0x1D, 0x1E, 0x1F, 0x2D, 0x2E, 0x2F, 0x3C, 0x3D, 0x3E, 0x3F, 0x43, 0x4A, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F))


def parse_keymap_table(text):
    """rkcprobe TABLE's lines ("code qual n b1 b2 ..", hex) -> {char code: (raw key, qualifier)}. Only keys that
    give exactly one byte count; a main-block key beats a keypad key, then the plainest qualifier wins, then the lowest raw key."""
    best = {}
    for line in text.splitlines():
        f = line.split()
        if len(f) != 4 or f[2] != '1':
            continue
        code, qual, ch = int(f[0], 16), int(f[1], 16), int(f[3], 16)
        if qual not in _QUAL_PREFERENCE or code & 0x80:
            continue
        rank = (code in _KEYPAD, _QUAL_PREFERENCE.index(qual), code)
        if ch not in best or rank < best[ch][0]:
            best[ch] = (rank, (code, qual))
    return {ch: v[1] for ch, v in best.items()}


def keys_for_text(data, table):
    """The (raw key, qualifier) events, key down then up, that type `data` (latin-1 bytes); SystemExit for a
    character the keymap has no key for (a dead-key letter: type it with `key press`)."""
    events = []
    for b in data:
        if b not in table:
            raise SystemExit('ERR: the console keymap has no key for character %d (0x%02x)' % (b, b))
        code, qual = table[b]
        events += [(code, qual), (code | 0x80, qual)]
    return events


def _keymap_table(c):
    if not KEYMAP_TABLE:
        probe = paths.MAIN_CHECKOUT / 'build' / 'amiga' / 'rkcprobe'
        if not probe.is_file():
            probe = paths.VTCON / 'build' / 'amiga' / 'rkcprobe'
        if not probe.is_file():
            raise SystemExit('ERR: typing needs the console keymap: make build/amiga/rkcprobe')
        _m().do_put(c, str(probe), 'RAM:rkcprobe', quiet=True)
        _exec(c, struct.pack('>H', 30) + b'Protect RAM:rkcprobe +e')
        _exec(c, struct.pack('>H', 30) + b'RAM:rkcprobe TABLE RAM:rkc-table.txt')
        KEYMAP_TABLE.update(parse_keymap_table(_get(c, 'RAM:rkc-table.txt').decode('latin-1')))
        if not KEYMAP_TABLE:
            raise SystemExit('ERR: rkcprobe TABLE gave no keymap table')
    return KEYMAP_TABLE


def _type(c, data):
    events = keys_for_text(data, _keymap_table(c))
    for i in range(0, len(events), 1000):
        _keys(c, events[i:i + 1000])


# Window titles that are always a requester: AmigaDOS's (insert volume, disk full, write protected), AssignWedge's
# "Volume Request" (Retry|Assign|Deny|Cancel for an unknown volume) and ixemul's show_msg default (ix_panic, panic,
# ix_warning: library/hwck.c).
REQUESTER_TITLES = ('system request', 'volume request', 'ixemul.library message')
# The answers a requester's buttons carry; a window whose every button is one of these is a requester.
REQUESTER_ANSWERS = {'ok', 'cancel', 'retry', 'abort', 'continue', 'yes', 'no', 'quit', 'suspend', 'reboot',
                     'ignore', 'resume', 'proceed', 'assign', 'deny'}
REQUESTER_POLL = float(os.environ.get('UPTERM_REQUESTER_POLL') or 10)
REQUESTER_LOG = paths.RIG / 'requesters.log'


def requesters_in(screens):
    """The requesters in read_ui(every_screen=True)'s answer: [{'addr', 'title', 'task', 'screen', 'buttons'}]."""
    m = _m()
    found = []
    for sc in screens:
        for w in sc['windows']:
            gads = [g for g in w['gadgets'] if g['kind'] not in ('row', 'label') and g['kind'] not in m.SYSTEM_KINDS]
            buttons = [g['label'] for g in gads if g['label']]
            typed = any(g['kind'] in ('string', 'integer') for g in gads)
            if (w['title'].strip().lower() in REQUESTER_TITLES or
                    (buttons and not typed and all(b.strip().lower() in REQUESTER_ANSWERS for b in buttons))):
                found.append({'addr': w['addr'], 'title': w['title'], 'task': w['task'], 'screen': sc['title'],
                              'buttons': buttons})
    return found


def requesters():
    """The requesters open on any screen now, on a connection of their own (an EXEC may hold the other)."""
    with _conn(30) as c:
        return requesters_in(_m().read_ui(c, every_screen=True))


def dismiss_requesters():
    """Click Cancel on every open requester; returns the descriptions of those found. A cancelled IPrefs reset leaves the screen
    half-applied: the caller stops the rig afterwards instead of reusing it."""
    done = []
    for r in requesters():
        with _conn(30) as c:
            try:
                _m().ui_click(c, 'Cancel', r['title'] or None, nth=1)
                done.append(describe_requester(r))
            except (SystemExit, Exception) as e:
                done.append('%s NOT dismissed: %s' % (describe_requester(r), e))
    return done


def describe_requester(r):
    return '"%s" (task %s, screen "%s", buttons %s)' % (r['title'], r['task'] or '-', r['screen'],
                                                        '|'.join(r['buttons']) or '-')


def _log_requester(cmd, r):
    try:
        with open(REQUESTER_LOG, 'a') as f:
            f.write('%s %s blocked by %s\n' % (time.strftime('%Y-%m-%d %H:%M:%S'), cmd, describe_requester(r)))
    except OSError:
        pass


class _RequesterWatch:
    """Looks for a requester the command opened; on a second sighting closes the EXEC's connection so do_run ends."""

    def __init__(self, c, cmd):
        import threading
        self.c, self.cmd, self.hit = c, cmd, None
        self.done = threading.Event()
        self.on = os.environ.get('UPTERM_REQUESTER_WATCH', '1') != '0'
        if self.on:
            self.thread = threading.Thread(target=self._watch, daemon=True)
            self.thread.start()

    def _look(self):
        try:
            return {r['addr']: r for r in requesters()}
        except (SystemExit, OSError, _m().WasabiError):   # the daemon is busy or gone (ECONNRESET/REFUSED at a reset, or a
            return None                                     # connection the Amiga closed): the EXEC itself will say so

    def _watch(self):
        before = self._look() or {}
        seen = set()
        while not self.done.wait(REQUESTER_POLL):
            now = self._look()
            if now is None:
                continue
            new = {a for a in now if a not in before}
            hit = [now[a] for a in sorted(new & seen)]
            if hit:
                self.hit = hit[0]
                _log_requester(self.cmd, self.hit)
                try:   # shutdown, not only close: a recv blocked in the EXEC's thread wakes on it
                    self.c.sock.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                self.c.close()
                return
            seen = new

    def stop(self):
        self.done.set()


def _exec(c, payload):
    m = _m()
    secs = struct.unpack('>H', payload[:2])[0]
    cmd = payload[2:].decode('latin-1')
    out = []
    watch = _RequesterWatch(c, cmd)
    try:
        rc = m.do_run(c, cmd, merge=True, sink=out.append, max_time=secs or None)
        if watch.hit:
            raise OSError('connection closed by the requester watch')
    except (m.WasabiError, OSError) as e:
        if watch.hit:
            raise SystemExit('ERR: %s is blocked by the requester %s; output so far: %r'
                             % (cmd, describe_requester(watch.hit), ''.join(out)[-400:]))
        open_now = []
        try:
            open_now = requesters()
        except SystemExit:
            pass
        if open_now:
            raise SystemExit('ERR: %s (open requesters: %s)' % (e, '; '.join(map(describe_requester, open_now))))
        raise
    finally:
        watch.stop()
    return struct.pack('>I', rc) + ''.join(out).encode('latin-1')


def _break(c):
    """Ctrl-C to each command running in a run slot (one connection per RUN, so this one is a second connection)."""
    m = _m()
    for slot, state, _, _, _ in m.slot_rows(c):
        if state == 'running':
            c.send(m.FREE, struct.pack('>II', slot, m.FREE_BREAK_ONLY))
            m.drain_to_end(c, [].append)
    return b''


def _get(c, path):
    m = _m()
    parts = []
    c.send(m.GET, m.pack_str(path))
    m.drain_to_end(c, parts.append)
    return b''.join(parts)


def _text(c, tag, payload=b''):
    m = _m()
    parts = []
    c.send(tag, payload)
    m.drain_to_end(c, parts.append)
    return b''.join(parts)


def _shot(c, payload):
    m = _m()
    w, dh, _, pixels, _, _ = m.grab_pixels(c, raw=True)
    h = dh
    if payload:
        x, y, bw, bh = struct.unpack('>4H', payload[:8])
        x1, y1 = (x + bw if bw else w), (y + bh if bh else h)
        x0, y0, x1, y1 = min(x, w), min(y, h), min(x1, w), min(y1, h)
        pixels = m.crop_rgb(pixels, w, (x0, y0, x1, y1))
        w, h = x1 - x0, y1 - y0
    return bytes([2, 0]) + struct.pack('>HHH', w, h, 0) + pixels


def _screens(c):
    m = _m()
    rows = []
    for line in _text(c, m.SCREEN, struct.pack('>I', 0) + m.pack_str('')).decode('latin-1').splitlines():
        p = line.split(' ', 4)
        if len(p) >= 4:
            rows.append(p + [''] * (5 - len(p)))
    b = bytes([len(rows)])
    for i, (_, w, h, d, t) in enumerate(rows):
        t = t.encode('latin-1')[:255]
        b += bytes([i]) + struct.pack('>HHBIB', int(w), int(h), int(d), 0, len(t)) + t
    return b


def _q(s):
    return s.replace('"', "'")


def _uitree(c):
    """The front screen as amiagent's UITREE text: S, W (screen pixels), G (screen pixels, rows not doubled)."""
    m = _m()
    scr = m.read_ui(c)
    if not scr:
        return b''
    sc = scr[0]
    k = sc['row_scale']
    out = ['S 0 %dx%d depth=%d "%s"' % (sc['width'], sc['height'], sc['depth'], _q(sc['title']))]
    for i, w in enumerate(sc['windows']):
        out.append('W %d %d %d %dx%d %s "%s"' % (i, w['left'], w['top'] // k, w['width'], w['height'] // k,
                                                 'active' if w['active'] else '-', _q(w['title'])))
        for g in w['gadgets']:
            if g['kind'] == 'row':
                continue
            kind = 'sys:' + g['kind'] if g['kind'] in m.SYSTEM_KINDS else g['kind']
            state = ','.join(n for n in ('disabled', 'selected') if g[n]) or '-'
            line = 'G %d %d %d %dx%d %s %s "%s"' % (g['id'], g['x'], g['y'] // k, g['width'], g['height'] // k,
                                                    kind, state, _q(g['label']))
            if g['value'] and g['kind'] in ('string', 'integer'):
                line += ' "%s"' % _q(g['value'])
            out.append(line)
    return ('\n'.join(out) + '\n').encode('latin-1')


def _menus(c, sel):
    m = _m()
    scr = m.read_ui(c, every_screen=bool(sel))
    if sel:
        wins = [w for _, w in m.ui_windows(scr, sel)]
    else:
        wins = sorted((w for s in scr for w in s['windows'] if w['menus']), key=lambda w: not w['active'])
    if not wins:
        return b''
    w = wins[0]
    out = ['W "%s"' % _q(w['title'])]
    seen = set()
    items = sorted((i for i in w['menus'] if not i['bar']), key=lambda i: (i['code'] & 31, (i['code'] >> 5) & 63, (i['code'] >> 11) & 31))
    for it in items:
        mn = it['code'] & 31
        if mn not in seen:
            seen.add(mn)
            out.append('M %d on "%s"' % (mn, _q(it['path'].split('/')[0])))
    # amiagent listed a sub-menu's parent item (s '-', flags submenu) before its sub-items; wasabi lists the leaves
    # only, so the parent is rebuilt from the leaf's path
    rows = {}
    for it in items:
        mn, ii, sub = it['code'] & 31, (it['code'] >> 5) & 63, (it['code'] >> 11) & 31
        if sub != 31 and (mn, ii, 31) not in rows:
            rows[(mn, ii, -1)] = (mn | ii << 5 | 31 << 11, 'submenu', '', it['path'].split('/')[-2].rstrip(' \xbb'))
        rows[(mn, ii, sub)] = (it['code'], ','.join(n for n in ('disabled', 'checked') if it[n]) or '-',
                               it['key'] or '', it['path'].split('/')[-1])
    for (mn, ii, sub), (code, flags, key, text) in sorted(rows.items()):
        out.append('I %d %d %s %d %s "%s" "%s"' % (mn, ii, '-' if sub in (31, -1) else sub, code, flags,
                                                   _q(key), _q(text)))
    return ('\n'.join(out) + '\n').encode('latin-1')


def _input(c, p):
    op = p[0]
    if op == 1:
        x, y = struct.unpack('>HH', p[1:5]); _mouse(c, 0, 0, 0, x, y)
    elif op == 3:
        code, down, q = p[1], p[2], struct.unpack('>H', p[3:5])[0]
        _keys(c, [(code | (0 if down else 0x80), q)])
    elif op == 4:
        _type(c, p[1:])
    elif op == 5:
        x, y = struct.unpack('>HH', p[1:5]); _mouse(c, 1, p[5], p[6], x, y)
    elif op == 8:
        i = 2
        for _ in range(p[1]):
            e = p[i]
            if e == 1:
                x, y = struct.unpack('>HH', p[i + 1:i + 5]); _mouse(c, 0, 0, 0, x, y); i += 5
            elif e == 2:
                _mouse(c, 2 if p[i + 2] else 3, p[i + 1]); i += 3
            elif e == 9:
                time.sleep(struct.unpack('>H', p[i + 1:i + 3])[0] / TICKS); i += 3
            elif e == 3:
                code, down, q = p[i + 1], p[i + 2], struct.unpack('>H', p[i + 3:i + 5])[0]
                _keys(c, [(code | (0 if down else 0x80), q)]); i += 5
            else:
                raise Gap('INPUT script event %d has no wasabi command' % e)
    else:
        raise Gap('INPUT operation %d has no wasabi command' % op)


def ordinal_address(gadget):
    """'string:2' -> ('string', 2): the 2nd gadget of that kind in the window, 1-based, in uitree order. MUI gadgets all
    have id 0, so this is the only way to name the second String gadget. None for any other address ('90', 'sys:close',
    a label): the N must be digits, which keeps 'sys:close' and friends out."""
    kind, sep, n = gadget.rpartition(':')
    if sep and kind and kind != 'sys' and n.isdigit() and int(n) >= 1:
        return kind.lower(), int(n)
    return None


def nth_of_kind(gadgets, kind, n):
    """The n-th (1-based) gadget of KIND in a window's gadget list, or None."""
    hits = [g for g in gadgets if g['kind'] == kind]
    return hits[n - 1] if n <= len(hits) else None


def _click_gadget(c, window, gadget, double=False):
    m = _m()
    ordinal = ordinal_address(gadget)
    if ordinal:
        for sc, w in m.ui_windows(m.read_ui(c, every_screen=bool(window)), window or None):
            g = nth_of_kind(w['gadgets'], *ordinal)
            if g:
                x, y = g['x'] + g['width'] // 2, g['y'] + g['height'] // 2
                _mouse(c, 1, 0, 2 if double else 1, x, y)
                return x, y
        raise SystemExit('no gadget %s in a window matching %r' % (gadget, window))
    if gadget.isdigit():
        for sc, w in m.ui_windows(m.read_ui(c, every_screen=bool(window)), window or None):
            for g in w['gadgets']:
                if g['id'] == int(gadget) and g['kind'] != 'row':
                    x, y = g['x'] + g['width'] // 2, g['y'] + g['height'] // 2
                    _mouse(c, 1, 0, 2 if double else 1, x, y)
                    return x, y
    w, g = m.ui_click(c, gadget, window or None, nth=1, double=double)
    return g['x'] + g['width'] // 2, g['y'] + g['height'] // 2


def _uiact(c, payload):
    m = _m()
    f = payload.decode('latin-1').split('\t')
    verb, window, gadget = f[0], f[1] if len(f) > 1 else '', f[2] if len(f) > 2 else ''
    if verb in ('click', 'dclick'):
        x, y = _click_gadget(c, window, gadget, verb == 'dclick')
        return ('click at %d,%d' % (x, y)).encode()
    if verb == 'settext':
        _click_gadget(c, window, gadget)
        _keys(c, m.key_combo_events('ramiga+x'))
        _type(c, (f[3] + '\r').encode('latin-1'))
        return b'set'
    if verb == 'menushort':
        _keys(c, m.key_combo_events('ramiga+' + gadget))
        return b'menushort'
    raise Gap('UIACT verb %r has no wasabi command' % verb)


def _rexx(c, prog):
    m = _m()
    q = '"' if '"' not in prog else ("'" if "'" not in prog else None)
    if q is None:
        raise Gap('ARexx program with both quote characters (wasabi sends the program as one quoted string)')
    rc, _, res = m.arexx(c, 'REXX', q + prog + q)
    return struct.pack('>I', rc & 0xFFFFFFFF) + res.encode('latin-1')


def _pointer(c):
    """The front screen's pointer in screen pixels: list_windows gives it in grab space (y times row_scale)."""
    scr = _m().list_windows(c)[0]
    if not scr or 'pointer' not in scr[0]:
        raise Gap('POINTER position: this wasabid (%s) sends no pointer fields in WINDOWS (0.9 does)' % c.banner)
    x, y = scr[0]['pointer']
    return struct.pack('>HH', x & 0xFFFF, (y // scr[0]['row_scale']) & 0xFFFF)


def gate():
    """rig.ensure_current before a command goes to a local rig: VTC: hashed against the build, a drifted file refreshed
    (a stale binary has cost many test runs). Not for a ping, an A1200 (AMI_HOST) or a tree without a build."""
    if os.environ.get('AMI_HOST'): return
    main_mod = sys.modules.get('__main__')
    rigmod = sys.modules.get('rig') or (main_mod if hasattr(main_mod, 'ensure_current') else None)
    if rigmod is None:
        import rig as rigmod
    rigmod.ensure_current()


def req(code, payload=b'', timeout=150):
    """One legacy operation, answered in the legacy shape. timeout: the connection's silence limit."""
    m = _m()
    paths.cap_fsuae_log()   # every rig script passes here: the FS-UAE log never outgrows paths.FSUAE_LOG_MAX
    if code != 0x01: gate()   # every command to a rig passes here too: VTC: is current before it runs
    with _conn(timeout, touch=code != 0x01) as c:   # a ping (rig.py status, the watchdog) is not use
        try:
            if code == 0x01: return c.banner.encode('latin-1')
            if code == 0x02: return _exec(c, payload)
            if code == 0x03: return _get(c, payload.decode('latin-1'))
            if code == 0x04:
                n = struct.unpack('>H', payload[:2])[0]
                m.put_bytes(c, payload[2 + n:], payload[2:2 + n].decode('latin-1')); return b''
            if code == 0x06: return _text(c, m.INFO)
            if code == 0x09: return _break(c)
            if code == 0x07: return _shot(c, payload)
            if code == 0x08: _input(c, payload); return b''
            if code == 0x0A: return _screens(c)
            if code == 0x0B: return _pointer(c)
            if code == 0x0D: return _uitree(c)
            if code == 0x0E: return _uiact(c, payload)
            if code == 0x0F: return _menus(c, payload.decode('latin-1'))
            if code == 0x12: return _rexx(c, payload.decode('latin-1'))
        except m.WasabiError as e:
            raise _err(e)
    raise Gap('legacy operation 0x%02x has no wasabi command' % code)


def read_file(path):
    """The file's bytes on the Amiga, None when it is not there. The daemon or
    the rig being gone is not 'not there': that SystemExit goes on."""
    try:
        return req(0x03, path.encode('latin-1'))
    except SystemExit as e:
        if str(e).startswith('ERR'): return None
        raise

def restore_file(path, saved):
    """Put read_file's answer back: the bytes, or the file gone when it was None."""
    if saved is None:
        req(0x02, struct.pack('>H', 30) + ('Delete >NIL: "%s" QUIET' % path).encode('latin-1'))
        return
    import tempfile
    parent = path.rsplit('/', 1)[0] if '/' in path else path.rsplit(':', 1)[0] + ':'
    req(0x02, struct.pack('>H', 30) + ('MakeDir >NIL: "%s"' % parent).encode('latin-1'))
    with tempfile.NamedTemporaryFile(delete=False) as t: t.write(saved)
    try:
        try: put(t.name, path)
        except SystemExit as e:
            # wasabid cannot rename over ENV:Patina/prefs once Patina has saved it; Delete works, and the bytes are here
            if 'rename into place failed' not in str(e): raise
            req(0x02, struct.pack('>H', 30) + ('Delete >NIL: "%s" QUIET' % path).encode('latin-1'))
            put(t.name, path)
    finally: os.unlink(t.name)

def key(code, qual=0):
    # Down and up in ONE KEY frame: two requests arrive hundreds of ms apart under host load and the Amiga
    # auto-repeats the 'held' key (garbled tcsh input, 2026-09-29).
    with _conn() as c:
        try: _keys(c, [(code, qual), (code | 0x80, qual)])
        except _m().WasabiError as e: raise _err(e)

def script(*events):
    # Each event is ('move', x, y) | ('button', b, down) | ('wait', ticks); see the Gaps note on the timing.
    body = b''
    for e in events:
        if e[0] == 'move': body += bytes([1]) + struct.pack('>HH', int(e[1]), int(e[2]))
        elif e[0] == 'button': body += bytes([2, e[1], e[2]])
        elif e[0] == 'wait': body += bytes([9]) + struct.pack('>H', e[1])
        else: raise ValueError(e)
    req(0x08, bytes([8, len(events)]) + body)

def pointer_scale():
    # Mouse units vs uitree pixels: wasabi's mouse takes grab space, whose rows are the screen's rows times the
    # screen's row_scale (2 on 640x256); the uitree here is in screen rows.
    with _conn() as c:
        scr = _m().list_windows(c)[0]
    return 1.0, float(scr[0]['row_scale']) if scr else 1.0

def click_px(x, y):
    # A left click at screen pixel (x, y) of the front screen (uitree's coordinates), scaled to mouse units.
    sx, sy = pointer_scale()
    req(0x08, bytes([5]) + struct.pack('>HH', int(round(x * sx)), int(round(y * sy))) + bytes([0, 1]))

def raise_window(title, x=None, y=None):
    # Bring the front screen's window titled exactly `title` to the front when another window covers screen pixel
    # (x, y) of it (default its centre), so a click there reaches it: a boot UP-Term window over menuhost took
    # close_vsh's click. wasabi's own covered() and ui_front() (its ui_click does the same). False: no such window.
    m = _m()
    with _conn() as c:
        scr = m.read_ui(c)
        if not scr:
            return False
        sc = scr[0]
        w = next((w for w in sc['windows'] if w['title'] == title), None)
        if w is None:
            return False
        k = sc['row_scale']
        gx = w['left'] + w['width'] // 2 if x is None else x
        gy = w['top'] + w['height'] // 2 if y is None else y * k
        if m.covered(sc, w, gx, gy):
            m.ui_front(c, w)
    return True

def screen_box(scr, w):
    """A list_windows window as (left, top, width, height) in Intuition pixels. The listing doubles rows only: top and
    height are times row_scale, left and width are already screen pixels (window_text, the uitree writer, does the same)."""
    k = scr.get('row_scale', 1) or 1
    return (int(w['left']), int(w['top']) // k, int(w['width']), int(w['height']) // k)


def window(title, prefix=False):
    # The front screen's window titled exactly `title`, from the uitree:
    # {'box': (x, y, w, h), 'active': bool, 'sys:size': (x, y, w, h), ...}; prefix=True matches a title that starts with `title`
    import shlex
    found = None
    for line in req(0x0D).decode('latin-1').splitlines():
        if line.startswith('W '):
            if found is not None: break
            f = shlex.split(line)
            if f[-1] == title or (prefix and f[-1].startswith(title)):
                w, h = map(int, f[4].split('x'))
                found = {'box': (int(f[2]), int(f[3]), w, h), 'active': f[5] == 'active'}
        elif found is not None and line.startswith('G '):
            f = shlex.split(line)
            w, h = map(int, f[4].split('x'))
            found.setdefault(f[5], (int(f[2]), int(f[3]), w, h))
    return found

def screen_text(title=None, out='RAM:screen.txt'):
    # The active UP-Term window's text as the program drew it (the handler's own dump, `UPTerm ACTIVE screen FILE`;
    # Select all + Copy and VTC:snipprobe only where no UP-Term window answers): the one reader typewin.screen_text, reached from here so a script that imports only ami has it.
    # `title` is the window to read (the menu is its own window, titled Winner, so no one title fits every
    # call): by default the front screen's active window, from the uitree.
    import shlex, typewin
    if not title:
        for line in req(0x0D).decode('latin-1').splitlines():
            if line.startswith('W ') and shlex.split(line)[5] == 'active':
                title = shlex.split(line)[-1]
                break
    typewin._last_title = title
    return typewin.screen_text(out)

def grab(box=None):
    # The front screen (or box = (x, y, w, h) of it) as (w, h, rows): each row w*3 bytes of RGB.
    b = req(0x07, struct.pack('>4H', *box) if box else b'')
    w, h = struct.unpack('>HH', b[2:6])
    px = b[8:]
    return w, h, [px[y * w * 3:(y + 1) * w * 3] for y in range(h)]

def put(local, remote):
    # a file onto the Amiga, streamed from disk (wasabi's PUT carries 32-bit sizes: no parts)
    with _conn(600) as c:
        try: _m().do_put(c, local, remote, quiet=True)
        except _m().WasabiError as e: raise _err(e)

REBOOT_MARKER = 'RAM:ami-reboot.marker'

def boot_log():
    """The rig's BOOTX:boot.log on the host, or None for the real A1200 (no UPTERM_RIG: nothing to read).
    BOOTX:go appends a line per boot phase, so a changing file is a boot that advances (RIG-SLOW-BOOT)."""
    if not os.environ.get('UPTERM_RIG'):
        return None
    return paths.RIG / 'boot' / 'boot.log'

def reboot(wait=240, every=5):
    """Reboot the Amiga with C:Reboot and wait until wasabid answers again. A marker file in RAM: (RAM: does not
    survive a reboot) proves the machine really restarted, not that a ping slipped in before the reset.
    `wait` is the stall budget: on a rig, every change of BOOTX:boot.log restarts it, so a slow boot (the ~1000
    UAE-filesystem round trips of go's shadow copies took ~10 minutes under host load, 2026-10-28) is waited
    for and only a boot that stops writing is given up. The A1200 has no host-side boot.log: `wait` is its
    whole deadline, as before. Returns the seconds it took."""
    def run(cmd, secs=10):
        b = req(0x02, struct.pack('>H', secs) + cmd.encode('latin-1'), timeout=secs + 5)
        return struct.unpack('>I', b[:4])[0]
    if run('Echo >%s x' % REBOOT_MARKER) != 0:
        raise SystemExit('reboot: cannot write %s' % REBOOT_MARKER)
    log = boot_log()
    if log is not None:
        # RIG-SLOW-BOOT: go skips its kit shadow pass only while VTC: holds the kit that pass put on DH0:
        kitstamp.check(paths.RIG / 'boot', paths.RIG / 'vtc')
    t0 = time.time()
    seen, changed = None, t0
    try:
        run('Run >NIL: C:Reboot', 5)
    except (OSError, SystemExit):
        pass   # the reset may cut the answer
    while time.time() - changed < wait:
        time.sleep(every)
        try:
            if run('List %s QUICK' % REBOOT_MARKER) != 0:
                return time.time() - t0
        except (OSError, SystemExit):
            pass   # down or still booting
        if log is not None:
            text = log.read_text() if log.exists() else ''
            if text != seen:
                seen, changed = text, time.time()
    raise SystemExit('reboot: the Amiga did not come back within %d s (or RAM: kept %s)' % (wait, REBOOT_MARKER))

LONG_WRAP, LONG_RC = 'RAM:ami-long.wrap', 'RAM:ami-long.rc'

def long_wrapper(script):
    """The wrapper `long` runs: the script's return code goes to LONG_RC, then the window says it is done.
    FailAt 1000 covers a script that fails with 10 or 20; a `Quit 20` in the script ends the wrapper anyway
    (no LONG_RC then: `long` runs to its timeout and the window shows why)."""
    return ('FailAt 1000\nExecute %s\nEcho >%s "$RC"\nEcho "[DONE] %s rc $RC: close this window"\n'
            % (script, LONG_RC, script)).encode('latin-1')

def long(script, wait=3600, title='ami long', every=5):
    """Execute an Amiga script however long it takes, in a window on the Amiga's own screen, and return its rc.
    exec gives a command 120 s and loses its output; a redirected Run loses it too (Run hands the new CLI the
    window, not the redirection: only "[CLI n]" reaches the file, the A1200 2026-10-17). So the script's
    words go to a NewShell window the person at the Amiga watches (it stays open after the [DONE] line), and
    the rc comes back through LONG_RC, polled every `every` seconds. None when it did not finish in `wait`."""
    def run(cmd, secs=10):
        b = req(0x02, struct.pack('>H', secs) + cmd.encode('latin-1'), timeout=secs + 5)
        return struct.unpack('>I', b[:4])[0]
    run('Delete >NIL: %s QUIET' % LONG_RC)
    data, name = long_wrapper(script), LONG_WRAP.encode('latin-1')
    req(0x04, struct.pack('>H', len(name)) + name + data)
    if run('Run >NIL: NewShell "CON:0/20/640/200/%s/CLOSE/WAIT" FROM %s' % (title, LONG_WRAP)) != 0:
        raise SystemExit('long: cannot open the window for %s' % script)
    t0 = time.time()
    while time.time() - t0 < wait:
        time.sleep(every)
        b = read_file(LONG_RC)
        if b is not None and b.strip():
            return int(b.split()[0])
    return None

WBRUN_REMOTE = 'RAM:wbrun'
WBRUN_LOCAL = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'build', 'amiga', 'wbrun')

def open_command(icon):
    """The CLI line that starts `icon` as a Workbench double-click does. `Run UP-Term` cannot: SYS:System/UP-Term is a
    60-byte text note, not a program; its UP-Term.info names the default tool UP-Term:bin/vsh and the tool type
    WINDOW=XCON:...; only a Workbench-style launch (wbrun: builds the WBStartup itself, because Directory Opus
    replaces Workbench and OpenWorkbenchObjectA / C:WBRun fail) honours them. Run >NIL: because wbrun waits for the tool."""
    return 'Run >NIL: %s %s' % (WBRUN_REMOTE, icon)

def window_keys():
    m = _m()
    with _conn() as c:
        return {(w['addr'], w.get('task'), w.get('title')): w for _, w in m.ui_windows(m.read_ui(c, every_screen=True))}

def open_window(icon='SYS:System/UP-Term', wait=20):
    """Open `icon`'s window on the Amiga and return the new window entries (a window list diff, as wbrun_rig does:
    the address alone repeats, so task and title go into the key). Empty list when none appeared in `wait` s."""
    if read_file(WBRUN_REMOTE) is None:
        put(WBRUN_LOCAL, WBRUN_REMOTE)
    before = window_keys()
    req(0x02, struct.pack('>H', 10) + open_command(icon).encode('latin-1'), timeout=15)
    end = time.time() + wait
    while time.time() < end:
        new = [w for k, w in window_keys().items() if k not in before]
        if new: return new
        time.sleep(1)
    return []

def png(path, w, h, rows):
    _m().write_png(path, w, h, b''.join(rows))

def square_rows(w, h, rows):
    # Copy of a grab with hires non-square pixels made square: rows doubled when the screen is 640+ wide and at
    # most 300 tall (hires, no interlace). shortcut: width/height guess, not the DisplayInfo Resolution ticks,
    # which wasabi does not report; upgrade when a screen-mode query exists. Returns (w, h, rows).
    k = 2 if w >= 640 and h <= 300 else 1
    return w, h * k, [r for r in rows for _ in range(k)]

def ks13():
    """True when this rig was started with --ks13 (rig.py start_ks13): no wasabid, exec goes through exec13."""
    try:
        return '--ks13' in json.loads((paths.RIG / 'start.args').read_text())
    except (OSError, ValueError):
        return False


def exec13(cmd, secs=60):
    """EXEC on a --ks13 rig: writes BOOTX:ks13.cmd (renamed into place whole), which BOOTX:loop13 Runs within a
    second; returns (rc, output). shortcut: a 1.3 If overwrites the return code it tests, so one If WARN is all the
    script can ask: rc is 0 or 5 (meaning 5 or more); the 2.0+ $RC would give the number."""
    d = paths.RIG / 'boot13'
    # A name the host deletes stays EXISTS on the Amiga side of the UAE filesys (traced on rig 31: a Rename onto a
    # host-deleted ks13.rc failed), so every exec writes fresh names; the host clears the older ones.
    n = time.time_ns() // 1000000 % 10**9
    for f in d.glob('ks13.[orx].*'):
        f.unlink(missing_ok=True)
    out, r, rcf = d / ('ks13.o.%d' % n), 'BOOTX:ks13.x.%d' % n, d / ('ks13.r.%d' % n)
    # 1.3 takes a redirection only straight after the command name
    verb, _, args = cmd.strip().partition(' ')
    # A caller redirect of its own ('Echo >CON:... x') must not get the capture stacked in front of it: 1.3 then
    # left ks13.o.N empty and never wrote ks13.r.N (M3 run, rig 31). Such a command runs as given, output ''.
    own = args.lstrip().startswith(('>', '<'))
    line = cmd.strip() if own else '%s >BOOTX:%s %s' % (verb, out.name, args)
    tmp = d / 'ks13.cmd.tmp'
    tmp.write_text('FailAt 1000\n%s\nIf WARN\nEcho >%s "5"\nElse\nEcho >%s "0"\nEndIf\nRename %s BOOTX:%s\n'
                   % (line, r, r, r, rcf.name), encoding='latin-1')
    os.replace(tmp, d / 'ks13.cmd')
    paths.touch_command()
    end = time.time() + secs + 5   # + the loop's poll and the load of Echo/Rename
    while not rcf.exists():
        if time.time() > end:
            raise SystemExit('ami: --ks13 exec: no BOOTX:%s after %d s (%r)' % (rcf.name, secs, cmd))
        time.sleep(0.25)
    rc = rcf.read_text(encoding='latin-1').split()
    if own:
        return (int(rc[0]) if rc else 20), ''
    if not rc or not out.exists():   # Rename is atomic, so neither should happen; name it if it does
        raise SystemExit('ami: --ks13 exec: %s %r, %s %s (%r)' % (rcf.name, rc, out.name, 'there' if out.exists() else 'missing', cmd))
    return int(rc[0]), out.read_text(encoding='latin-1')


def main(a):
    cmd = a[0]
    if cmd == 'ping': print(req(0x01).decode('latin-1'))
    elif cmd == 'break': print(req(0x09).decode('latin-1'))
    elif cmd == 'info': print(req(0x06).decode('latin-1'))
    elif cmd == 'reboot': print('back after %d s' % reboot())
    elif cmd == 'exec' and ks13():
        rc, out = exec13(a[1], int(a[2]) if len(a) > 2 else 60)
        print('rc', rc); sys.stdout.write(out)
    elif cmd == 'exec':
        b = req(0x02, struct.pack('>H', int(a[2]) if len(a) > 2 else 60) + a[1].encode('latin-1'))
        print('rc', struct.unpack('>I', b[:4])[0]); sys.stdout.write(b[4:].decode('latin-1'))
    elif cmd == 'menus': print(req(0x0F, (a[1] if len(a) > 1 else '').encode('latin-1')).decode('latin-1'))
    elif cmd == 'uitree': print(req(0x0D).decode('latin-1'))
    elif cmd == 'requesters':
        for r in requesters(): print(describe_requester(r))
    elif cmd == 'ui': print(req(0x0E, '\t'.join(a[1:]).encode('latin-1')).decode('latin-1'))
    elif cmd == 'rexx':
        b = req(0x12, a[1].encode('latin-1')); print('rc', struct.unpack('>I', b[:4])[0], b[4:].decode('latin-1'))
    elif cmd == 'get': open(a[2], 'wb').write(req(0x03, a[1].encode('latin-1')))
    elif cmd == 'put':
        put(a[1], a[2])
    elif cmd == 'screens':
        b = req(0x0A); print(b.hex())
    elif cmd == 'shot':
        sq = '--square' in a
        a = [x for x in a if x != '--square']
        w, h, rows = grab(tuple(map(int, a[2:6])) if len(a) >= 6 else None)
        png(a[1], w, h, rows); print(a[1], w, h)
        if sq:   # a second copy, name.square.png; the raw shot above stays the pixel-measuring grid
            sw, sh, srows = square_rows(w, h, rows)
            sp = a[1][:-4] + '.square.png' if a[1].endswith('.png') else a[1] + '.square.png'
            png(sp, sw, sh, srows); print(sp, sw, sh)
    elif cmd == 'key':
        # a raw key code (hex) and qualifier (hex): down, then up
        code, qual = int(a[1], 16), int(a[2], 16) if len(a) > 2 else 0
        key(code, qual)
    elif cmd == 'type': req(0x08, bytes([4]) + a[1].encode('latin-1'))
    elif cmd == 'gclick':
        # the gadget with id (or role, 'sys:close') a[2] in the window whose title contains a[1], clicked at its middle
        tree = req(0x0D).decode('latin-1').splitlines()
        win = None
        ordinal = ordinal_address(a[2])   # 'string:2': the 2nd string gadget of the window
        seen = 0
        for line in tree:
            f = line.split()
            if line.startswith('W ') and a[1].lower() in line.lower():
                win = f[1]
            elif win is not None and line.startswith('W '):
                win = None
            elif win is not None and line.startswith('G ') and ordinal:
                if f[5].lower() != ordinal[0]: continue
                seen += 1
                if seen != ordinal[1]: continue
                x, y = int(f[2]), int(f[3]); w, h = map(int, f[4].split('x'))
                cx, cy = x + w // 2, y + h // 2
                click_px(cx, cy)
                print('click at %d,%d' % (cx, cy)); return
            elif win is not None and line.startswith('G ') and a[2].lower() in (f[1].lower(), f[5].lower()):
                x, y = int(f[2]), int(f[3]); w, h = map(int, f[4].split('x'))
                cx, cy = x + w // 2, y + h // 2
                click_px(cx, cy)
                print('click at %d,%d' % (cx, cy)); return
        raise SystemExit('no matching gadget')
    elif cmd == 'open':
        new = open_window(a[1] if len(a) > 1 else 'SYS:System/UP-Term')
        if not new: raise SystemExit('open: no new window appeared')
        for w in new: print('window %s task %s at %s,%s %sx%s' % (w.get('title'), w.get('task'), w['left'], w['top'], w['width'], w['height']))
    elif cmd == 'long':
        with paths.long_run(): rc = long(a[1], int(a[2]) if len(a) > 2 else 3600, a[3] if len(a) > 3 else 'ami long')
        if rc is None: raise SystemExit('long: %s did not finish (its window on the Amiga shows why)' % a[1])
        print('rc', rc)
    else: raise SystemExit(__doc__)

def require_target():
    # the command line must name its machine: with neither set it would silently drive local rig 1 (a session meaning the
    # A1200 wrote its files there). Imports of ami keep the 127.0.0.1 / rig 1 default.
    if not (os.environ.get('AMI_HOST') or os.environ.get('UPTERM_RIG')):
        sys.stderr.write('ami.py: set UPTERM_RIG or AMI_HOST first, e.g. UPTERM_RIG=7 for a rig, or AMI_HOST=192.168.0.74 for the A1200\n')
        raise SystemExit(2)


if __name__ == '__main__':
    require_target()
    main(sys.argv[1:])
