"""make patina-assets winner-assets: patina_assets.py <patina|winner> <dir>. Fetch the lha and the ipk of the release that
tools/<name>.rev names (up-flat from Patina, up-winner from Winner) and check their sha256."""
import hashlib, pathlib, subprocess, sys

PINS = {'patina': ('up-flat', 'flat_'), 'winner': ('up-winner', '')}   # pin: archive, prefix of its sha256 keys
pin = sys.argv[1]
name, prefix = PINS[pin]
rev = dict(l.split(None, 1) for l in pathlib.Path(__file__).with_name(pin + '.rev').read_text().splitlines()
           if l.strip() and not l.startswith('#'))
rev = {k: v.strip() for k, v in rev.items()}
if rev['tag'] == 'pending':
    sys.exit('[ERROR] tools/%s.rev names no release yet; use `make dist-%s` from the pinned source' % (pin, name[3:]))
out = pathlib.Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
subprocess.run(['gh', 'release', 'download', rev['tag'], '-R', 'spotUP/' + pin, '-p', name + '[._]*', '-D', str(out), '--clobber'], check=True)
for ext, key in (('.lha', 'lha_sha256'), ('.ipk', 'ipk_sha256')):
    found = sorted(f for f in out.glob('*' + ext) if f.name == name + ext or f.name.startswith(name + '_'))
    if len(found) != 1:
        sys.exit('[ERROR] release %s: want one %s*%s, found %s' % (rev['tag'], name, ext, [f.name for f in found] or 'none'))
    f = found[0]
    got = hashlib.sha256(f.read_bytes()).hexdigest()
    if got != rev.get(prefix + key):
        sys.exit('[ERROR] %s sha256 %s, %s.rev says %s' % (f.name, got, pin, rev.get(prefix + key)))
    print('[OK]', f.name)
