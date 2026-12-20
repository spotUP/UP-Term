#!/usr/bin/env python3
"""patina_oldname_rig.py -- installing Winner over its first name Amarchy (UP-Term 1.1 and older) on a rig.

Plants what UP-Term 1.1 left (a real, running Amarchy binary, its icons, data, startup blocks and settings), installs
Winner with the install.dos under test, and reads the result back. Four runs:
  shell   Execute install.dos from the AmigaDOS Shell
  upkg    the same script from the .ipk, as upkg runs it (its postinst, under UP-Term's shell)
  held    like shell, with S:Startup-Sequence held open by another process (a boot shell that never ends does that)
  keep    ENVARC:Patina already has settings: the old drawer stays and those prefs are untouched

  UPTERM_RIG=9 patina_oldname_rig.py <old Amarchy binary> <install.dos under test> [shell|upkg|held|keep ...]
Needs the kit of `make dist-full` in this checkout, and a rig that is up. The caller stops the rig.
"""
import gzip, io, os, pathlib, shutil, sys, tarfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import paths
import pkgs
import ami
import install_rig as ir
import upkg_rig

PACKAGES = ir.ROOT / 'build/dist-full/up-term/Packages'
BLOCK = ';BEGIN %s\nAssign >NIL: UP-Term: EXISTS\nIf NOT WARN\n  Run >NIL: UP-Term:bin/%s\nEndIf\n;END %s\n'
US = ('; mine before\n' + BLOCK % ('UP-Term Amarchy', 'Amarchy', 'UP-Term Amarchy') + '; mine between\n'
      + BLOCK % ('UP-Term Amarchy index', 'amarchy-index', 'UP-Term Amarchy index')
      + BLOCK % ('Amarchy-Flat', 'amarchy-flat BOOT', 'Amarchy-Flat')
      + BLOCK % ('Amarchy-Pens', 'amarchy-flat PENS', 'Amarchy-Pens') + '; mine after\n')
SS = '; mine in the sequence\n' + BLOCK % ('Amarchy-Flat', 'amarchy-flat BOOT', 'Amarchy-Flat')
PREFS = '; Amarchy preferences\n[profile default]\namarchy-menu-font = Vera Mono:14\namarchy-gui-theme = hackerman\n'
BAR = '; bar of Amarchy\nmodules-left = menu\non-click = amarchy-menu apps\n'
PROGRAMS = ('Amarchy', 'amarchy-menu', 'amarchy-gui', 'amarchy-index', 'amarchy-flat', 'amarchy-icons')


def text(path):
    return ami.read_file(path).decode('latin-1')


def up(name):
    return ir.run('Status >T:oldname.st COM=%s' % name)[0] == 0 and ami.read_file('T:oldname.st').strip() != b''


def put(path, data):
    tmp = paths.RIG / 'oldname.tmp'
    tmp.write_bytes(data if isinstance(data, bytes) else data.encode('latin-1'))
    ami.put(str(tmp), path)


def plant(old, keep):
    ir.run('UP-Term:bin/Winner >NIL: QUIT')
    time.sleep(3)
    ir.run('Delete >NIL: UP-Term:bin/Winner UP-Term:bin/patina-menu UP-Term:bin/patina-index QUIET')
    for d in ('ENVARC:Winner', 'ENV:Winner', 'ENVARC:Patina', 'ENV:Patina', 'ENVARC:Amarchy', 'ENV:Amarchy', 'UP-Term:Amarchy'):
        ir.run('Delete >NIL: %s ALL QUIET FORCE' % d)
    for d in ('ENVARC:Amarchy', 'ENV:Amarchy', 'ENVARC:Amarchy/pending-revert.d', 'UP-Term:Amarchy',
              'UP-Term:Amarchy/Themes', 'UP-Term:Amarchy/Icons'):
        ir.run('MakeDir %s' % d)
    put('UP-Term:bin/Amarchy', old)
    for p in PROGRAMS[1:]:
        put('UP-Term:bin/' + p, 'stub')
    for f in ('SYS:WBStartup/Amarchy.info', 'SYS:WBStartup/amarchy-index.info', 'UP-Term:Amarchy/Themes/x', 'UP-Term:Amarchy/Icons/y',
              'ENVARC:Amarchy/apps', 'ENVARC:Amarchy/pending-revert.d/z'):
        put(f, 'stub')
    put('ENVARC:Amarchy/prefs', PREFS)
    put('ENVARC:Amarchy/bar.conf', BAR)
    put('ENVARC:Amarchy/mine', 'own file\n')
    if keep:
        ir.run('MakeDir ENVARC:Patina')
        put('ENVARC:Patina/prefs', 'patina-gui-theme = mine\n')


