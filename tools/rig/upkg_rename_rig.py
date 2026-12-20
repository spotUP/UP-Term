#!/usr/bin/env python3
"""upkg_rename_rig.py -- the package rename up-* -> upkg-* (dist/package-renames.txt) on a rig, from the released
v1.3.1 files to this checkout's build.

  upgrade          the released base and the upkg in it, six released packages from the released feed, then the feed
                   becomes build/ipk: `upkg update`, `upkg upgrade`. Only new names in the status file and the record
                   drawers, Winner in place of Patina, nano and zip run, a second `upkg upgrade` changes nothing
  installer-shell  the released base, up-flat.lha and up-patina.lha through install.dos, then the new look and the new
                   Winner the same way, in the AmigaDOS Shell
  installer-vsh    the same, the new ones through vsh's Execute
  nostack          this build's base, then the full kit's Install-Packages with no TCP/IP stack: upkg-uhc skipped with
                   its message, every other package in, upkg-dopus last. full_kit_rig.py always has a stack and checks
                   neither the message nor the order
                   shortcut: FS-UAE's bsdsocket stays, only the kit's tcpprobe is swapped for a failing command, so a
                   package that goes online unasked is not seen here; start a rig without bsdsocket to see that
                   shortcut: upkg-dopus itself is not installed (its window waits for a person); its place is read from
                   the script

--old DIR holds the released files: every .ipk, Packages, up-term.lha, up-flat.lha, up-patina.lha. Every case but nostack
needs it. The released cases also run on the released vsh (VTC:vsh and GG:bin/sh), as on a user's Amiga; this build's is
put back at the end. upkg's config is VTC:upkg-rename.conf (a Mac drawer, not T:).
Each case starts from a clean base: the rig's UP-Term drawer, SYS:Flat, ENVARC:upkg and Patina's and Winner's settings are deleted.
Nothing of that comes back and the last case's install stays on the rig; the caller stops the rig.
Needs: make dist dist-ipk dist-full, and a rig that is up. Resumable (RULES section 6a), verdicts in
paths.REPORTS/upkg_rename.

  UPTERM_RIG=9 upkg_rename_rig.py --old DIR                  every case not yet passed with these files
  UPTERM_RIG=9 upkg_rename_rig.py --old DIR --only upgrade   named cases (repeat it), even when they passed
  ... --failed | --force | --list                            as upkg_rig.py
"""
import pathlib, re, shutil, subprocess, sys, tempfile, time
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import paths  # before ami: it sets the agent port of UPTERM_RIG
import ami
import full_kit_rig
import install_rig as ir
import pkgs
import upkg_rig
import verdicts

VTC = ir.VTC
OUT = paths.REPORTS / 'upkg_rename'
CASES = ['upgrade', 'installer-shell', 'installer-vsh', 'nostack']
# no up-uhc: its install fetches over https with aget, which a rig does not have (the A1200 is its check)
OLD_PKGS = ['up-flat', 'up-patina', 'up-claude', 'up-nano', 'up-zip', 'up-fzy']
CLAUDE_REMOTE = 'rig.local 2323'   # the answer to up-claude's question; the upgrade must keep it
WINNER_FILES = ['Winner', 'patina-menu', 'patina-index', 'amnotify', 'AmTile']
SETTINGS = ['SYS:Flat', 'ENVARC:upkg', 'ENVARC:Patina', 'ENV:Patina', 'ENVARC:Winner', 'ENV:Winner', 'ENVARC:Claude', 'ENV:Claude']
STARTS = ['Patina.info', 'Winner.info', 'patina-index.info']


# --- pure parts (tests/test_rig_fixtures.py) ---------------------------------------------------------------

def old_names_in(names):
    """The names that are a package's old one: named in dist/package-renames.txt, or any other up-* but the base's."""
    old = {o.lower() for r in pkgs.rows() for o in pkgs.old_names(r['archive'])}
    return [n for n in names if n.lower() in old or (n.lower().startswith('up-') and n.lower() != 'up-term')]


