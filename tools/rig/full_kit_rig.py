#!/usr/bin/env python3
"""full_kit_rig.py -- the offline kit of `make dist-full` on a rig: its base, then every add-on line of its own
Install-Packages, then each installed version against the kit (FULL-LATEST-A1200, 2026-12-19).

The run uses a copy of Install-Packages with two changes: each `upkg install` line writes its output and return code to
VTC:fk/ (FailAt 21 hides them otherwise), and upkg-dopus is left out (its Installer window waits for a person).
Checks, per package: return code below 10, `upkg list-installed` shows the feed's version, and the VERSIONS in the record
drawer equals the one in the .ipk's kit. upkg-uhc may be skipped: it needs a TCP/IP stack and LhA.
Needs: make dist, make dist-full in this checkout. The caller stops the rig.

  UPTERM_RIG=9 full_kit_rig.py [--selftest]
"""
import os, pathlib, re, shutil, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import paths
import ami
import install_rig as ir
import pkgs
import upkg_rig

FULL = ir.ROOT / 'build/dist-full/up-term'
LINE = re.compile(r'^\s*UP-Term:bin/upkg install Packages/(([^_]+)_\S+)$')
SKIP = ('upkg-dopus',)


def instrumented(text):
    """(script, archives): Install-Packages with a log and a return code per package, SKIP left out."""
    out, names = [], []
    for line in text.splitlines():
        m = LINE.match(line)
        if not m:
            out.append(line)
        elif m.group(2) not in SKIP:
            names.append(m.group(2))
            out += ['%s >VTC:fk/%s.out' % (line, m.group(2)), 'Echo >VTC:fk/%s.rc "$RC"' % m.group(2)]
    return '\n'.join(out) + '\n', names


def installed_versions(text):
    return dict(re.findall(r'^(\S+) - (\S+)', text, re.M))


def selftest():
    s, n = instrumented('FailAt 21\nUP-Term:bin/upkg install Packages/up-a_1.0-r1_m68k.ipk\nIf WARN\n'
                        '    UP-Term:bin/upkg install Packages/upkg-uhc_1.7-r1_m68k.ipk\nEndIf\n'
                        'UP-Term:bin/upkg install Packages/upkg-dopus_1.2-r1_m68k.ipk\n')
    assert n == ['up-a', 'upkg-uhc'] and 'dopus' not in s and s.count('$RC') == 2 and s.startswith('FailAt 21\n'), s
    assert installed_versions('up-a - 1.0-r1 - text\nup-b - 2.0-r3\n') == {'up-a': '1.0-r1', 'up-b': '2.0-r3'}
    print('[OK] selftest')


def main():
    script, names = instrumented((FULL / 'Install-Packages').read_text())
    feed = dict(re.findall(r'^Package: (\S+)\nVersion: (\S+)', (FULL / 'Packages/Packages').read_text(), re.M))
    want = {r['archive'] for r in pkgs.addons()} - set(SKIP)
    if set(names) != want:
        raise SystemExit('full_kit_rig: Install-Packages and dist/packages.txt differ: %s' % sorted(set(names) ^ want))
    bad = []
    with paths.rig_lock():
        upkg_rig.ensure_base(upkg_rig.must)
        ir.check(ami.read_file('UP-Term:VERSIONS') == (ir.KIT / 'Files/VERSIONS').read_bytes(), 'base VERSIONS is the kit\'s')
        kit, logs = ir.VTC / 'distkit', ir.VTC / 'fk'
        shutil.rmtree(logs, ignore_errors=True)
        logs.mkdir()
        shutil.copytree(FULL / 'Packages', kit / 'Packages', dirs_exist_ok=True)
        (kit / 'Install-Packages').write_text(script)
        (ir.VTC / 'runfullkit').write_text('CD VTC:distkit\nExecute Install-Packages\n')
        rc, out = ir.run_long('runfullkit', 5400)
        print('Install-Packages rc %d %s' % (rc, out.strip()[-600:]))
        have = installed_versions(upkg_rig.upkg('fk-list', 'list-installed', conf=False)[1])
        for r in pkgs.addons():
            a = r['archive']
            if a in SKIP:
                continue
            f = logs / (a + '.rc')
            if not f.exists():
                print('[%s] %s: no install line ran' % ('INFO' if a == 'upkg-uhc' else 'FAIL', a))
                bad += [] if a == 'upkg-uhc' else [a]
                continue
            code = f.read_text().strip()
            there = upkg_rig.exists(r['record'] + '/VERSIONS')
            same = there and ami.read_file(r['record'] + '/VERSIONS') == (ir.ROOT / 'build/dist' / a / 'Files/VERSIONS').read_bytes()
            ok = code.isdigit() and int(code) < 10 and have.get(a) == feed[a] and same
            print('[%s] %s rc %s installed %s feed %s VERSIONS %s' % ('PASS' if ok else 'FAIL', a, code, have.get(a), feed[a],
                                                                      'same' if same else 'differ' if there else 'missing'))
            if not ok:
                bad.append(a)
                print('\n'.join((logs / (a + '.out')).read_text(errors='replace').splitlines()[-6:]))
    print('full_kit_rig: %d of %d packages failed %s' % (len(bad), len(want), ' '.join(bad)))
    return bool(bad or ir.failures)


if __name__ == '__main__':
    sys.exit(selftest() if '--selftest' in sys.argv else main())
