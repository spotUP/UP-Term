"""The .ipk feed (upkg plan P10.4): tools/pkgs.py ipk and feed.

Structure and determinism run on a small staged tree in a scratch build drawer with its own
packages table. The feed of the real build (build/ipk, from `make dist-ipk`) is held to
dist/packages.txt and to the files beside it: skipped when it was not built, required with
IPK_REQUIRE=1 (make dist-check). A version bumped in packages.txt without rebuilding fails it.
"""
import gzip, hashlib, io, os, pathlib, shutil, subprocess, sys, tarfile, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import pkgs

TABLE = """\
base      UP-Term       1.0  -    -   UP-Term:                  -  vtcon  -
nvim      upkg-nvim  2.1  1.0  80  UP-Term:pkg/upkg-nvim  -  vtcon  UP-Term:nvim/bin/nvim
claude    Claude        1.1  -    -   ENVARC:upkg/upkg-claude        -  vtcon  -
"""


def stage(build, archive):
    kit = build / 'dist' / archive
    (kit / 'Files/sub').mkdir(parents=True)
    (kit / 'Files/install.dos').write_bytes(b'; install\n')
    (kit / 'Files/sub/prog').write_bytes(b'\x00' * 3000)
    os.chmod(kit / 'Files/sub/prog', 0o755)
    (kit / 'Uninstall').write_bytes(b'; uninstall\n')


split_ar = pkgs.split_ar


def stanzas(text):
    return [dict(l.split(': ', 1) for l in b.splitlines()) for b in text.strip().split('\n\n')]


def check_feed(build, table):
    """Raise AssertionError unless <build>/ipk/Packages.gz says what the table and the files say."""
    out = pathlib.Path(build) / 'ipk'
    feed = stanzas(gzip.decompress((out / 'Packages.gz').read_bytes()).decode())
    rows = pkgs.addons(table)
    assert [s['Package'] for s in feed] == [r['archive'] for r in rows], 'packages differ'
    for s, r in zip(feed, rows):
        assert s['Version'] == pkgs.pkg_version(r), '%s: feed %s, packages.txt %s: rebuild with make dist-ipk' % (
            r['archive'], s['Version'], pkgs.pkg_version(r))
        data = (out / s['Filename']).read_bytes()
        assert int(s['Size']) == len(data), s['Filename']
        assert s['SHA256sum'] == hashlib.sha256(data).hexdigest(), s['Filename']