def repacked(script):
    """upkg-winner's .ipk with its install.dos replaced."""
    src = next(PACKAGES.glob('upkg-winner_*.ipk'))
    out = ir.VTC / 'oldname.ipk'
    members = []
    for name, data in pkgs.split_ar(src.read_bytes()):
        if name.startswith('data.tar'):
            buf = io.BytesIO()
            hit = 0
            with tarfile.open(fileobj=io.BytesIO(data)) as inner, tarfile.open(fileobj=buf, mode='w', format=tarfile.GNU_FORMAT) as dst:
                for i in inner.getmembers():
                    body = inner.extractfile(i).read() if i.isfile() else None
                    if i.name.endswith('/Files/install.dos'):
                        body, hit = script, hit + 1
                        i.size = len(body)
                    dst.addfile(i, io.BytesIO(body) if body is not None else None)
            if hit != 1:
                raise SystemExit('patina_oldname_rig: %d install.dos in %s' % (hit, src))
            data = gzip.compress(buf.getvalue())
        members.append((name, data))
    out.write_bytes(pkgs._ar(members))
    return out


def case(mode, old, script, us0, ss0):
    print('--- ' + mode)
    plant(old, mode == 'keep')
    put('S:User-Startup', us0 + US)
    put('S:Startup-Sequence', ss0 + SS)
    ir.run('Run >NIL: <NIL: UP-Term:bin/Amarchy')
    time.sleep(6)
    ir.check(up('Amarchy') or up('UP-Term:bin/Amarchy'), mode + ': the old Amarchy runs before the install')
    if mode == 'upkg':
        repacked(script)
        (ir.VTC / 'runoldname').write_text('UP-Term:bin/upkg install --force-reinstall VTC:oldname.ipk\n')
    else:
        tree = ir.VTC / 'oldname'
        shutil.rmtree(tree, ignore_errors=True)
        shutil.copytree(ir.ROOT / 'build/dist/upkg-winner', tree)
        (tree / 'Files/install.dos').write_bytes(script)
        (ir.VTC / 'runoldname').write_text('Execute VTC:oldname/Files/install.dos VTC:oldname/Files\n')
    if mode == 'held':
        ir.run('Delete >NIL: S:Startup-Sequence.in-use QUIET')
        ir.run('Run >NIL: <NIL: UP-Term:bin/vsh -c "exec 3<S:Startup-Sequence; sleep 180"')
        time.sleep(3)
        rc, out = ir.run('Copy S:Startup-Sequence T:oldname.ss QUIET')
        rc, out = ir.run('Copy T:oldname.ss S:Startup-Sequence QUIET')
        ir.check(rc >= 5 and 'in use' in out, 'held: a plain Copy onto S:Startup-Sequence fails', '%d %s' % (rc, out))
    t = time.time()
    rc, out = ir.run_long('runoldname', 600)
    print('install rc %d, %d s\n%s' % (rc, time.time() - t, out.strip()[-700:]))
    ir.check(rc < 10, mode + ': the install ends well', str(rc))
    ir.check(not up('Amarchy') and not up('UP-Term:bin/Amarchy'), mode + ': the old Amarchy has ended')
    u, s = text('S:User-Startup'), text('S:Startup-Sequence')
    ir.check('marchy' not in u, mode + ': no Amarchy block in S:User-Startup', u[-600:])
    ir.check(all(x in u for x in ('; mine before', '; mine between', '; mine after')) and u.startswith(us0.rstrip('\n')),
             mode + ': the other lines of S:User-Startup stay', u[-600:])
    ir.check('marchy' not in s and '; mine in the sequence' in s and s.startswith(ss0.rstrip('\n')), mode + ': S:Startup-Sequence the same', s[-400:])
    left = [p for p in ['UP-Term:bin/' + p for p in PROGRAMS] + ['SYS:WBStartup/Amarchy.info', 'SYS:WBStartup/amarchy-index.info', 'UP-Term:Amarchy']
            if upkg_rig.exists(p)]
    ir.check(not left, mode + ': the old programs, icons and data are gone', ' '.join(left))
    ir.check(upkg_rig.exists('UP-Term:bin/Winner') and upkg_rig.exists('SYS:WBStartup/Winner.info'), mode + ': Winner is there')
    if mode == 'keep':
        ir.check(text('ENVARC:Patina/prefs') == 'patina-gui-theme = mine\n', 'keep: Patina\'s own prefs are untouched')
        ir.check(text('ENVARC:Amarchy/prefs') == PREFS, 'keep: the old settings drawer stays')
        return
    for d in ('ENVARC:', 'ENV:'):
        for f in ('prefs', 'bar.conf'):
            ir.check(text(d + 'Winner/' + f) == text(d + 'Patina/' + f), mode + ': %sWinner/%s is a copy of Patina\'s' % (d, f))
        ir.check(text(d + 'Patina/prefs') == PREFS.replace('amarchy', 'patina').replace('Amarchy', 'Patina'), mode + ': %sPatina/prefs is the old one, keys renamed' % d,
                 text(d + 'Patina/prefs'))
        ir.check('patina-menu apps' in text(d + 'Patina/bar.conf') and 'marchy' not in text(d + 'Patina/bar.conf'),
                 mode + ': %sPatina/bar.conf is the old one' % d, text(d + 'Patina/bar.conf'))
        ir.check(not upkg_rig.exists(d + 'Amarchy'), mode + ': %sAmarchy is gone' % d)
    ir.check(text('ENVARC:Patina/mine') == 'own file\n', mode + ': a file of the user moves along')
    ir.check(not upkg_rig.exists('ENVARC:Patina/pending-revert.d'), mode + ': the crash marker does not move')


