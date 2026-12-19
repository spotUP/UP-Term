#!/usr/bin/env python3
"""The package table dist/packages.txt, for the Makefile, mkinstaller, mkmanifest and the tests.

  python3 tools/pkgs.py names              ids, one a line
  python3 tools/pkgs.py archives           archive names, one a line
  python3 tools/pkgs.py get <id> <column>  one value ("-" is printed as it is)
  python3 tools/pkgs.py prune <dir>        delete every <dir>/*.lha that dist/packages.txt does not list
  python3 tools/pkgs.py index <dir>        upkg's index of the archives in <dir>
  python3 tools/pkgs.py ipk <build>        one .ipk per package and variant into <build>/ipk (from build/dist/<archive> = 020, build/dist/fpu/<archive> = fpu)
  python3 tools/pkgs.py feed <build>       <build>/ipk/Packages and Packages.gz of those .ipk files
  python3 tools/pkgs.py build-ipk --stage <dir> --control <file> --out <dir> [--postinst <f>] [--prerm <f>]
                                           a third-party .ipk (docs/upkg-publish.md) into <dir>; prints its path
  python3 tools/pkgs.py released <dir>     the text of dist/released.txt for the published .ipk files in <dir>
  python3 tools/pkgs.py check-released <dir>  fail when a package of <dir> changed since dist/released.txt at the same version
  python3 tools/pkgs.py feed-index <dir>   <dir>/Packages and Packages.gz of the third-party .ipk files in <dir>
"""
import gzip, hashlib, io, os, pathlib, re, sys, tarfile

import slim

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent / 'rig'))
import paths   # the workspace layout: a worktree's sibling checkouts are the main checkout's siblings

ROOT = pathlib.Path(__file__).resolve().parents[1]
TABLE = pathlib.Path(os.environ.get('UPTERM_PACKAGES_TXT') or ROOT / 'dist/packages.txt')   # the env var: a test's fixture table for the CLI
DEPENDS = ROOT / 'dist/package-depends.txt'
RENAMES = ROOT / 'dist/package-renames.txt'
RELEASED = ROOT / 'dist/released.txt'
COLUMNS = ('id', 'archive', 'version', 'needs-base', 'ixemul', 'record', 'handed', 'consumes', 'launch')


def parse(text):
    """[{column: value}] from the table text; a row must have every column."""
    out = []
    for line in text.splitlines():
        line = line.rstrip()
        if not line or line.startswith('#'):
            continue
        f = re.split(r'\s{2,}', line.strip())
        if len(f) != len(COLUMNS):
            raise SystemExit('packages.txt: %r: want %s' % (line, ' '.join(COLUMNS)))
        out.append(dict(zip(COLUMNS, f)))
    return out


def rows(path=TABLE):
    return parse(pathlib.Path(path).read_text(encoding='utf-8'))


def renames(path=RENAMES):
    """[(old, new)] of dist/package-renames.txt ("old new [old-version]" a line, # comments)."""
    return [(o, n) for o, n, _ in _rename_rows(path)]


def rename_old_versions(path=RENAMES):
    """{new: highest version shipped under an old name} for the renames that record it (column 3); a package renamed
    twice has two lines, in any order."""
    out = {}
    for _, n, v in _rename_rows(path):
        if v and (n not in out or version_key(v) > version_key(out[n])):
            out[n] = v
    return out


def version_key(v):
    """Sort key of "1.10" or "1.10-r2": the numbers of the upstream version, then the revision (as opkg orders them)."""
    up, _, rev = v.partition('-r')
    return [int(x) for x in re.findall(r'[0-9]+', up)], int(rev or 1)


def _rename_rows(path):
    out = []
    for line in pathlib.Path(path).read_text(encoding='utf-8').splitlines():
        line = line.strip()
        if line and not line.startswith('#'):
            f = line.split()
            if len(f) not in (2, 3):
                raise SystemExit('package-renames.txt: %r: want "old new [old-version]"' % line)
            out.append((f[0], f[1], f[2] if len(f) == 3 else None))
    return out


def old_names(archive, path=RENAMES):
    """The names the package <archive> had before (empty for a package that was never renamed)."""
    return [o for o, n in renames(path) if n == archive]


def old_record(r, path=RENAMES):
    """[(old record, new record)] of a row: its record drawer spelled with each old name; a record that
    does not end in the archive name (the base's UP-Term:) has none."""
    rec = r['record'].rstrip('/')
    if not rec.endswith(r['archive']):
        return []
    return [(rec[:-len(r['archive'])] + o, rec) for o in old_names(r['archive'], path)]


def rename_lines(pairs):
    """AmigaDOS lines that move a record drawer left by the old Installer to its new name; nothing is
    done when the new one is already there."""
    out = []
    for old, new in pairs:
        out += ['If EXISTS ' + old, '  If NOT EXISTS ' + new, '    Rename >NIL: %s %s' % (old, new), '  EndIf', 'EndIf']
    return '\n'.join(out)