class IpkTest(unittest.TestCase):
    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.build = self.tmp / 'build'
        self.table = self.tmp / 'packages.txt'
        self.table.write_text(TABLE)
        for a in ('upkg-nvim', 'Claude'):
            stage(self.build, a)
        pkgs.ipk(self.build, self.table)
        pkgs.write_feed(self.build, self.table)
        self.out = self.build / 'ipk'

    def _control(self, name):
        m = dict(split_ar((self.out / name).read_bytes()))
        return tarfile.open(fileobj=io.BytesIO(m['control.tar.gz'])).extractfile('./control').read().decode()

    def test_a_row_with_a_launch_value_carries_launch_in_control_and_packages_and_a_dash_row_does_not(self):
        ctl = self._control('upkg-nvim_2.1_m68k.ipk')
        self.assertIn('Launch: UP-Term:nvim/bin/nvim\n', ctl)
        self.assertNotIn('Launch', self._control('Claude_1.1_m68k.ipk'))
        stanzas = {s.split('\n')[0]: s for s in (self.build / 'ipk/Packages').read_text().split('\n\n')} \
            if (self.build / 'ipk/Packages').is_file() else {}
        self.assertTrue(stanzas, 'Packages index not written where expected')
        self.assertIn('Launch: UP-Term:nvim/bin/nvim\n', stanzas['Package: upkg-nvim'])
        self.assertNotIn('Launch', stanzas['Package: Claude'])

    def test_a_package_with_deps_gets_a_depends_line_in_control_and_feed_and_a_package_without_deps_gets_none(self):
        import unittest.mock, pkg_rows
        seen = []
        def fake(ports, pkg, field):
            seen.append((pkg, field))
            return 'upkg-git upkg-perl' if (pkg, field) == ('nvim', 'RUNTIME_DEPENDS') else ''
        ports = self.tmp / 'ports'
        (ports / 'pkgs/nvim').mkdir(parents=True)
        (ports / 'pkgs/nvim/recipe.mk').write_text('')
        with unittest.mock.patch('pkg_rows.read_field', fake), \
                unittest.mock.patch.dict(os.environ, {'UPTERM_PORTS': str(ports)}):
            pkgs.ipk(self.build, self.table)
            pkgs.write_feed(self.build, self.table)
        self.assertIn(('nvim', 'RUNTIME_DEPENDS'), seen)   # the sentinel: the recipe field was read
        self.assertIn('Depends: upkg-git, upkg-perl\n', self._control('upkg-nvim_2.1_m68k.ipk'))
        self.assertNotIn('Depends', self._control('Claude_1.1_m68k.ipk'))
        stanzas = {s.split('\n')[0]: s for s in (self.build / 'ipk/Packages').read_text().split('\n\n')}
        self.assertIn('Depends: upkg-git, upkg-perl\n', stanzas['Package: upkg-nvim'])
        self.assertNotIn('Depends', stanzas['Package: Claude'])

    def test_ipk_is_an_ar_archive_with_control_and_data_at_the_right_paths(self):
        f = self.out / 'upkg-nvim_2.1_m68k.ipk'
        names = subprocess.run(['ar', 't', str(f)], capture_output=True, text=True, check=True).stdout.split()
        names = [n.rstrip('/') for n in names]
        self.assertEqual(names, ['debian-binary', 'control.tar.gz', 'data.tar.gz'])
        m = dict(split_ar(f.read_bytes()))
        self.assertEqual(m['debian-binary'], b'2.0\n')
        ctl = tarfile.open(fileobj=io.BytesIO(m['control.tar.gz']))
        self.assertEqual(sorted(ctl.getnames()), ['.', './control', './postinst', './preinst', './prerm'])
        text = ctl.extractfile('./control').read().decode()
        for line in ('Package: upkg-nvim', 'Version: 2.1-r1', 'Architecture: m68k-amigaos',
                     'Installed-Size: 3'):
            self.assertIn(line + '\n', text)
        self.assertNotIn('Depends', text)
        post = ctl.extractfile('./postinst').read().decode()
        self.assertIn('Execute T:upkg-stage/upkg-nvim/Files/install.dos T:upkg-stage/upkg-nvim/Files\n', post)
        # vsh runs the script and has no rm: the staged tree goes with the AmigaDOS Delete
        # install.dos CDs into its Files drawer and vsh Executes it in its own process: the postinst CDs out of
        # the stage first, or the Delete fails "object is in use" and the tree stays in RAM
        self.assertIn('rc=$?\ncd T:\nDelete >NIL: T:upkg-stage/upkg-nvim ALL QUIET\nexit $rc\n', post)
        self.assertNotIn('rm -rf', post)
        pre = ctl.extractfile('./preinst').read().decode()
        self.assertIn('head -n 1 UP-Term:VERSIONS', pre)
        self.assertIn('if older "$base" 1.0; then', pre)
        self.assertIn('exit 1', pre)
        prerm = ctl.extractfile('./prerm').read().decode()
        # the Uninstall deletes its own record drawer, so it runs from a copy: a running script holds its file open
        self.assertIn('Copy UPTREAL:pkg/upkg-nvim/Uninstall T:upkg-nvim.Uninstall CLONE QUIET\n', prerm)
        self.assertIn('Execute T:upkg-nvim.Uninstall\n', prerm)
        self.assertIn('Delete >NIL: T:upkg-nvim.Uninstall QUIET\n', prerm)
        self.assertNotIn('Execute UP-Term:pkg/upkg-nvim/Uninstall', prerm)
        data = tarfile.open(fileobj=io.BytesIO(m['data.tar.gz']))
        top = './T/upkg-stage/upkg-nvim'
        for n in (top + '/Uninstall', top + '/Files/install.dos', top + '/Files/sub/prog'):
            self.assertIn(n, data.getnames())
        self.assertEqual(data.getmember(top + '/Files/sub/prog').mode, 0o755)
        self.assertEqual(data.getmember(top + '/Uninstall').mode, 0o644)
        self.assertTrue(all(n in ('.', './T/upkg-stage') or n.startswith('./T/upkg-stage/') for n in data.getnames()))
        # ./T is the T: assign, which always exists: an entry for it makes opkg mkdir /T and warn errno 5.
        self.assertNotIn('./T', data.getnames())
        no_need = tarfile.open(fileobj=io.BytesIO(dict(split_ar((self.out / 'Claude_1.1_m68k.ipk').read_bytes()))['control.tar.gz']))
        self.assertNotIn('./preinst', no_need.getnames())

    def ctl_of(self, ipk):
        m = dict(split_ar((self.out / ipk).read_bytes()))
        return tarfile.open(fileobj=io.BytesIO(m['control.tar.gz'])), tarfile.open(fileobj=io.BytesIO(m['data.tar.gz']))

    def test_questions_are_asked_and_passed_to_install_dos(self):
        """P10.6: Files/questions makes postinst run upkg-ask and pass each answer as install.dos's keyword"""
        kit = self.build / 'dist/Claude/Files'
        (kit / 'install.dos').write_bytes(b'.KEY DIR/A,STEP/K,REMOTE/K\n; install\n')
        (kit / 'questions').write_bytes(b'# asked by upkg-ask\nREMOTE|string|Host and port|<ENVARC:Claude/remote|\n')
        pkgs.ipk(self.build, self.table)
        ctl, data = self.ctl_of('Claude_1.1_m68k.ipk')
        post = ctl.extractfile('./postinst').read().decode()
        st = 'T:upkg-stage/Claude'
        self.assertIn('if [ -f UP-Term:bin/upkg-ask ] && vsh UP-Term:bin/upkg-ask %s/Files/questions %s/answers Claude; then\n'
                      '    . %s/answers\n    set -- REMOTE "$REMOTE"\nfi\n' % (st, st, st), post)
        self.assertIn('Execute %s/Files/install.dos %s/Files "$@"\nrc=$?\ncd T:\nDelete >NIL: %s ALL QUIET\n' % (st, st, st), post)
        self.assertIn('./T/upkg-stage/Claude/Files/questions', data.getnames())
        # an add-on with no questions keeps the plain Execute line
        post = self.ctl_of('upkg-nvim_2.1_m68k.ipk')[0].extractfile('./postinst').read().decode()
        self.assertNotIn('upkg-ask', post)
        # the control says so, from the questions file alone: upkg browse runs this package in the plain window
        self.assertIn('UP-Term-Interactive: yes\n', ctl.extractfile('./control').read().decode())
        self.assertNotIn('UP-Term-Interactive', self.ctl_of('upkg-nvim_2.1_m68k.ipk')[0].extractfile('./control').read().decode())
        pkgs.write_feed(self.build, self.table)
        feed = {x['Package']: x for x in stanzas(gzip.decompress((self.out / 'Packages.gz').read_bytes()).decode())}
        self.assertEqual(feed['Claude'].get('UP-Term-Interactive'), 'yes')
        self.assertNotIn('UP-Term-Interactive', feed['upkg-nvim'])

    def test_a_question_that_is_no_install_dos_keyword_is_refused(self):
        (self.build / 'dist/Claude/Files/questions').write_bytes(b'HOST|string|Host|x|\n')
        with self.assertRaises(SystemExit) as e:
            pkgs.ipk(self.build, self.table)
        self.assertIn('HOST is not a keyword', str(e.exception))

    def test_prerm_warns_and_continues_when_the_uninstall_record_is_missing(self):
        # an add-on installed before the Uninstall copy was fixed has no record: the prerm must not fail the upgrade
        # a record below UP-Term: is read through UPTREAL: (the one real drawer of a multi-directory assign)
        for ipk, rec in (('upkg-nvim_2.1_m68k.ipk', 'UPTREAL:pkg/upkg-nvim/Uninstall'),
                         ('Claude_1.1_m68k.ipk', None)):
            m = dict(split_ar((self.out / ipk).read_bytes()))
            prerm = tarfile.open(fileobj=io.BytesIO(m['control.tar.gz'])).extractfile('./prerm').read().decode()
            lines = prerm.splitlines()
            rec = rec or next(w for w in prerm.split() if w.endswith('/Uninstall'))
            self.assertIn('if [ -f %s ]; then' % rec, lines)
            self.assertLess(lines.index('if [ -f %s ]; then' % rec), next(i for i, l in enumerate(lines) if l.startswith('    Copy ' + rec + ' ')))
            self.assertTrue(any(l.lstrip().startswith('echo "warning: ' + rec) for l in lines))
            self.assertEqual(lines[-1], 'exit 0')
            if rec.startswith('UPTREAL:'):
                # Copy opens a path below the first directory of an assign only: never the record through UP-Term:
                self.assertFalse([l for l in lines if 'UP-Term:pkg/' in l])
                made = lines.index('Assign >NIL: UPTREAL: UP-Term:')
                self.assertLess(made, lines.index('if [ -f %s ]; then' % rec))
                self.assertIn('    if [ -d "$d" ]; then Assign >NIL: UPTREAL: "$d"; fi', lines)
                self.assertEqual(lines[-2], 'Assign >NIL: UPTREAL:')

    def test_the_base_is_not_a_package(self):
        self.assertFalse(list(self.out.glob('UP-Term_*')))
        self.assertEqual([s['Package'] for s in stanzas(gzip.decompress((self.out / 'Packages.gz').read_bytes()).decode())],
                         ['upkg-nvim', 'Claude'])
        self.assertNotIn('Depends', (self.out / 'Packages').read_text())

    def test_rebuild_is_byte_equal(self):
        before = {p.name: p.read_bytes() for p in self.out.iterdir()}
        pkgs.ipk(self.build, self.table)
        pkgs.write_feed(self.build, self.table)
        self.assertEqual(before, {p.name: p.read_bytes() for p in self.out.iterdir()})

    def test_feed_matches_table_and_files(self):
        check_feed(self.build, self.table)

    def test_feed_fails_when_a_version_changes_without_rebuilding(self):
        self.table.write_text(TABLE.replace('2.1', '2.2'))
        with self.assertRaises(AssertionError) as e:
            check_feed(self.build, self.table)
        self.assertIn('rebuild', str(e.exception))

    def test_feed_fails_when_a_file_changes_after_the_feed(self):
        with open(self.out / 'Claude_1.1_m68k.ipk', 'ab') as f:
            f.write(b'x')
        with self.assertRaises(AssertionError):
            check_feed(self.build, self.table)

    def test_feed_of_an_unbuilt_ipk_is_refused(self):
        (self.out / 'Claude_1.1_m68k.ipk').unlink()
        with self.assertRaises(SystemExit):
            pkgs.feed(self.build, self.table)


