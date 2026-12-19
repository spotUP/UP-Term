#!/usr/bin/env python3
"""upkg_install_all_rig.py -- `upkg install --all`, `upkg upgrade --all` and Shift+I / Shift+U in `upkg browse` on a rig
(upterm-ports PR 9, patch 0041). The entry points are typed commands and keys in a vsh window on the rig.

Feed: three fixture packages built here with tools/pkgs.py from a temp table and a temp staged tree:
  up-iaplain1, up-iaplain2   plain; their install.dos appends "<archive> <version> ans=-" to SYS:ia-log
  up-iaask                   interactive (Files/questions: ANS|string|...|<ENVARC:ia-colour|); install.dos appends
             "<archive> <version> ans=<ANS>" and keeps ANS in ENVARC:ia-colour, as the claude add-on keeps its address
Checks (verdicts are recorded in <out>/verdicts.json; a PASS is skipped on the next run, --force reruns all, --only N one):
  1 binaries   upkg and upkg-ui on the rig have the md5 of the build ($UPTERM_PORTS/build/sysroot/UP-Term/bin), upkg-ask that of dist/upkg-ask
  2 installall `upkg install --all` in a vsh window: the question is answered once by typing (ANS), then no further key;
               installed count = 3 and SYS:ia-log holds "up-iaask 1.0 ans=<typed>" once
  3 upgrade    up-iaask 1.1 in the feed: `upkg upgrade --all` upgrades 1 (up-iaask 1.1, answer kept in the log);
               up-iaask 1.2: plain `upkg upgrade` upgrades 1, answer kept; neither asks.
               up-iaask 1.3 with the recorded answer deleted: the question is asked again, Return takes the <PATH default
  4 browse     both iaplain 1.1 in the feed (the 1.0 ones are installed first when absent): Shift+U shows "Update all 2 add-ons?" default No (Return changes nothing), y upgrades;
               the count is that of `upkg list-upgradable`; all removed with the CLI, a new browse on its list: Shift+I shows "Install all 3 add-ons? Total download: <size>.", y installs all 3; footer hints
Needs: the kit of `make dist` (UPTERM_KIT), the ports checkout built (UPTERM_PORTS=<worktree>), UPTERM_RIG=<n>.
The script stops the rig at the end.

  UPTERM_RIG=<n> UPTERM_PORTS=<ports> UPTERM_KIT=<kit> upkg_install_all_rig.py [--out DIR] [--force] [--only N] [--rig-base]
"""
import argparse, hashlib, json, os, pathlib, re, shutil, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import paths
import ami
import install_rig as ir
import typewin
import vshwin
import upkg_rig
import upkg_browse_rig as ubr
import pkgs

PORTS = paths.ports()
BIN = PORTS / 'build/sysroot/UP-Term/bin'
TITLE = 'upkg-install-all'
LOG = 'SYS:ia-log'
KEPT = 'ENVARC:ia-colour'   # what the fixture's <PATH default reads
ANSWER = 'Green42'
OTHER = 'Blue77'   # typed if an UPGRADE asks again: the log then shows it was asked, and the earlier answer lost
P1, P2, ASK = 'up-iaplain1', 'up-iaplain2', 'up-iaask'
ALL = (P1, P2, ASK)
TABLE_HEAD = '# id  archive  version  needs-base  ixemul  record  handed  consumes  launch\n'
QUESTIONS = '# the fixture question\nANS|string|Which colour should the fixture use?|<%s|\n' % KEPT
UNINSTALL = 'FailAt 21\nDelete >NIL: "UP-Term:pkg/%(a)s" ALL QUIET\nEcho "%(a)s removed."\n'
INSTALL = ('.KEY DIR/A,ANS/K\n.BRA {\n.KET }\nFailAt 21\nCD "{DIR}"\nMakeDir >NIL: UP-Term:pkg UP-Term:pkg/%(a)s\n'
           'Copy payload UP-Term:pkg/%(a)s/payload CLONE QUIET\nCopy Uninstall UP-Term:pkg/%(a)s/Uninstall CLONE QUIET\n'
           'Copy VERSIONS UP-Term:pkg/%(a)s/VERSIONS CLONE QUIET\nCopy MANIFEST UP-Term:pkg/%(a)s/MANIFEST CLONE QUIET\n'
           'Echo "%(a)s %(v)s ans=%(ans)s" >>' + LOG + '\nEcho "%(a)s installed."\n')


def md5(path):
    return hashlib.md5(pathlib.Path(path).read_bytes()).hexdigest()


