"""make patina-assets winner-assets: patina_assets.py <patina|winner> <dir>. Fetch the lha and the ipk of the release that
tools/<name>.rev names (upkg-patina from Patina, upkg-winner from Winner) and check their sha256."""
import hashlib, pathlib, subprocess, sys

# pin: archive, prefix of its sha256 keys, id of its row in dist/packages.txt
PINS = {'patina': ('upkg-patina', 'flat_', 'flat'), 'winner': ('upkg-winner', '', 'winner')}
pin = sys.argv[1]
name, prefix, pkg_id = PINS[pin]
rev = dict(l.split(None, 1) for l in pathlib.Path(__file__).with_name(pin + '.rev').read_text().splitlines()
           if l.strip() and not l.startswith('#'))
rev = {k: v.strip() for k, v in rev.items()}
if rev['tag'] == 'pending':
    sys.exit('[ERROR] tools/%s.rev names no release yet; use `make dist-%s` from the pinned source' % (pin, pkg_id))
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