def new_name(old):
    return next(r['archive'] for r in pkgs.rows() if old in pkgs.old_names(r['archive']))


def running(status, name):
    """How many processes of `Status` output were loaded from a program called `name`, whatever its drawer."""
    return len(re.findall(r'Loaded as command:[ \t]+(?:\S*[:/])?%s[ \t\r]*$' % re.escape(name), status, re.M | re.I))


def order_problem(script):
    """None when the Install-Packages text names upkg-dopus last, after its [INFO] line, else what is wrong."""
    lines = [l for l in script.splitlines() if l.strip()]
    names = [m.group(2) for m in map(full_kit_rig.LINE.match, lines) if m]
    if not names or names[-1] != 'upkg-dopus' or not full_kit_rig.LINE.match(lines[-1]):
        return 'the last line does not install upkg-dopus: %s' % lines[-1:]
    if '[INFO] upkg-dopus last' not in lines[-2]:
        return 'no [INFO] line before upkg-dopus: %s' % lines[-2]
    return None


# --- the rig side ------------------------------------------------------------------------------------------

def names(drawer):
    rc, out = ir.run('List %s LFORMAT "%%s"' % drawer)
    return out.split() if rc == 0 else []


def records():
    return names('UP-Term:pkg') + names('ENVARC:upkg')


def packages():
    """{name: (version, install time)} of the status file."""
    return {p['Package']: (p.get('Version'), p.get('Installed-Time')) for p in upkg_rig.parse_packages(upkg_rig.status_text())}


def startup_lines():
    return re.findall(r'^.*bin/(?:Patina|Winner)\s*$', ami.read_file('S:User-Startup').decode('latin-1'), re.M)


def start(ck, name):
    """`name` started as WBStartup would, unless the install already did: exactly one runs."""
    if not running(ir.run('Status')[1], name):
        ir.run('Run >NIL: <NIL: UP-Term:bin/%s' % name)
        time.sleep(8)
    n = running(ir.run('Status')[1], name)
    ck(n == 1, 'one %s runs' % name, '%d' % n)


def clean_base(ck, kit, released):
    """The base of `kit` on the rig with nothing of an earlier install: ensure_base() reinstalls it when VERSIONS is gone."""
    # first: a Patina that quits may write its settings. stop_base_programs asks the WINNER port, a released Patina has PATINA
    ir.run('SYS:Rexxc/rx >NIL: "ADDRESS PATINA \'QUIT\'"')
    upkg_rig.stop_base_programs()
    ir.run('Assign >NIL: Flat: REMOVE')   # it locks SYS:Flat
    for d in SETTINGS:
        ir.run('Delete >NIL: %s ALL QUIET FORCE' % d)
    for f in STARTS:
        ir.run('Delete >NIL: SYS:WBStartup/%s QUIET' % f)
    if ir.run('Assign >NIL: UP-Term: EXISTS')[0] == 0:
        ir.run('Delete >NIL: UP-Term:VERSIONS QUIET')
    was = ir.KIT, ir.stale_kit
    try:
        ir.KIT = kit
        if released:   # it compares a kit with this checkout's dist/, which a released one never equals
            ir.stale_kit = lambda kit=None: None
        upkg_rig.ensure_base(upkg_rig.must)
    finally:
        ir.KIT, ir.stale_kit = was
    if released:
        import rig
        for src, dst in rig.program_pairs(VTC, ir.ROOT / 'build/amiga'):   # the places put_vsh() fills
            if src.name == 'vsh' and (dst == VTC / 'vsh' or dst.is_file()):
                shutil.copyfile(kit / 'Files/vsh', dst)
    ck(ami.read_file('UP-Term:VERSIONS') == (kit / 'Files/VERSIONS').read_bytes(), 'setup: the base on the rig is %s' % kit)