def lha_rows(path=TABLE):
    """The rows published as an .lha next to up-term.lha. The packages of dist/slim.txt (git, perl, vim, bitchx, vbcc)
    are upkg-only (owner 2026-10-19): the .ipk feed ships them, so no .lha, no index line, no Installer
    checkbox and no Aminet readme."""
    upkg_only = slim.ids()
    return [r for r in rows(path) if r['id'] not in upkg_only]


def get(pkg_id, column, path=TABLE):
    if column not in COLUMNS:
        raise SystemExit('pkgs: no column %r (have %s)' % (column, ' '.join(COLUMNS)))
    for r in rows(path):
        if r['id'] == pkg_id:
            return r[column]
    raise SystemExit('pkgs: no package %r' % pkg_id)


SOURCE_ARCHIVE = 'up-term-src'   # the source archive (Makefile dist-src): published next to the base, not a package row


def prune(build, path=TABLE):
    """Delete every <build>/*.lha that is not an archive of the table (lha_rows) or the source archive: what a
    renamed or dropped package left behind. The name is compared as spelled (a case-insensitive disk keeps the
    spelling the archive was written with, so a capitalised base archive is stale). Returns the names deleted."""
    keep = {r['archive'] + '.lha' for r in lha_rows(path)} | {SOURCE_ARCHIVE + '.lha'}
    gone = sorted(n for n in os.listdir(build) if n.endswith('.lha') and n not in keep)
    for n in gone:
        os.unlink(os.path.join(build, n))
    return gone


def index(build, path=TABLE):
    """upkg's index (upkg plan D1): a line per archive, fields one space apart:
    id archive version needs-base record size sha256 of <build>/<archive>.lha.
    Released next to the archives; an archive missing from <build> is refused."""
    out = ['# upkg index 1: id archive version needs-base record size sha256']
    for r in lha_rows(path):
        lha = pathlib.Path(build) / (r['archive'] + '.lha')
        if not lha.is_file():
            raise SystemExit('pkgs index: %s missing: make dist' % lha)
        data = lha.read_bytes()
        out.append(' '.join((r['id'], r['archive'], r['version'], r['needs-base'], r['record'],
                             str(len(data)), hashlib.sha256(data).hexdigest())))
    return '\n'.join(out) + '\n'


# ---- the .ipk feed (upkg plan P10.4) ----
# Architecture of every package: the one opkg arch the Amiga build has. opkg installs a package only
# when its Architecture is "all", "noarch" or an `arch` line of the conf (the kit's upkg.conf must carry
# `arch m68k-amigaos 10`). One string, because the binaries are 68020+ ixemul and nothing else runs them.
ARCH = 'm68k-amigaos'
# Two variants (thoughts/shared/plans/2026-10-27-ports-fpu-variants.md): the 020 build keeps ARCH (every installed
# upkg.conf has that arch line, and the legacy `index` is for it alone); the FPU build (-m68060 -m68881) is the
# arch m68k-amigaos-fpu, which upkg registers at a higher priority on a 040/060 with an FPU.
VARIANTS = (('020', ARCH), ('fpu', ARCH + '-fpu'))
MAINTAINER = 'UP-Term <https://github.com/spotUP/UP-Term>'
# Where an add-on's files wait: T:upkg-stage/<archive> (RAM, owner 2026-10-19). data.tar paths are
# relative to the dest root, and dist/upkg.conf has `dest root /`: ixemul reads /T/x as T:x, so
# ./T/upkg-stage/<archive>/... lands in T: with no second dest and no patch of the upkg binary.
STAGE = 'T/upkg-stage'
STAGE_DOS = 'T:upkg-stage'
# Packages whose files do not come from an upterm-ports recipe (claude, pi, nvim, python). A ports package (one with a
# _FEED_ID) has no line here: its summary is the recipe's _SUMMARY (summary() below), so adding one touches no shared code.
SUMMARY = {
    'claude': 'Claude Code for the Amiga (C:Claude)',
    'pi': 'amiga-pi, the pi coding agent',
    'nvim': 'Neovim 0.12 in UP-Term:nvim',
    'python': 'Python 3.14 in SYS:Python3',
    'dopus': 'Directory Opus 5 5.104 (the 68k build for the CPU), through its own installer',
    'uhc': 'the UHC tools (aget, UHCSearch and the get/search scripts) in SYS:UHC',
    'winner': 'Winner, the Workbench window manager: drawn menus, key actions, app index, notifier and AmTile',
    'flat': 'Flat, the flat Workbench look: window frames, gadgets, icon sets and colour themes (needs no UP-Term)',
}
# Packages that never had another name (born as up-<x>, 2026-10-25 up-bitchx): they have no line in
# dist/package-renames.txt and no old record to migrate. tests/test_dist_packages.py holds both facts.
# Derived: the archive (committed dist/packages.txt, not UPTERM_PACKAGES_TXT: a test's fixture table has no slim ids;
# an archive is not always up-<id>: hexedit ships as up-hexed) of every slim package (dist/slim.txt) with no old name.
# up-dopus is no slim package: born as up-dopus (2026-10-26), the one hand-written package without an old record (up-uhc, 2026-10-26, the second;
# Flat, PFP-4 2026-12-08, the newest).
NEW_PACKAGES = tuple(r['archive'] for r in rows(ROOT / 'dist/packages.txt')
                    if r['id'] in slim.ids() and not old_names(r['archive'])) + ('up-dopus', 'up-uhc', 'Flat')