def make_feed(versions):
    """A temp build drawer with the fixtures staged at versions {archive: version}; returns the feed (ipk) drawer."""
    build = pathlib.Path(tempfile.mkdtemp(prefix='iafeed'))
    rows = []
    for a in ALL:
        i, v = a.replace('up-', ''), versions[a]
        files = build / 'dist' / a / 'Files'
        files.mkdir(parents=True)
        (files / 'payload').write_text('payload of %s\n' % a * 40)
        ans = '{ANS}' if a == ASK else '-'
        (files / 'install.dos').write_text(INSTALL % {'a': a, 'v': v, 'ans': ans} + ('Echo "{ANS}" >%s\n' % KEPT if a == ASK else ''))
        (files / 'Uninstall').write_text(UNINSTALL % {'a': a})
        (files / 'VERSIONS').write_text('%s %s fixture\n' % (a, v))
        (files / 'MANIFEST').write_text('pkg/%s\n' % a)
        if a == ASK:
            (files / 'questions').write_text(QUESTIONS)
        pkgs.SUMMARY[i] = 'install-all fixture %s' % a
        rows.append('%s  %s  %s  -  -  UP-Term:pkg/%s  -  vtcon  -\n' % (i, a, v, a))
    table = build / 'packages.txt'
    table.write_text(TABLE_HEAD + ''.join(rows))
    pkgs.ipk(build, table)
    pkgs.write_feed(build, table)
    return build


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', default=str(paths.REPORTS / 'upkg-install-all'))
    ap.add_argument('--force', action='store_true')
    ap.add_argument('--only', type=int, action='append')
    ap.add_argument('--rig-base', action='store_true', help="keep the rig's base, do not install the kit's; check 1 proves its upkg programs")
    a = ap.parse_args(argv)
    out = pathlib.Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    vfile = out / 'verdicts.json'
    done = json.loads(vfile.read_text()) if vfile.exists() and not a.force else {}
    note = ubr.note
    for need in (BIN / 'upkg', BIN / 'upkg-ui'):
        if not need.exists():
            raise SystemExit('upkg_install_all_rig: no %s' % need)
    ck = {}

    def check(name, ok, detail=''):
        ck[name] = bool(ok)
        done[name] = {'ok': bool(ok), 'detail': detail}
        vfile.write_text(json.dumps(done, indent=1))
        note('[%s] %s %s' % ('PASS' if ok else 'FAIL', name, detail))

    def window(label, want=None):
        for _ in range(3):   # clipboard reads can be stale
            t = typewin.screen_text('RAM:ia-screen.txt')
            if want is None or re.search(want, t):
                break
            time.sleep(2)
        note('window "%s":\n%s' % (label, t.rstrip()[-2500:]))
        return t

    def log_lines():
        rc, o = ir.run('Type %s' % LOG)
        return [l.strip() for l in o.split('\n') if l.strip()] if rc == 0 else []

    def installed():
        # the package revision (1.0-r1) is not part of the version compared
        return {n: re.sub(r'-r\d+$', '', v) for n, v in ((l.split(' - ')[0].strip(), l.split(' - ')[1].strip()) for l in
                                  upkg_rig.upkg('ia-li', 'list-installed', conf=False)[1].split('\n') if ' - ' in l) if n in ALL}

    def run_typed(cmd, sentinel, secs, answer=None):
        """Type cmd + a sentinel echo in the vsh window; wait for the sentinel; type `answer` when the question shows
        ('' takes the default with Return)."""
        typewin.typ('%s; echo "%s rc=$?"\r' % (cmd, sentinel))
        end, asked, t = time.time() + secs, False, ''
        while time.time() < end:
            time.sleep(6)
            ubr.requester_stop(cmd)
            t = typewin.screen_text('RAM:ia-screen.txt')
            if answer is not None and not asked and re.search(r'Which colou?r', t):
                asked = True
                note('question on screen:\n' + t.rstrip()[-500:])
                if answer:
                    for _ in range(10):
                        typewin.key(typewin.BS, wait=0.15)
                    typewin.typ(answer)
                typewin.key(typewin.RET, wait=1)
            if re.search(r'%s rc=\d+' % sentinel, t.replace('echo "%s rc=$?"' % sentinel, '')):
                break
        return t, asked

    def open_browse():
        typewin.typ('clear; upkg browse\r')
        time.sleep(8)
        ubr.requester_stop('upkg browse')
        t = window('browse list', 'up-ia')
        ubr.must('up-ia' in t and 'Install All' in t and not re.search(r'nstall all \d|pdate all \d', t), 'browse is on its list', t)
        return t

    def quit_browse():
        """Out of a result view and the browser, proved by the shell's own answer."""
        typewin.key(typewin.RET, wait=3)
        typewin.typ('q')
        time.sleep(3)
        typewin.typ('clear; echo BROWSE-OUT\r')
        time.sleep(3)
        t = window('after q', r'(?m)^BROWSE-OUT')
        ubr.must(re.search(r'(?m)^BROWSE-OUT', t) and 'Install All' not in t, 'q ends the browser', t)

    def remove_all():
        for p in ALL:
            if p in installed():
                upkg_rig.upkg('ia-prerm', 'remove %s' % p, conf=False)
        ubr.must(not installed(), 'the CLI removes the fixtures', repr(installed()))

    def finished(what, secs):
        """Wait for the closing line of a Shift+U / Shift+I run; a question on the way is answered. True when one was."""
        end, asked = time.time() + secs, False
        while time.time() < end:
            time.sleep(8)
            ubr.requester_stop(what)
            t = typewin.screen_text('RAM:ia-screen.txt')
            if not asked and re.search(r'Which colou?r', t):
                asked = True
                note('browse question:\n' + t.rstrip()[-500:])
                for _ in range(10):
                    typewin.key(typewin.BS, wait=0.15)
                typewin.typ(ANSWER)
                typewin.key(typewin.RET, wait=1)
            elif re.search(r'\[(OK|ERROR)\] upkg', t):
                break
        window('after ' + what)
        return asked

    def need(n):
        return (a.only and n in a.only) or (not a.only and not (done.get(KEYS[n]) or {}).get('ok'))
    KEYS = {1: 'binaries', 2: 'installall', 3: 'upgrade', 4: 'browse'}
    ck_names = {}

    feed = {x: '1.0' for x in ALL}
    builds = []
    cur = [None]
    orig_set = None

    def serve(rel, versions):
        b = make_feed(versions)
        builds.append(b)
        cur[0] = b / 'ipk'
        orig_set(cur[0])

    with paths.rig_lock():
        rel = upkg_rig.Release()
        orig_set = rel.set
        rel.set = lambda: orig_set(cur[0])   # ubr.setup serves with rel.set(): the fixture feed, not build/ipk
        st = ubr.State()
        ubr.UPKG = BIN / 'upkg'
        try:
            serve(rel, feed)
            ubr.setup(rel, st, base=not a.rig_base)
            for n in ('upkg', 'upkg-ui'):
                shutil.copy(BIN / n, ir.VTC / n)
                rc, o = ir.run('Copy VTC:%s UP-Term:bin/%s CLONE' % (n, n))
                ubr.must(rc == 0, 'Copy of %s' % n, o)
                ir.run('Protect UP-Term:bin/%s +rwed' % n)
            for n, want in (('upkg', md5(BIN / 'upkg')), ('upkg-ui', md5(BIN / 'upkg-ui')), ('upkg-ask', md5(ir.ROOT / 'dist/upkg-ask'))):
                back = ir.VTC / 'ia-back'    # the rig's copy, read back through the shared drawer
                back.unlink(missing_ok=True)
                rc, o = ir.run('Copy UP-Term:bin/%s VTC:ia-back CLONE' % n)
                ubr.must(rc == 0, 'read back %s' % n, o)
                check('1 %s on the rig is the current one (md5)' % n, md5(back) == want, '%s vs %s' % (want, md5(back)))
                back.unlink()
            note('upkg on the rig: ' + upkg_rig.upkg('ia-version', '--version', conf=False)[1].strip())
            note('installed before the run:\n' + upkg_rig.upkg('ia-li', 'list-installed', conf=False)[1].strip())
            ir.run('Delete >NIL: %s %s QUIET' % (LOG, KEPT))
            remove_all()
            rc, o = upkg_rig.upkg('ia-update', 'update', conf=False)
            ubr.must(rc == 0, 'upkg update', o)
            vshwin.open_vsh(TITLE, box='0/20/640/300')
            typewin._last_title = TITLE

            # 2: install --all
            if need(2):
                t, asked = run_typed('upkg install --all', 'IA1', 400, ANSWER)
                note('window after install --all:\n' + t.rstrip()[-900:])
                inst, lg = installed(), log_lines()
                note('installed %r log %r' % (inst, lg))
                check('2 question was shown once and answered by typing', asked)
                check('2 installed count = feed count 3', len(inst) == 3, repr(inst))
                check('2 recorded answer = typed', lg.count('%s 1.0 ans=%s' % (ASK, ANSWER)) == 1, repr(lg))
                check('2 no further question after the answer', len(re.findall(r'Which colou?r', t)) <= 2 and 'IA1 rc=0' in t.replace('"', ''), 'rc line')

            def seed(feed_versions):
                """Install the fixtures by name, the question answered by typing (does not depend on install --all)."""
                serve(rel, feed_versions)
                upkg_rig.upkg('ia-update', 'update', conf=False)
                remove_all()
                t, asked = run_typed('upkg install ' + ' '.join(ALL), 'IA0', 400, ANSWER)
                ubr.must(asked and installed() == feed_versions, 'the older fixtures are installed', t)

            # 3: upgrade --all, then plain upgrade
            if need(3):
                if installed() != feed or '%s 1.0 ans=%s' % (ASK, ANSWER) not in log_lines():   # --only 3, or check 2 failed
                    seed(feed)
                ir.run('Delete >NIL: %s QUIET' % LOG)
                for ver, cmd, tag in (('1.1', 'upkg upgrade --all', 'IA2'), ('1.2', 'upkg upgrade', 'IA3'), ('1.3', 'upkg upgrade', 'IA4')):
                    serve(rel, dict(feed, **{ASK: ver}))
                    rc, o = upkg_rig.upkg('ia-update', 'update', conf=False)
                    before = installed()
                    forgot = tag == 'IA4'
                    if forgot:
                        rc, o = ir.run('Delete UP-Term:pkg/upkg/info/%s.answered' % ASK)
                        ubr.must(rc == 0, 'the recorded answer is deleted', o)
                    t, asked = run_typed(cmd, tag, 300, '' if forgot else OTHER)
                    cmd += ' to ' + ver
                    after, lg = installed(), log_lines()
                    note('%s: before %r after %r log %r' % (cmd, before, after, lg))
                    changed = [p for p in ALL if before.get(p) != after.get(p)]
                    check('3 %s upgraded count = 1' % cmd, changed == [ASK] and after.get(ASK) == ver, 'changed %r now %r' % (changed, after.get(ASK)))
                    check('3 %s %s' % (cmd, 'asks the question that has no recorded answer' if forgot else 'asks nothing'), asked == forgot)
                    check('3 %s log has the kept answer' % cmd, ('%s %s ans=%s' % (ASK, ver, ANSWER)) in lg, repr(lg))

            # 4: browse
            if need(4):
                old = {P1: '1.0', P2: '1.0', ASK: '1.3'}
                if installed() != old:   # --only 4, or check 3 failed
                    seed(old)
                serve(rel, dict(old, **{P1: '1.1', P2: '1.1'}))
                upkg_rig.upkg('ia-update', 'update', conf=False)
                offered = ubr.listed('list-upgradable')
                check('4 the feed offers 2 updates (list-upgradable)', sorted(offered) == [P1, P2], repr(offered))
                t = open_browse()
                check('4 footer hints Install All / Update All', 'Install All' in t and 'Update All' in t, '')
                typewin.typ('U')
                time.sleep(3)
                t = window('Shift+U dialog', 'pdate all')
                m = re.search(r'Update all (\d+) add-on', t)
                check('4 Shift+U asks "Update all 2 add-ons?"', m and int(m.group(1)) == len(offered) == 2, m.group(0) if m else 'no match')
                typewin.key(typewin.RET, wait=3)   # default: No
                time.sleep(3)
                check('4 default is No (Return changes nothing)', installed() == old, repr(installed()))
                typewin.typ('U')
                time.sleep(3)
                window('Shift+U dialog again', 'pdate all')
                typewin.typ('y')
                finished('Update All', 240)
                inst = installed()
                check('4 Yes upgrades the 2 outdated', inst == dict(old, **{P1: '1.1', P2: '1.1'}), repr(inst))
                quit_browse()
                remove_all()
                ir.run('Delete >NIL: %s %s QUIET' % (LOG, KEPT))
                open_browse()
                typewin.typ('I')
                time.sleep(3)
                t = window('Shift+I dialog', 'nstall all')
                m = re.search(r'Install all (\d+) add-on\w*\? Total download: [\d.]+ (bytes|KB|MB)\.', t)
                check('4 Shift+I asks "Install all 3 add-ons? Total download: <size>."', m and m.group(1) == '3', m.group(0) if m else 'no match')
                ubr.must(not installed(), 'nothing is installed before Yes', repr(installed()))
                typewin.typ('y')
                asked = finished('Install All', 360)
                inst, lg = installed(), log_lines()
                check('4 Yes installs all 3', len(inst) == 3, repr(inst))
                check('4 browse recorded answer = typed', asked and ('%s 1.3 ans=%s' % (ASK, ANSWER)) in lg, repr(lg) + ' asked=%s' % asked)
                quit_browse()
        finally:
            for p in ALL:
                try:
                    upkg_rig.upkg('ia-cleanup', 'remove %s' % p, conf=False)
                except BaseException:
                    pass
            ir.run('Delete >NIL: %s %s QUIET' % (LOG, KEPT))
            ubr.teardown(rel, st)
            for b in builds:
                shutil.rmtree(b, ignore_errors=True)
    bad = [k for k, v in done.items() if not v['ok']]
    head = 'Verdict: %s (%d of %d checks)' % ('FAIL' if bad else 'PASS', len(done) - len(bad), len(done))
    (out / 'report.md').write_text(head + '\n\n' + '\n'.join(ubr.LOG) + '\n')
    print(head)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
