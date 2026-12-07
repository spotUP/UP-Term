"""make patina-assets: fetch up-patina.lha and the ipk of the Patina release in tools/patina.rev, check their sha256."""
import hashlib, pathlib, subprocess, sys

rev = dict(l.split(None, 1) for l in pathlib.Path(__file__).with_name('patina.rev').read_text().splitlines()
           if l.strip() and not l.startswith('#'))
rev = {k: v.strip() for k, v in rev.items()}
if rev['tag'] == 'pending':
    sys.exit('[ERROR] tools/patina.rev names no Patina release yet (S10); use `make dist-patina` from the pinned source')
out = pathlib.Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
subprocess.run(['gh', 'release', 'download', rev['tag'], '-R', 'spotUP/patina', '-p', 'up-patina*', '-D', str(out), '--clobber'], check=True)
for ext, key in (('.lha', 'lha_sha256'), ('.ipk', 'ipk_sha256')):
    f = next(out.glob('up-patina*' + ext))
    got = hashlib.sha256(f.read_bytes()).hexdigest()
    if got != rev[key]:
        sys.exit('[ERROR] %s sha256 %s, patina.rev says %s' % (f.name, got, rev[key]))
    print('[OK]', f.name)