def main(argv):
    old, script = pathlib.Path(argv[0]).read_bytes(), pathlib.Path(argv[1]).read_bytes()
    with paths.rig_lock():
        upkg_rig.ensure_base(upkg_rig.must)
        # upkg-winner depends on it: upkg's own record counts, not files another installer left on the disk
        if 'upkg-patina' not in ir.run('UP-Term:bin/upkg list-installed upkg-patina')[1]:
            shutil.copy(next(PACKAGES.glob('upkg-patina_*.ipk')), ir.VTC / 'oldflat.ipk')
            (ir.VTC / 'runoldflat').write_text('UP-Term:bin/upkg install VTC:oldflat.ipk\n')
            print('upkg-patina rc %d %s' % (lambda r: (r[0], r[1].strip()[-300:]))(ir.run_long('runoldflat', 900)))
        # a run that died with the machine left its planted lines: they are not the rig's own
        us0, ss0 = (''.join(l for l in text(p).replace(x, '').splitlines(True) if not l.startswith('; mine'))
                    for p, x in (('S:User-Startup', US), ('S:Startup-Sequence', SS)))
        try:
            for mode in argv[2:] or ('shell', 'upkg', 'held', 'keep'):
                case(mode, old, script, us0, ss0)
        finally:
            put('S:User-Startup', us0)
            put('S:Startup-Sequence', ss0)
    print('patina_oldname_rig: passed %d of %d' % (ir.passed, ir.total))
    return ir.passed != ir.total


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