EPOCH = 0


def summary(pkg_id):
    """The Description of a package: SUMMARY for the hand-built ones, else the recipe's _SUMMARY in $UPTERM_PORTS
    (tools/pkg_rows.py read_field, the one reader). No recipe or no _SUMMARY is an error, never a stand-in text."""
    if pkg_id in SUMMARY:
        return SUMMARY[pkg_id]
    ports = paths.ports()
    if not (ports / 'pkgs' / pkg_id / 'recipe.mk').is_file():
        raise SystemExit('pkgs: no Description for %s: not in SUMMARY and no recipe at %s (set UPTERM_PORTS to the '
                         'upterm-ports checkout)' % (pkg_id, ports / 'pkgs' / pkg_id / 'recipe.mk'))
    import pkg_rows
    found = pkg_rows.read_field(ports, pkg_id, 'SUMMARY')
    if not found:
        raise SystemExit('pkgs: recipe %s has no %s_SUMMARY' % (ports / 'pkgs' / pkg_id / 'recipe.mk', pkg_id))
    return found


def revision(pkg_id):
    """The package revision: the recipe's <id>_REVISION in $UPTERM_PORTS, default 1. Bump it for a package-only change
    (a patch, a build flag) at the same upstream version so installed users get the upgrade."""
    ports = paths.ports()
    if not (ports / 'pkgs' / pkg_id / 'recipe.mk').is_file():
        return 1
    import pkg_rows
    v = pkg_rows.read_field(ports, pkg_id, 'REVISION')
    if not v:
        return 1
    if not v.isdigit() or int(v) < 1:
        raise SystemExit('pkgs: %s_REVISION is %r: want a whole number from 1' % (pkg_id, v))
    return int(v)


def pkg_version(r):
    """The version of the .ipk feed: <upstream>-r<revision>. upkg (opkg's dpkg compare) orders upstream first, then
    the revision, so 1.2-r2 > 1.2-r1 > 1.2 and 1.3-r1 > 1.2-r9."""
    return '%s-r%d' % (r['version'], revision(r['id']))


def depends(pkg_id):
    """The runtime packages one package needs, as opkg package names: the recipe's <id>_RUNTIME_DEPENDS in
    $UPTERM_PORTS (pkg_rows.read_field, the one reader, as for summary()). Not _DEPS: those are the static
    libraries linked at build time and are inside the program. No recipe or no value: none."""
    own = table_depends().get(pkg_id, [])
    ports = paths.ports()
    if not (ports / 'pkgs' / pkg_id / 'recipe.mk').is_file():
        return own
    import pkg_rows
    return own + pkg_rows.read_field(ports, pkg_id, 'RUNTIME_DEPENDS').replace(',', ' ').split()


def table_depends(path=DEPENDS):
    """{id: [opkg names]} of dist/package-depends.txt ("id name..." a line, # comments): the runtime packages a
    package of this repo needs that has no ports recipe (up-winner needs Flat, PFP-4)."""
    if not pathlib.Path(path).is_file():
        return {}
    out = {}
    for line in pathlib.Path(path).read_text(encoding='utf-8').splitlines():
        f = line.split()
        if f and not f[0].startswith('#'):
            out[f[0]] = f[1:]
    return out


def _depends_fields(r):
    """['Depends: a, b'] for a package that declares runtime dependencies, else []. opkg installs them with
    the package and refuses to remove one while this package is installed."""
    d = depends(r['id'])
    return ['Depends: ' + ', '.join(d)] if d else []


def addons(path=TABLE):
    """The rows that become packages: every row but the base. The base is not a package (owner
    2026-10-19): it installs and updates from its own Installer, and upkg runs inside it."""
    return [r for r in rows(path) if r['record'] != 'UP-Term:']