class RenamedPackages(unittest.TestCase):
    """The upkg-* rename: the real table, every add-on staged, the control and the Packages entry of each renamed
    package say it replaces, conflicts with and provides its old name (opkg then removes the old package
    first); the base UP-Term was never renamed and says nothing."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = pathlib.Path(tempfile.mkdtemp())
        cls.build = cls.tmp / 'build'
        for r in pkgs.addons(pkgs.TABLE):
            stage(cls.build, r['archive'])
        pkgs.ipk(cls.build, pkgs.TABLE)
        cls.packages = pkgs.feed(cls.build, pkgs.TABLE)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp)

    def control(self, r):
        m = dict(split_ar((self.build / 'ipk' / pkgs.ipk_name(r)).read_bytes()))
        return tarfile.open(fileobj=io.BytesIO(m['control.tar.gz'])).extractfile('./control').read().decode()

    def test_every_rename_is_in_every_control_and_in_the_packages_index(self):
        # the first seven are the 1.0 add-on renames; the next three are the 30-character kit names (f686c417); Flat and up-flat are
        # the look's old names; up-patina is the window manager's old name, not the look's. Every other up-<x> became upkg-<x>
        want = {'Claude': 'upkg-claude', 'amiga-pi': 'upkg-pi', 'UP-Term-nvim': 'upkg-nvim', 'Python3': 'upkg-python',
                'UP-Term-git': 'upkg-git', 'UP-Term-perl': 'upkg-perl', 'UP-Term-vim': 'upkg-vim',
                'up-hexedit': 'upkg-hexed', 'up-picocom': 'upkg-picom', 'up-sqlite3': 'upkg-sqlite', 'Flat': 'upkg-patina',
                'up-flat': 'upkg-patina', 'up-patina': 'upkg-winner'}
        want.update({'up-' + x: 'upkg-' + x for x in (
            'claude pi nvim python git perl vim hexed picom sqlite bitchx vbcc mutt lynx joe mg nano tig ncdu nnn lua jq nc '
            'fzy ctags zip dopus uhc').split()})
        self.assertEqual(dict(pkgs.renames()), want)
        by_name = {s['Package']: s for s in stanzas(self.packages)}
        for new in sorted(set(want.values())):
            old = ', '.join(pkgs.old_names(new))     # one field names every old name
            self.assertEqual(sorted(old.split(', ')), sorted(o for o, n in want.items() if n == new))
            r = next(r for r in pkgs.addons(pkgs.TABLE) if r['archive'] == new)
            for text in (self.control(r), self.packages_entry(by_name[new])):
                for field in ('Replaces', 'Conflicts', 'Provides'):
                    self.assertIn('%s: %s\n' % (field, old), text, '%s: %s' % (new, field))
            for s in (dict(l.split(': ', 1) for l in self.control(r).splitlines()), by_name[new]):
                self.assertEqual((s['Replaces'], s['Conflicts'], s['Provides']), (old, old, old))

    def packages_entry(self, stanza):
        return ''.join('%s: %s\n' % kv for kv in stanza.items())

    def test_the_base_and_an_unrenamed_package_carry_none(self):
        base = pkgs.rows()[0]
        self.assertEqual(base['archive'], 'up-term')
        self.assertEqual(pkgs.old_names('up-term'), [])
        self.assertEqual(pkgs.old_record(base), [])
        self.assertEqual(pkgs._rename_fields(base), [])
        # a package of the scratch table that was never renamed
        self.assertEqual(pkgs._rename_fields({'archive': 'Neverrenamed'}), [])


class RealFeed(unittest.TestCase):
    def test_built_feed_equals_packages_txt_and_the_files(self):
        build = ROOT / 'build'
        if not (build / 'ipk/Packages.gz').is_file():
            if os.environ.get('IPK_REQUIRE'):
                self.fail('build/ipk/Packages.gz missing: make dist-ipk')
            self.skipTest('build/ipk not built (make dist-ipk)')
        check_feed(build, pkgs.TABLE)


class FpuVariants(unittest.TestCase):
    """PORTS-FPU-VARIANTS step 3, through the CLI (python3 tools/pkgs.py ipk / feed / index) on the real table: a
    package staged for both variants gets two ipks (m68k-amigaos, m68k-amigaos-fpu) and two Packages entries; one
    staged for the 020 only gets one ipk and a [WARN]; the legacy index never names the fpu build."""
    PKGS = os.environ.get('PKGS_PY', str(ROOT / 'tools/pkgs.py'))   # the fail-before check points this at the old script

    def run_pkgs(self, *args):
        return subprocess.run([sys.executable, self.PKGS, *args], capture_output=True, text=True, check=True, cwd=ROOT,
                              env={**os.environ, 'UPTERM_PACKAGES_TXT': str(self.table)})

    def test_two_architectures_two_ipks_and_the_index_stays_020(self):
        tmp = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp)
        build = tmp / 'build'
        self.table = tmp / 'packages.txt'
        self.table.write_text(TABLE)
        rows = pkgs.addons(self.table)
        both = rows[0]
        for r in rows:
            stage(build, r['archive'])
        (build / 'dist/fpu').mkdir()
        shutil.copytree(build / 'dist' / both['archive'], build / 'dist/fpu' / both['archive'])
        (build / 'dist/fpu' / both['archive'] / 'Files/sub/prog').write_bytes(b'\x01' * 3000)
        done = self.run_pkgs('ipk', str(build))
        self.run_pkgs('feed', str(build))
        out = build / 'ipk'
        a, b = ('%s_%s_%s.ipk' % (both['archive'], both['version'], x) for x in ('m68k', 'm68k-fpu'))
        self.assertEqual(sorted(p.name for p in out.glob('*.ipk')), sorted([a, b] + [pkgs.ipk_name(r) for r in rows[1:]]))
        self.assertEqual(len(done.stdout.split()), len(rows) + 1)
        self.assertEqual(done.stderr.count('[WARN]'), len(rows) - 1)
        self.assertNotEqual((out / a).read_bytes(), (out / b).read_bytes())
        entries = [s for s in stanzas((out / 'Packages').read_text()) if s['Package'] == both['archive']]
        self.assertEqual({s['Filename']: s['Architecture'] for s in entries}, {a: 'm68k-amigaos', b: 'm68k-amigaos-fpu'})
        for s in entries:
            self.assertEqual(s['SHA256sum'], hashlib.sha256((out / s['Filename']).read_bytes()).hexdigest())
        control = lambda n: tarfile.open(fileobj=io.BytesIO(dict(split_ar((out / n).read_bytes()))['control.tar.gz'])).extractfile('./control').read().decode()
        self.assertIn('Architecture: m68k-amigaos-fpu\n', control(b))
        self.assertIn('Architecture: m68k-amigaos\n', control(a))
        lhas = tmp / 'lha'
        lhas.mkdir()
        for r in pkgs.lha_rows(self.table):
            (lhas / (r['archive'] + '.lha')).write_bytes(b'x')
        index = self.run_pkgs('index', str(lhas)).stdout
        self.assertNotIn('fpu', index)
        self.assertEqual(index, pkgs.index(lhas, self.table))


def verrevcmp(val, ref):
    """Port of opkg's verrevcmp (libopkg/pkg.c, dpkg's algorithm), the compare upkg runs on Version fields."""
    order = lambda c: -1 if c == '~' else 0 if c == '' or c.isdigit() else ord(c) if c.isalpha() else 256 + ord(c)
    i = j = 0
    while i < len(val) or j < len(ref):
        while (i < len(val) and not val[i].isdigit()) or (j < len(ref) and not ref[j].isdigit()):
            a, b = order(val[i:i + 1]), order(ref[j:j + 1])
            if a != b:
                return a - b
            i += 1
            j += 1
        while val[i:i + 1] == '0':
            i += 1
        while ref[j:j + 1] == '0':
            j += 1
        diff = 0
        while val[i:i + 1].isdigit() and ref[j:j + 1].isdigit():
            diff = diff or ord(val[i]) - ord(ref[j])
            i += 1
            j += 1
        if val[i:i + 1].isdigit():
            return 1
        if ref[j:j + 1].isdigit():
            return -1
        if diff:
            return diff
    return 0


def vercmp(a, b):
    """opkg: split at the last '-' (pkg_parse.c), compare upstream, then revision."""
    (va, _, ra), (vb, _, rb) = (x.rpartition('-') if '-' in x else (x, '', '') for x in (a, b))
    return verrevcmp(va, vb) or verrevcmp(ra, rb)


class Revision(unittest.TestCase):
    def version_with(self, field):
        import tempfile, pkg_rows
        with tempfile.TemporaryDirectory() as d:
            (pathlib.Path(d) / 'pkgs/x').mkdir(parents=True)
            (pathlib.Path(d) / 'pkgs/x/recipe.mk').write_text('')
            real = (pkgs.paths.ports, pkg_rows.read_field)
            pkgs.paths.ports = lambda: pathlib.Path(d)
            pkg_rows.read_field = lambda ports, pkg, f: field if f == 'REVISION' else ''
            try:
                return pkgs.pkg_version({'id': 'x', 'version': '1.2'})
            finally:
                pkgs.paths.ports, pkg_rows.read_field = real

    def test_default_is_r1(self):
        self.assertEqual(self.version_with(''), '1.2-r1')

    def test_field_sets_the_revision(self):
        self.assertEqual(self.version_with('3'), '1.2-r3')

    def test_bad_field_is_refused(self):
        for bad in ('0', 'x', '1.5'):
            with self.assertRaises(SystemExit):
                self.version_with(bad)

    def test_upkg_orders_upstream_then_revision(self):
        self.assertGreater(vercmp('1.2-r2', '1.2-r1'), 0)
        self.assertGreater(vercmp('1.2-r1', '1.2'), 0)   # an installed pre-revision feed upgrades
        self.assertGreater(vercmp('1.3-r1', '1.2-r9'), 0)
        self.assertGreater(vercmp('1.2-r10', '1.2-r9'), 0)


class VariantNames(unittest.TestCase):
    def test_names_and_stage_dirs(self):
        r = {'id': 'nvim', 'archive': 'upkg-nvim', 'version': '2.1'}
        self.assertEqual(pkgs.ipk_name(r), 'upkg-nvim_2.1_m68k.ipk')
        self.assertEqual(pkgs.ipk_name(r, 'fpu'), 'upkg-nvim_2.1_m68k-fpu.ipk')
        self.assertEqual(pkgs.stage_dir('b', 'upkg-nvim'), pathlib.Path('b/dist/upkg-nvim'))
        self.assertEqual(pkgs.stage_dir('b', 'upkg-nvim', 'fpu'), pathlib.Path('b/dist/fpu/upkg-nvim'))

class ThirdPartyFeed(unittest.TestCase):
    """pkgs.py build-ipk and feed-index (docs/upkg-publish.md), through the CLI the Release Dropper calls."""
    CONTROL = ('Package: foo\nVersion: 1.2-r1\nArchitecture: m68k-amigaos\nMaintainer: Someone <https://example.org>\n'
               'Depends: bar\nDescription: Foo for the Amiga\n')

    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.stage = self.tmp / 'stage'
        (self.stage / 'Libs').mkdir(parents=True)
        (self.stage / 'Libs/foo.library').write_bytes(b'L' * 3000)
        (self.stage / 'UP-Term/pkg/foo').mkdir(parents=True)
        (self.stage / 'UP-Term/pkg/foo/foo').write_bytes(b'F' * 10)
        self.feed = self.tmp / 'feed'

    def cli(self, *args, ok=True):
        p = subprocess.run([sys.executable, str(ROOT / 'tools/pkgs.py'), *args], capture_output=True, text=True, cwd=ROOT)
        self.assertEqual(p.returncode == 0, ok, p.stdout + p.stderr)
        return p.stdout + p.stderr

    def build(self, control=CONTROL, *extra, ok=True):
        (self.tmp / 'control').write_text(control)
        return self.cli('build-ipk', '--stage', str(self.stage), '--control', str(self.tmp / 'control'),
                        '--out', str(self.feed), *extra, ok=ok)

    def test_ipk_layout_control_and_index(self):
        (self.tmp / 'post').write_text('#!/bin/sh\nAssign MUI: SYS:MUI\n')
        self.assertEqual(self.build(self.CONTROL, '--postinst', str(self.tmp / 'post')).strip(),
                         str(self.feed / 'foo_1.2_m68k-amigaos.ipk'))
        f = self.feed / 'foo_1.2_m68k-amigaos.ipk'
        first = f.read_bytes()
        self.build(self.CONTROL, '--postinst', str(self.tmp / 'post'))
        self.assertEqual(f.read_bytes(), first, 'rebuild is byte-equal')
        m = split_ar(first)
        self.assertEqual([n for n, _ in m], ['debian-binary', 'control.tar.gz', 'data.tar.gz'])
        ctl = tarfile.open(fileobj=io.BytesIO(dict(m)['control.tar.gz']))
        self.assertEqual(sorted(ctl.getnames()), ['.', './control', './postinst'])
        self.assertIn('Maintainer: Someone <https://example.org>\nInstalled-Size: 3\n', ctl.extractfile('./control').read().decode())
        names = tarfile.open(fileobj=io.BytesIO(dict(m)['data.tar.gz'])).getnames()
        self.assertEqual(names, ['.', './Libs/foo.library', './UP-Term/pkg', './UP-Term/pkg/foo', './UP-Term/pkg/foo/foo'])
        self.cli('feed-index', str(self.feed))
        s = stanzas(gzip.decompress((self.feed / 'Packages.gz').read_bytes()).decode())
        self.assertEqual((self.feed / 'Packages').read_text(), gzip.decompress((self.feed / 'Packages.gz').read_bytes()).decode())
        self.assertEqual(len(s), 1)
        self.assertEqual((s[0]['Package'], s[0]['Version'], s[0]['Depends'], s[0]['Filename'], s[0]['Size']),
                         ('foo', '1.2-r1', 'bar', f.name, str(len(first))))
        self.assertEqual(s[0]['SHA256sum'], hashlib.sha256(first).hexdigest())

    def test_rule_breaks_are_refused(self):
        for bad in (self.CONTROL.replace('Package: foo', 'Package: up-foo'),
                    self.CONTROL.replace('Package: foo', 'Package: upkg-foo'),
                    self.CONTROL.replace('1.2-r1', '1.2'),
                    self.CONTROL.replace('m68k-amigaos', 'i386'),
                    self.CONTROL + 'Section: x\n',
                    self.CONTROL + 'Installed-Size: 1\n',
                    self.CONTROL.replace('Package: foo', 'Package: foo-with-a-longer-name'),
                    self.CONTROL.replace('1.2-r1', '1.2.3.4.5.6.7-r1')):
            self.build(bad, ok=False)
        (self.stage / 'Libs/a-file-name-over-thirty-chars.x').write_bytes(b'')
        self.assertIn('over 30', self.build(ok=False))

    def test_index_refuses_a_renamed_ipk(self):
        self.build()
        (self.feed / 'foo_1.2_m68k-amigaos.ipk').rename(self.feed / 'foo_1.3_m68k-amigaos.ipk')
        self.cli('feed-index', str(self.feed), ok=False)


class ReleasedTest(unittest.TestCase):
    """A package that changed since the last release needs a new version, or upkg upgrade never installs it."""
    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.table = self.tmp / 'packages.txt'
        self.table.write_text(TABLE)
        for a in ('upkg-nvim', 'Claude'):
            stage(self.tmp, a)
        self.files = self.tmp / 'dist/upkg-nvim/Files'
        self.released = self.tmp / 'released.txt'
        pkgs.ipk(self.tmp, self.table)
        self.released.write_text(pkgs.released_text(self.tmp / 'ipk'))

    def unbumped(self):
        shutil.rmtree(self.tmp / 'ipk')
        pkgs.ipk(self.tmp, self.table)
        return pkgs.unbumped(self.tmp / 'ipk', self.released)

    def test_a_new_build_stamp_is_no_change(self):
        (self.files / 'VERSIONS').write_bytes(b'vtcon 1234567\n')
        self.assertEqual(self.unbumped(), [])

    def test_a_changed_file_needs_a_new_version(self):
        (self.files / 'sub/prog').write_bytes(b'\x01' * 3000)
        self.assertEqual(self.unbumped(), ['upkg-nvim 2.1-r1'])
        self.table.write_text(TABLE.replace('2.1', '2.2'))
        self.assertEqual(self.unbumped(), [])

    def test_a_renamed_package_needs_a_higher_version_than_its_old_name(self):
        # the old name's line must count: the new name is in no released.txt, and at the same version opkg keeps the old package
        ren = self.tmp / 'renames.txt'
        ren.write_text('up-old  upkg-nvim\n')
        for old, want in (('2.1-r1', ['upkg-nvim 2.1-r1']), ('2.10-r1', ['upkg-nvim 2.1-r1']), ('2.0-r9', [])):
            self.released.write_text('up-old m68k-amigaos %s 0\n' % old)
            self.assertEqual(pkgs.unbumped(self.tmp / 'ipk', self.released, ren), want, old)


if __name__ == '__main__':
    unittest.main()