def winner_state(ck, startup):
    """What both upgrade ways must leave. startup: startup_lines() before the new packages."""
    old = old_names_in(records())
    ck(not old, 'record drawers hold only new names', ' '.join(old))
    for p in ('flat', 'winner'):
        rec = pkgs.get(p, 'record') + '/VERSIONS'
        ck(upkg_rig.exists(rec), '%s is there' % rec)
    ck(not upkg_rig.exists('UP-Term:bin/Patina'), 'UP-Term:bin/Patina is gone')
    gone = [f for f in WINNER_FILES if not upkg_rig.exists('UP-Term:bin/' + f)]
    ck(not gone, "Winner's files are in UP-Term:bin", 'missing: ' + ' '.join(gone))
    icons = [n for n in names('SYS:WBStartup') if n.lower() in ('patina.info', 'winner.info')]
    ck([n.lower() for n in icons] == ['winner.info'], 'SYS:WBStartup starts Winner and not Patina', ' '.join(icons))
    now = startup_lines()
    ck(now == startup, 'S:User-Startup gained no second start of Winner', ' | '.join(now))
    ck(not running(ir.run('Status')[1], 'Patina'), 'the old Patina has ended')
    start(ck, 'Winner')


def case_upgrade(ck, rel, old):
    kit = old.kit('up-term')
    clean_base(ck, kit, True)
    (VTC / 'upkg-rename.conf').write_text(upkg_rig.conf_for((kit / 'Files/upkg.conf').read_text(), rel.url))
    rel.set(old.dir)
    rc, out = upkg_rig.upkg('rnupdold', 'update')
    ck(rc == 0, 'setup: upkg update from the released feed', out[-300:])
    (VTC / 'rename.answers').write_text('REMOTE=%s\n' % CLAUDE_REMOTE)
    for p in OLD_PKGS:
        answers = ' --answers VTC:rename.answers' if p == 'up-claude' else ''
        rc, out = upkg_rig.upkg('rninst', 'install %s%s' % (p, answers), 1800)
        ck(rc == 0 and p in packages(), 'setup: upkg install %s' % p, out[-400:])
    start(ck, 'Patina')
    startup = startup_lines()

    rel.set()
    rc, out = upkg_rig.upkg('rnupd', 'update')
    ck(rc == 0, 'upkg update from the new feed', out[-300:])
    rc, out = upkg_rig.upkg('rnupg', 'upgrade', 3600)
    print(out[-3000:])
    ck(rc == 0, 'upkg upgrade exit 0', out[-400:])
    have = packages()
    left = old_names_in(have)
    ck(not left, 'the status file holds only new names', ' '.join(left))
    feed = {p['Package']: p['Version'] for p in upkg_rig.parse_packages((ir.ROOT / 'build/ipk/Packages').read_text())}
    for p in map(new_name, OLD_PKGS):
        ck(have.get(p, ('',))[0] == feed[p], '%s %s is installed' % (p, feed[p]), str(have.get(p)))
    kept = ami.read_file('ENVARC:Claude/remote').decode('latin-1')
    ck(CLAUDE_REMOTE in kept, 'the address given to up-claude is kept', kept)
    winner_state(ck, startup)
    for name, args, sentinel in (('nano', '--version', 'GNU nano'), ('zip', '-h', 'Zip 3.0')):
        rc, out = ir.run_slow('rnrun', 'UP-Term:bin/%s %s' % (name, args), 300)
        ck(sentinel in out, '%s runs' % name, out[-300:])

    was = records()
    rc, out = upkg_rig.upkg('rnupg2', 'upgrade', 3600)
    ck(rc == 0 and not re.search(r'^(Installing|Upgrading|Removing|Configuring)\b', out, re.M), 'a second upkg upgrade does nothing', out[-400:])
    ck(packages() == have and records() == was, 'the second upgrade leaves status and records as they were')