def _scripts(r, keys=()):
    """(preinst, postinst, prerm) vsh text; preinst is None for an add-on with no needs-base. The package's own install logic is the only one (owner 2026-10-18):
    postinst Executes the archive's Files/install.dos, which `make dist` wrote and the Installer also
    runs; prerm Executes the Uninstall copy that install.dos left in the record drawer. keys: the
    archive's install questions (Files/questions, P10.6); postinst asks them with UP-Term:bin/upkg-ask
    (the package name is its third argument: the masthead's "NAME i/n")
    and hands each answer to install.dos as its keyword (KEY "value"), where the Installer's askstring
    answer goes too. A base without upkg-ask passes none, so install.dos keeps its own defaults."""
    st = '%s/%s' % (STAGE_DOS, r['archive'])
    rec = r['record'].rstrip('/')
    # vsh runs the Executed script in its own process, so install.dos's CD into its Files drawer
    # (dist/common/kit-dir.dos) is still the current directory afterwards, and AmigaDOS will not delete a
    # drawer that is a current directory ("object is in use"): CD out of the stage before the Delete,
    # as the prerm runs its Uninstall from a copy in T: so the record drawer holds nothing open
    drop = 'rc=$?\ncd T:\nDelete >NIL: %s ALL QUIET\nexit $rc\n'
    if keys:
        post = ('#!/bin/sh\n# written by tools/pkgs.py ipk: asks the archive\'s install questions, runs its own install script\n'
                '# with the answers, then drops the staged tree\n'
                'set --\nif [ -f UP-Term:bin/upkg-ask ] && vsh UP-Term:bin/upkg-ask %s/Files/questions %s/answers %s; then\n'
                '    . %s/answers\n    set -- %s\nfi\n'
                'Execute %s/Files/install.dos %s/Files "$@"\n' + drop) % (
            st, st, r['archive'], st, ' '.join('%s "$%s"' % (k, k) for k in keys), st, st, st)
    else:
        post = ('#!/bin/sh\n# written by tools/pkgs.py ipk: runs the archive\'s own install script, then drops the staged tree\n'
                'Execute %s/Files/install.dos %s/Files\n' + drop) % (st, st, st)
    sep = '' if rec.endswith(':') else '/'
    # a record without its Uninstall (an install from before the copy was fixed) must not block an upgrade
    # or a removal: warn and go on, so opkg still replaces the package
    # the Uninstall deletes its own record drawer, and AmigaDOS cannot delete a file a running script holds
    # open: it runs from a copy in T:, so the record drawer holds no open file when the Delete reaches it
    # UP-Term: can be a multi-directory assign: a test finds the record in any directory, but Copy opens
    # a path below the first directory only. So the record is read through the one real drawer that
    # install.dos wrote to (ENVARC:up-term/Dir), assigned to UPTREAL: like resolve-addon.dos does
    ur = rec.replace('UP-Term:', 'UPTREAL:', 1)
    pre = ('#!/bin/sh\n# written by tools/pkgs.py ipk: runs a copy of the Uninstall the install left in its record\n'
           'Assign >NIL: UPTREAL: UP-Term:\n'
           'if [ -f ENVARC:up-term/Dir ]; then\n    d=$(cat ENVARC:up-term/Dir)\n'
           '    if [ -d "$d" ]; then Assign >NIL: UPTREAL: "$d"; fi\nfi\n'
           'if [ -f %(u)s ]; then\n    Copy %(u)s %(c)s CLONE QUIET\n    Execute %(c)s\n    Delete >NIL: %(c)s QUIET\nelse\n'
           '    echo "warning: %(u)s does not exist, nothing to uninstall; continuing" >&2\nfi\n'
           'Assign >NIL: UPTREAL:\nexit 0\n'
           % {'u': '%s%sUninstall' % (ur, sep), 'c': 'T:%s.Uninstall' % r['archive']})
    need = None
    if r['needs-base'] != '-':
        # the refusal the retired vsh-script upkg made (same VERSIONS line, same older()): opkg aborts the
        # install when preinst exits non-zero, so the staged tree is never even unpacked
        need = ('#!/bin/sh\n# written by tools/pkgs.py ipk: refuse when the installed UP-Term is older than needs-base %(n)s\n'
                'older() {\n    awk -v a="$1" -v b="$2" \'BEGIN {\n'
                '        na = split(a, x, "."); nb = split(b, y, "."); n = na > nb ? na : nb\n'
                '        for (i = 1; i <= n; i++) { if (x[i] + 0 < y[i] + 0) exit 0; if (x[i] + 0 > y[i] + 0) exit 1 }\n'
                '        exit 1 }\'\n}\n'
                'base=\nif [ -f UP-Term:VERSIONS ]; then\n    base=$(head -n 1 UP-Term:VERSIONS | awk \'{ print $2 }\')\nfi\n'
                '[ -n "$base" ] || { echo "%(a)s needs UP-Term %(n)s, and UP-Term: has no install record" >&2; exit 1; }\n'
                'if older "$base" %(n)s; then\n'
                '    echo "%(a)s %(v)s needs UP-Term %(n)s; this is UP-Term $base: install the new UP-Term first" >&2\n    exit 1\nfi\n'
                % {'n': r['needs-base'], 'a': r['archive'], 'v': r['version']})
    return need, post, pre


def _tinfo(name, size=0, mode=0o644, kind=tarfile.REGTYPE, link=''):
    t = tarfile.TarInfo(name)
    t.size, t.mode, t.type, t.linkname = size, mode, kind, link
    t.mtime, t.uid, t.gid, t.uname, t.gname = EPOCH, 0, 0, 'root', 'root'
    return t


