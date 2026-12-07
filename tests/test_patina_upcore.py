"""Patina pin drift (patina split S8, owner D2 v2): vtcon's copies of the shared sources Patina compiles
(tools/patina-upcore.txt) against the copies in the pinned Patina source (build/patina/<commit>/upcore).

  default   WARN lines for every drifted file, exit 0 (make test)
  --strict  FAIL (exit 1) when a contract file differs or the packages.txt row differs from the pin's (make dist-check)

Contract files are the ones Patina reads or writes the terminal's state through: upconf, settings_def, prefs_core,
keymap, menu_ids, tabprog, upassign. Needs `make patina-src` first; without it the test says so and, strict, fails.
"""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import pkgs

CONTRACT = re.compile(r'(config/(upconf|upconf_rows|keymap)|prefs/(settings_def|prefs_core)|handler/(menu_ids|tabprog|upassign))\.[ch]$')


def lines(path):
    return [l.strip() for l in path.read_text().splitlines() if l.strip() and not l.startswith('#')]


def main(strict):
    commit = dict(l.split(None, 1) for l in lines(ROOT / 'tools/patina.rev'))['commit'].strip()
    src = ROOT / 'build/patina' / commit / 'src'
    if not (src / '.stamp').exists():
        print('[%s] test_patina_upcore: no pinned source at %s (run make patina-src)' % ('FAIL' if strict else 'WARN', src))
        return 1 if strict else 0
    bad = 0
    for rel in lines(ROOT / 'tools/patina-upcore.txt'):
        mine, theirs = ROOT / rel, src / 'upcore' / rel
        if mine.is_file() and theirs.is_file() and mine.read_bytes() == theirs.read_bytes():
            continue
        what = 'differs from' if mine.is_file() and theirs.is_file() else 'is missing in vtcon or the pin:'
        contract = bool(CONTRACT.search(rel))
        print('[%s] %s %s the pinned copy%s' % ('FAIL' if contract and strict else 'WARN', rel, what, ' (contract file)' if contract else ''))
        bad += contract
    # the row is the pin's: every column but consumes (vtcon's said vtcon until S9; now patina, like the pin)
    rows = {r['id']: r for r in pkgs.rows(ROOT / 'dist/packages.txt')}
    pin = {r['id']: r for r in pkgs.rows(src / 'dist/package.txt')}['patina']
    for col in pkgs.COLUMNS:
        if col != 'consumes' and rows['patina'][col] != pin[col]:
            print('[%s] packages.txt patina %s is %r, the pin says %r' % ('FAIL' if strict else 'WARN', col, rows['patina'][col], pin[col]))
            bad += 1
    print('[%s] test_patina_upcore: %d blocking drift(s)' % ('OK' if not bad else ('FAIL' if strict else 'WARN'), bad))
    return 1 if bad and strict else 0


if __name__ == '__main__':
    sys.exit(main('--strict' in sys.argv))