def execute(mode, tag, drawer):
    """VTC:<drawer>'s install.dos, as the Installer runs it, from the AmigaDOS Shell or from vsh: (rc, output)."""
    line = 'Execute VTC:%s/Files/install.dos VTC:%s/Files\n' % (drawer, drawer)
    if mode == 'shell':
        (VTC / tag).write_text(line)
        return ir.run_long(tag, 1200)
    (VTC / (tag + '.sh')).write_text(line + 'echo "[exit $?]"\n')
    rc, out = ir.run_slow(tag, 'VTC:vsh VTC:%s.sh' % tag, 1200)
    m = re.search(r'\[exit (\d+)\]', out)
    return (int(m.group(1)) if m else 1000 + rc), out


def case_installer(ck, old, mode):
    clean_base(ck, old.kit('up-term'), True)
    for p in ('up-flat', 'up-patina'):
        shutil.rmtree(VTC / ('kit-' + p), ignore_errors=True)
        shutil.copytree(old.kit(p), VTC / ('kit-' + p))
        rc, out = execute('shell', 'rnold', 'kit-' + p)
        ck(rc < 10 and p in records(), 'setup: %s.lha installed, its record is there' % p, '%d %s' % (rc, out[-400:]))
    start(ck, 'Patina')
    startup = startup_lines()
    for p in ('flat', 'winner'):   # the look first: Winner needs it
        ir.stage_addon(p)
        rc, out = execute(mode, 'rnnew', 'kit-' + p)
        ck(rc < 10 and 'needs Flat' not in out, '%s: install.dos of %s ends well' % (mode, ir.archive(p)), '%d %s' % (rc, out[-400:]))
    winner_state(ck, startup)


def case_nostack(ck):
    text = (full_kit_rig.FULL / 'Install-Packages').read_text()
    prob = order_problem(text)
    ck(not prob, 'upkg-dopus comes last', prob or '')
    clean_base(ck, ir.KIT, False)
    kit, logs = VTC / 'distkit', VTC / 'fk'
    shutil.rmtree(logs, ignore_errors=True)
    logs.mkdir()
    (logs / 'info').write_text('')
    shutil.copytree(full_kit_rig.FULL / 'Packages', kit / 'Packages', dirs_exist_ok=True)
    script, wanted = full_kit_rig.instrumented(text)
    # an Execute'd script's words do not reach a redirection: its [INFO] lines go to a file themselves
    (kit / 'Install-Packages').write_text(script.replace('Echo "[INFO]', 'Echo >>VTC:fk/info "[INFO]'))
    # Which without its argument fails, as the probe does when no bsdsocket.library opens
    ir.run('Delete >NIL: VTC:distkit/Files/tcpprobe QUIET')
    ir.run('Copy >NIL: C:Which VTC:distkit/Files/tcpprobe')
    rc, _ = ir.run('VTC:distkit/Files/tcpprobe >NIL:')
    if rc < 5 or not (kit / 'Files/tcpprobe').exists():
        raise SystemExit('the stand-in for tcpprobe returned %d: it does not say "no stack"' % rc)
    (VTC / 'rnnostack').write_text('CD VTC:distkit\nExecute Install-Packages\n')
    rc, out = ir.run_long('rnnostack', 5400)
    ck(rc < 10, 'Install-Packages ends well', '%d %s' % (rc, out[-400:]))
    info = (logs / 'info').read_text(errors='replace').splitlines()
    ck(len(info) == 2 and info[0].startswith('[INFO] upkg-uhc skipped') and 'no running TCP/IP stack' in info[0]
       and info[1].startswith('[INFO] upkg-dopus last'), 'the uhc message, then the dopus one, and no other', ' | '.join(info))
    have = packages()
    ck('upkg-uhc' not in have and not (logs / 'upkg-uhc.rc').exists(), 'upkg-uhc was not tried')
    missing = [p for p in wanted if p != 'upkg-uhc' and p not in have]
    ck(not missing, 'every other package is installed', ' '.join(missing))


# --- the run -----------------------------------------------------------------------------------------------

