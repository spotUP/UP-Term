"""Pin drift (patina split S8, owner D2 v2): vtcon's copies of the shared sources Patina and Winner compile
(tools/patina-upcore.txt) against the copies in both pinned sources (build/{patina,winner}/<commit>/src/upcore).
Each repository carries only the files it compiles; a listed file that no pin carries is missing.

  default   WARN lines for every drifted file, exit 0 (make test)
  --strict  FAIL (exit 1) when a contract file differs or the packages.txt row differs from the pin's (make dist-check)

Contract files are the ones the two read or write the terminal's state through: upconf, settings_def, prefs_core,
keymap, menu_ids, tabprog, upassign. Needs `make patina-src winner-src` first; without it the test says so and, strict, fails.
"""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import pkgs

CONTRACT = re.compile(r'(config/(upconf|upconf_rows|keymap)|prefs/(settings_def|prefs_core)|handler/(menu_ids|tabprog|upassign))\.[ch]$')


def lines(path):
    return [l.strip() for l in path.read_text().splitlines() if l.strip() and not l.startswith('#')]


# pin (tools/<pin>.rev, build/<pin>) -> its row in packages.txt
PINS = {'patina': 'flat', 'winner': 'winner'}


def main(strict):
    level = 'FAIL' if strict else 'WARN'
    srcs = {}
    for pin in PINS:
        commit = dict(l.split(None, 1) for l in lines(ROOT / 'tools' / (pin + '.rev')))['commit'].strip()
        srcs[pin] = ROOT / 'build' / pin / commit / 'src'
        if not (srcs[pin] / '.stamp').exists():
            print('[%s] test_patina_upcore: no pinned source at %s (run make %s-src)' % (level, srcs[pin], pin))
            return 1 if strict else 0
    bad = 0
    for rel in lines(ROOT / 'tools/patina-upcore.txt'):
        mine = ROOT / rel
        theirs = {pin: src / 'upcore' / rel for pin, src in srcs.items() if (src / 'upcore' / rel).exists()}
        contract = bool(CONTRACT.search(rel))
        whats = []
        if not mine.exists() or not theirs:
            whats = ['is missing in vtcon or both pins']
        for pin, f in theirs.items() if mine.exists() else ():
            # a directory entry (third_party/roadshow-netinclude/): every file the pin carries
            for g in sorted(f.rglob('*')) if f.is_dir() else [f]:
                m = mine / g.relative_to(f) if f.is_dir() else mine
                if not g.is_dir() and not (m.is_file() and m.read_bytes() == g.read_bytes()):
                    whats.append('differs from the %s pin\'s copy%s' % (pin, ': %s' % g.relative_to(f) if f.is_dir() else ''))
        for what in whats:
            print('[%s] %s %s%s' % (level if contract else 'WARN', rel, what, ' (contract file)' if contract else ''))
        bad += contract and bool(whats)
    # each row is its pin's: every column but consumes
    rows = {r['id']: r for r in pkgs.rows(ROOT / 'dist/packages.txt')}
    for pin, pid in PINS.items():
        theirs = {r['id']: r for r in pkgs.rows(srcs[pin] / 'dist/package.txt')}[pid]
        for col in pkgs.COLUMNS:
            if col != 'consumes' and rows[pid][col] != theirs[col]:
                print('[%s] packages.txt %s %s is %r, the %s pin says %r' % (level, pid, col, rows[pid][col], pin, theirs[col]))
                bad += 1
    print('[%s] test_patina_upcore: %d blocking drift(s)' % ('OK' if not bad else level, bad))
    return 1 if bad and strict else 0


if __name__ == '__main__':
    sys.exit(main('--strict' in sys.argv))