def _targz(entries):
    """Deterministic .tar.gz bytes of [(TarInfo, bytes|path|None)] in the order given."""
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode='w', format=tarfile.GNU_FORMAT) as tf:
        for ti, src in entries:
            if isinstance(src, bytes):
                tf.addfile(ti, io.BytesIO(src))
            elif src is None:
                tf.addfile(ti)
            else:
                with open(src, 'rb') as f:
                    tf.addfile(ti, f)
    out = io.BytesIO()
    with gzip.GzipFile(filename='', mode='wb', fileobj=out, compresslevel=9, mtime=0) as gz:
        gz.write(raw.getvalue())
    return out.getvalue()


def _data_entries(kit, archive):
    """Every entry of the staged tree build/dist/<archive>, sorted, under ./T/upkg-stage/<archive>/."""
    top = '%s/%s' % (STAGE, archive)
    parts = top.split('/')
    # From ./T/upkg-stage down, never ./T itself: /T is the T: assign, which always exists, and an
    # entry for it makes opkg try to create /T and warn "Can't create '/T' (errno=5)" on every install.
    ents = [(_tinfo('./' + '/'.join(parts[:i]), mode=0o755, kind=tarfile.DIRTYPE), None) for i in range(2, len(parts) + 1)]
    more, size = _walk(kit, top)
    return ents + more, size


def _walk(kit, top):
    """Entries of every drawer and file below kit, sorted, named ./<top>/<path>, and the file bytes in all. top '' is a
    bare tree (build-ipk): its top drawers are assigns (Libs, UP-Term) and get no entry, as ./T gets none above."""
    ents, size = [], 0
    for dirpath, dirs, files in os.walk(kit):
        dirs.sort()
        rel = os.path.relpath(dirpath, kit)
        base = top if rel == '.' else '/'.join(p for p in (top, rel) if p)
        if rel != '.' and (top or '/' in rel):
            ents.append((_tinfo('./' + base, mode=0o755, kind=tarfile.DIRTYPE), None))
        for fn in sorted(files):
            fp = os.path.join(dirpath, fn)
            name = './%s/%s' % (base, fn)
            if os.path.islink(fp):
                ents.append((_tinfo(name, mode=0o777, kind=tarfile.SYMTYPE, link=os.readlink(fp)), None))
                continue
            st = os.stat(fp)
            size += st.st_size
            ents.append((_tinfo(name, st.st_size, 0o755 if st.st_mode & 0o111 else 0o644), fp))
    return ents, size


def _ar(members):
    out = b'!<arch>\n'
    for name, data in members:
        out += b'%-16s%-12d%-6d%-6d%-8s%-10d`\n' % ((name + '/').encode(), EPOCH, 0, 0, b'100644', len(data))
        out += data + (b'\n' if len(data) % 2 else b'')
    return out


def variant_arch(variant):
    return dict(VARIANTS)[variant]


def stage_dir(build, archive, variant='020'):
    """The staged tree of one variant: build/dist/<archive> for the 020 build (where `make dist` stages it today),
    build/dist/<variant>/<archive> for any other variant."""
    top = pathlib.Path(build) / 'dist'
    return top / archive if variant == VARIANTS[0][0] else top / variant / archive


def ipk_name(r, variant='020'):
    """<archive>_<version>_m68k.ipk or _m68k-fpu.ipk, held to 30 characters (tests/test_dist_name_len.py). The full arch is the
    control's Architecture, which opkg reads (never the file name); Packages carries the revision and the SHA256."""
    return '%s_%s_%s.ipk' % (r['archive'], r['version'], variant_arch(variant).replace(ARCH, 'm68k'))


def question_keys(kit):
    """The keys of <kit>/Files/questions (dist/upkg-ask's key|type|prompt|default|choices lines), in
    order; each must be a keyword of Files/install.dos's .KEY line, which postinst passes it as."""
    q = pathlib.Path(kit) / 'Files/questions'
    if not q.is_file():
        return []
    head = (pathlib.Path(kit) / 'Files/install.dos').read_text(encoding='latin-1').split('\n', 1)[0]
    words = {w.split('/')[0].upper() for w in head[len('.KEY'):].strip().split(',')} if head.upper().startswith('.KEY') else set()
    keys = []
    for line in q.read_text(encoding='latin-1').splitlines():
        if not line or line.startswith('#'):
            continue
        k = line.split('|', 1)[0]
        if not re.fullmatch(r'[A-Z][A-Z0-9_]*', k) or k not in words:
            raise SystemExit('pkgs ipk: %s: question %s is not a keyword of install.dos .KEY %s' % (q, k, sorted(words)))
        keys.append(k)
    return keys


def _rename_fields(r):
    """Replaces, Conflicts and Provides of a renamed package: opkg removes the old package, running
    its prerm, before it installs this one, and anything that depends on the old name is still met."""
    olds = old_names(r['archive'])
    if not olds:
        return []
    j = ', '.join(olds)
    return ['Replaces: ' + j, 'Conflicts: ' + j, 'Provides: ' + j]


def _launch_fields(r):
    """['Launch: <command line>'] for a row with a launch value, else []. upkg browse runs it on Enter."""
    return [] if r['launch'] == '-' else ['Launch: ' + r['launch']]