class Released:
    """The released files in `dir`; kit(name) is <name>.lha unpacked, once."""

    def __init__(self, dir):
        self.dir = dir
        self.tmp = pathlib.Path(tempfile.mkdtemp(prefix='upkgrename'))

    def kit(self, name):
        to = self.tmp / name
        if not to.exists():
            to.mkdir()
            subprocess.run(['lha', 'xqw=%s' % to, str(self.dir / (name + '.lha'))], check=True, stdout=subprocess.DEVNULL)
        return to / name

    def close(self):
        shutil.rmtree(self.tmp, ignore_errors=True)


def needs(case, old):
    """The files a case reads: they must be there, and a change in one voids its verdict."""
    released = [old / f for f in ('Packages', 'up-term.lha', 'up-flat.lha', 'up-patina.lha')] if old else []
    if case == 'nostack':
        return [ir.KIT / 'Files/VERSIONS', full_kit_rig.FULL / 'Install-Packages', full_kit_rig.FULL / 'Packages/Packages']
    if case == 'upgrade':
        return released + [ir.ROOT / 'build/ipk/Packages']
    return released + [ir.kit_dir(p) / 'Files' / f for p in ('flat', 'winner') for f in ('install.dos', 'VERSIONS')]


def run_case(case, rel, old):
    ck = verdicts.Checks()
    if case == 'upgrade':
        case_upgrade(ck, rel, old)
    elif case == 'nostack':
        case_nostack(ck)
    else:
        case_installer(ck, old, case.split('-')[1])
    print('upkg_rename_rig %s: passed %d of %d' % (case, ck.passed, ck.total))
    return not ck.failed, '; '.join(ck.failed) or 'all %d checks' % ck.total


def cli(argv):
    argv, dir = list(argv), None
    if '--old' in argv:
        i = argv.index('--old')
        if i + 1 >= len(argv):
            raise SystemExit('--old needs the drawer of the released files')
        dir = pathlib.Path(argv[i + 1]).resolve()
        del argv[i:i + 2]
    only, failed, force, lst = upkg_rig.parse_args(argv)
    store = verdicts.Store(OUT)
    if lst:
        for c in CASES:
            v = store.verdict(c)
            print('%-16s %s' % (c, v['verdict'] if v else 'not run'))
        return 0
    fp = lambda c: verdicts.fingerprint(pathlib.Path(__file__), *needs(c, dir))
    todo, skip = verdicts.select(store, CASES, fp, only, failed, force)
    for c, why in skip:
        print('[SKIP] %s: %s' % (c, why))
    if not todo:
        return 0
    for c, _ in todo:
        if c != 'nostack' and not dir:
            raise SystemExit('upkg_rename_rig: case %s needs --old DIR (the released files)' % c)
        gone = [str(f) for f in needs(c, dir) if not f.exists()]
        if gone:
            raise SystemExit('upkg_rename_rig: case %s needs %s' % (c, ' '.join(gone)))
        if c == 'upgrade' and 'Package: upkg-winner\n' not in (ir.ROOT / 'build/ipk/Packages').read_text():
            raise SystemExit('upkg_rename_rig: build/ipk is from before the rename: make dist-ipk')
    upkg_rig.CONF = 'VTC:upkg-rename.conf'
    with paths.rig_lock():
        rel, old = upkg_rig.Release(), Released(dir)
        try:
            for c, why in todo:
                print('upkg_rename_rig: case %s (%s)' % (c, why))
                try:
                    ok, detail = run_case(c, rel, old)
                except SystemExit as e:   # the agent, the rig or a setup step: not a verdict on the rename
                    print('[ABORT] %s: %s (no verdict written)' % (c, e))
                    return 2
                store.record(c, ok, detail, fp(c))
        finally:
            ir.put_vsh()
            rel.close()
            old.close()
            ir.show_close()
    bad = store.failed([c for c, _ in todo])
    print('upkg_rename_rig: %d of %d cases failed: %s' % (len(bad), len(todo), ' '.join(bad)))
    return 1 if bad else 0


if __name__ == '__main__':
    if '--help' in sys.argv or '-h' in sys.argv:
        print(__doc__)
        sys.exit(0)
    sys.exit(cli(sys.argv[1:]))