def _interactive_fields(kit):
    """['UP-Term-Interactive: yes'] for an archive with install questions (its Files/questions file), else [].
    upkg browse reads it from the feed's Packages list and runs such a package in the plain window, not in
    a programbox. One source: the questions file."""
    if (pathlib.Path(kit) / 'Files/questions').is_file():
        return ['UP-Term-Interactive: yes']
    return []


def build_ipk(r, build, variant='020'):
    """The .ipk bytes of one row and variant from its staged tree (stage_dir)."""
    kit = stage_dir(build, r['archive'], variant)
    if not (kit / 'Files/install.dos').is_file():
        raise SystemExit('pkgs ipk: %s is not staged: make dist' % kit)
    data_ents, size = _data_entries(kit, r['archive'])
    keys = question_keys(kit)
    need, post, pre = _scripts(r, keys)
    lines = ['Package: ' + r['archive'], 'Version: ' + pkg_version(r), 'Architecture: ' + variant_arch(variant),
             'Maintainer: ' + MAINTAINER, 'Installed-Size: %d' % ((size + 1023) // 1024),
             'Description: ' + summary(r['id'])]
    lines[2:2] = _rename_fields(r) + _depends_fields(r)
    lines += _interactive_fields(kit) + _launch_fields(r)
    scripts = {'preinst': need} if need else {}
    scripts.update(postinst=post, prerm=pre)
    return _pack(lines, scripts, data_ents)


def _pack(lines, scripts, data_ents):
    """The .ipk bytes of control lines, {name: script text} (in the order given) and data.tar entries."""
    ctl = ('\n'.join(lines) + '\n').encode()
    ents = [(_tinfo('./', mode=0o755, kind=tarfile.DIRTYPE), None), (_tinfo('./control', len(ctl)), ctl)]
    ents += [(_tinfo('./' + n, len(t.encode()), 0o755), t.encode()) for n, t in scripts.items()]
    control = _targz(ents)
    data = _targz([(_tinfo('./', mode=0o755, kind=tarfile.DIRTYPE), None)] + data_ents)
    return _ar([('debian-binary', b'2.0\n'), ('control.tar.gz', control), ('data.tar.gz', data)])


def ipk(build, path=TABLE):
    """Write one .ipk per row and staged variant into <build>/ipk; byte-equal on a rebuild of the same staged tree.
    The 020 build is required; a package with no staged fpu tree gets the 020 ipk only, with a [WARN]."""
    out = pathlib.Path(build) / 'ipk'
    out.mkdir(parents=True, exist_ok=True)
    for old in out.glob('*.ipk'):
        old.unlink()
    names = []
    for r in addons(path):
        for v, _ in VARIANTS:
            if v != VARIANTS[0][0] and not (stage_dir(build, r['archive'], v) / 'Files/install.dos').is_file():
                print('[WARN] pkgs ipk: %s has no %s build (%s): only the %s ipk is written'
                      % (r['archive'], v, stage_dir(build, r['archive'], v), VARIANTS[0][0]), file=sys.stderr)
                continue
            (out / ipk_name(r, v)).write_bytes(build_ipk(r, build, v))
            names.append(ipk_name(r, v))
    return names


def feed(build, path=TABLE):
    """Packages text (opkg format) of the .ipk files in <build>/ipk; one stanza a row and variant (the 020 ipk is
    required, an fpu ipk is listed when it was written)."""
    out, blocks = pathlib.Path(build) / 'ipk', []
    for r in addons(path):
        for v, arch in VARIANTS:
            f = out / ipk_name(r, v)
            if not f.is_file():
                if v != VARIANTS[0][0]:
                    continue
                raise SystemExit('pkgs feed: %s missing: python3 tools/pkgs.py ipk %s' % (f, build))
            data = f.read_bytes()
            b = ['Package: ' + r['archive'], 'Version: ' + pkg_version(r)] + _rename_fields(r) + _depends_fields(r) + _interactive_fields(stage_dir(build, r['archive'], v)) + _launch_fields(r)
            b += ['Architecture: ' + arch, 'Filename: ' + f.name, 'Size: %d' % len(data),
                  'SHA256sum: ' + hashlib.sha256(data).hexdigest(),
                  'Description: ' + summary(r['id'])]
            blocks.append('\n'.join(b) + '\n')
    return '\n'.join(blocks)


def write_feed(build, path=TABLE):
    _write_packages(pathlib.Path(build) / 'ipk', feed(build, path))


def _write_packages(out, text):
    text = text.encode()
    (out / 'Packages').write_bytes(text)
    with open(out / 'Packages.gz', 'wb') as f:
        with gzip.GzipFile(filename='', mode='wb', fileobj=f, compresslevel=9, mtime=0) as gz:
            gz.write(text)


# A third-party package (docs/upkg-publish.md): a plain stage tree whose top drawers are assigns, a control file, and
# optional postinst/prerm. build-ipk and feed-index are the one builder and indexer callers use (Release Dropper).
EXT_REQUIRED = ('Package', 'Version', 'Architecture', 'Maintainer', 'Description')
EXT_FIELDS = ('Package', 'Version', 'Depends', 'Replaces', 'Conflicts', 'Provides', 'Launch', 'Architecture',
              'Maintainer', 'Description')
EXT_ARCHES = tuple(a for _, a in VARIANTS) + ('all',)


def split_ar(data):
    """[(name, bytes)] of an ar archive (the inverse of _ar)."""
    if data[:8] != b'!<arch>\n':
        raise SystemExit('pkgs: not an ar archive')
    out, i = [], 8
    while i < len(data):
        h = data[i:i + 60]
        size = int(h[48:58])
        out.append((h[:16].decode().strip().rstrip('/'), data[i + 60:i + 60 + size]))
        i += 60 + size + size % 2
    return out


def ext_control(text, where='control'):
    """{field: value} of a third-party control text, in file order, after the spec's checks."""
    c = {}
    for line in text.splitlines():
        if not line.strip():
            continue
        if line[0] in ' \t' or ': ' not in line:
            raise SystemExit('pkgs: %s: want one "Key: value" a line, got %r' % (where, line))
        k, v = line.split(': ', 1)
        c[k] = v.strip()
    bad = [k for k in c if k not in EXT_FIELDS + ('Installed-Size',)]
    miss = [k for k in EXT_REQUIRED if not c.get(k)]
    if bad or miss:
        raise SystemExit('pkgs: %s: unknown fields %s, missing %s' % (where, bad, miss))
    if not re.fullmatch(r'[a-z0-9][a-z0-9+.-]{0,19}', c['Package']) or c['Package'].startswith(('up-', 'upkg-')):
        raise SystemExit('pkgs: %s: Package %r: want [a-z0-9][a-z0-9+.-]*, at most 20 characters, no up- or upkg- prefix' % (where, c['Package']))
    if not re.fullmatch(r'[0-9][0-9A-Za-z.+~]*-r[1-9][0-9]*', c['Version']):
        raise SystemExit('pkgs: %s: Version %r: want <upstream>-r<revision>, e.g. 1.2-r1' % (where, c['Version']))
    if c['Architecture'] not in EXT_ARCHES:
        raise SystemExit('pkgs: %s: Architecture %r: want one of %s' % (where, c['Architecture'], ', '.join(EXT_ARCHES)))
    return c


def ext_ipk_name(c):
    """<Package>_<upstream>_<Architecture>.ipk, held to 30 characters like ipk_name()."""
    n = '%s_%s_%s.ipk' % (c['Package'], c['Version'].rsplit('-r', 1)[0], c['Architecture'])
    if len(n) > 30:
        raise SystemExit('pkgs: %s is %d characters: the Amiga limit is 30 (shorten Package or the version)' % (n, len(n)))
    return n


def build_ext_ipk(stage, control, out, postinst=None, prerm=None):
    """Write the .ipk of one third-party stage tree into <out>; return its path. Byte-equal on a rebuild."""
    stage = pathlib.Path(stage)
    c = ext_control(pathlib.Path(control).read_text(encoding='utf-8'), str(control))
    if 'Installed-Size' in c:
        raise SystemExit('pkgs: %s: Installed-Size is computed, leave it out' % control)
    if not stage.is_dir() or any(p.is_file() for p in stage.iterdir()) or not any(stage.iterdir()):
        raise SystemExit('pkgs: %s: want only drawers at the top (assign names: Libs, C, UP-Term, ...)' % stage)
    long = [str(p.relative_to(stage)) for p in stage.rglob('*') if len(p.name) > 30]
    if long:
        raise SystemExit('pkgs: %s: names over 30 characters: %s' % (stage, ', '.join(long)))
    data_ents, size = _walk(stage, '')
    lines = ['%s: %s' % (k, c[k]) for k in EXT_FIELDS if k in c]
    lines.insert(lines.index('Maintainer: ' + c['Maintainer']) + 1, 'Installed-Size: %d' % ((size + 1023) // 1024))
    scripts = {}
    for key, f in (('postinst', postinst), ('prerm', prerm)):
        if f:
            t = pathlib.Path(f).read_text(encoding='latin-1')
            if not t.startswith('#!/bin/sh\n'):
                raise SystemExit('pkgs: %s: a vsh script starts with #!/bin/sh' % f)
            scripts[key] = t
    out = pathlib.Path(out)
    out.mkdir(parents=True, exist_ok=True)
    f = out / ext_ipk_name(c)
    f.write_bytes(_pack(lines, scripts, data_ents))
    return f


def ipk_control(data):
    """The ./control text of .ipk bytes."""
    m = dict(split_ar(data))
    with tarfile.open(fileobj=io.BytesIO(m['control.tar.gz'])) as tf:
        return tf.extractfile('./control').read().decode()


def content_hash(data):
    """sha256 over the files and links in .ipk bytes. Left out: VERSIONS names the commit of the build, so it changes on
    every release; MANIFEST only repeats the other files; upupdate is the Installer's own helper, the same in every
    package, and a package manager update gains nothing from a new one."""
    h = hashlib.sha256()
    with tarfile.open(fileobj=io.BytesIO(dict(split_ar(data))['data.tar.gz'])) as tf:
        for m in sorted(tf, key=lambda m: m.name):
            if m.isdir() or m.name.rsplit('/', 1)[-1] in ('VERSIONS', 'MANIFEST', 'upupdate'):
                continue
            body = tf.extractfile(m).read() if m.isfile() else m.linkname.encode()
            h.update(('%s %s\n' % (m.name, hashlib.sha256(body).hexdigest())).encode())
    return h.hexdigest()


def contents(d):
    """{(package, architecture): (version, content hash)} of every <d>/*.ipk."""
    out = {}
    for f in sorted(pathlib.Path(d).glob('*.ipk')):
        data = f.read_bytes()
        c = dict(l.split(': ', 1) for l in ipk_control(data).splitlines() if ': ' in l and l[0] != ' ')
        out[c['Package'], c['Architecture']] = (c['Version'], content_hash(data))
    if not out:
        raise SystemExit('pkgs: no .ipk in %s' % d)
    return out


def released_text(d):
    """dist/released.txt for a published release: <d> holds its .ipk files."""
    return ('# What the latest release ships: package, architecture, version, content hash (tools/pkgs.py released).\n'
            '# Written after each release; make dist-check refuses a package that changed and kept its version.\n'
            + ''.join('%s %s %s %s\n' % (k + v) for k, v in sorted(contents(d).items())))


def unbumped(d, released=RELEASED, renamed=RENAMES):
    """The packages of <d>/*.ipk that upkg upgrade skips: the files differ from the release at the same version, or the
    release has the package under an old name at this version or a higher one (opkg then keeps the old package)."""
    old = {}
    for line in pathlib.Path(released).read_text(encoding='utf-8').splitlines():
        if line and line[0] != '#':
            f = line.split()
            old[f[0], f[1]] = (f[2], f[3])
    return ['%s %s' % (k[0], v[0]) for k, v in sorted(contents(d).items())
            if (k in old and old[k][0] == v[0] and old[k][1] != v[1])
            or any(version_key(v[0]) <= version_key(old[o, k[1]][0]) for o in old_names(k[0], renamed) if (o, k[1]) in old)]


def ext_feed(d):
    """Packages text of every <d>/*.ipk (third-party feed), sorted by file name; each control is checked again."""
    blocks = []
    for f in sorted(pathlib.Path(d).glob('*.ipk')):
        data = f.read_bytes()
        c = ext_control(ipk_control(data), f.name)
        if ext_ipk_name(c) != f.name:
            raise SystemExit('pkgs feed-index: %s: its control names it %s' % (f, ext_ipk_name(c)))
        b = ['%s: %s' % (k, v) for k, v in c.items() if k != 'Description']
        b += ['Filename: ' + f.name, 'Size: %d' % len(data), 'SHA256sum: ' + hashlib.sha256(data).hexdigest(),
              'Description: ' + c['Description']]
        blocks.append('\n'.join(b) + '\n')
    if not blocks:
        raise SystemExit('pkgs feed-index: no .ipk in %s' % d)
    return '\n'.join(blocks)


def main(argv):
    if argv[:1] == ['names'] and len(argv) == 1:
        print('\n'.join(r['id'] for r in rows()))
    elif argv[:1] == ['archives'] and len(argv) == 1:
        print('\n'.join(r['archive'] for r in lha_rows()))
    elif argv[:1] == ['get'] and len(argv) == 3:
        print(get(argv[1], argv[2]))
    elif argv[:1] == ['prune'] and len(argv) == 2:
        for n in prune(argv[1]):
            print('dist: deleted stale %s/%s' % (argv[1], n))
    elif argv[:1] == ['index'] and len(argv) == 2:
        sys.stdout.write(index(argv[1]))
    elif argv[:1] == ['ipk'] and len(argv) == 2:
        for n in ipk(argv[1]):
            print(n)
    elif argv[:1] == ['feed'] and len(argv) == 2:
        write_feed(argv[1])
    elif argv[:1] == ['released'] and len(argv) == 2:
        sys.stdout.write(released_text(argv[1]))
    elif argv[:1] == ['check-released'] and len(argv) == 2:
        bad = unbumped(argv[1])
        if bad:
            sys.exit('pkgs: changed or renamed since the last release but the version is not higher, so upkg upgrade never installs '
                     'them: %s. Raise the version in dist/packages.txt or <id>_REVISION in the recipe.' % ', '.join(bad))
    elif argv[:1] == ['build-ipk']:
        import argparse
        a = argparse.ArgumentParser(prog='pkgs.py build-ipk')
        for o in ('--stage', '--control', '--out'):
            a.add_argument(o, required=True)
        a.add_argument('--postinst')
        a.add_argument('--prerm')
        o = a.parse_args(argv[1:])
        print(build_ext_ipk(o.stage, o.control, o.out, o.postinst, o.prerm))
    elif argv[:1] == ['feed-index'] and len(argv) == 2:
        _write_packages(pathlib.Path(argv[1]), ext_feed(argv[1]))
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main(sys.argv[1:])
