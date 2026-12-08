"""make patina-assets: fetch up-patina.lha, Flat.lha and their ipks of the Patina release in tools/patina.rev, check their sha256.
Flat (PFP-4, Patina 1.3 on) is fetched only when patina.rev names its sha256 (flat_lha_sha256, flat_ipk_sha256): a pin of
an older release, whose up-patina still carries the flat look, has no Flat assets and needs none. A rev that names them
and a release that lacks them is an error, never a skip."""
import hashlib, pathlib, subprocess, sys

rev = dict(l.split(None, 1) for l in pathlib.Path(__file__).with_name('patina.rev').read_text().splitlines()
           if l.strip() and not l.startswith('#'))
rev = {k: v.strip() for k, v in rev.items()}
if rev['tag'] == 'pending':
    sys.exit('[ERROR] tools/patina.rev names no Patina release yet (S10); use `make dist-patina` from the pinned source')
out = pathlib.Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
assets = [('up-patina', ''), ('Flat', 'flat_')] if 'flat_lha_sha256' in rev or 'flat_ipk_sha256' in rev else [('up-patina', '')]
if len(assets) == 1:
    print('[INFO] tools/patina.rev names no Flat sha256: release %s predates Flat, fetching up-patina only' % rev['tag'])
for name, prefix in assets:
    subprocess.run(['gh', 'release', 'download', rev['tag'], '-R', 'spotUP/patina', '-p', name + '[._]*', '-D', str(out), '--clobber'], check=True)
    for ext, key in (('.lha', 'lha_sha256'), ('.ipk', 'ipk_sha256')):
        found = sorted(f for f in out.glob('*' + ext) if f.name == name + ext or f.name.startswith(name + '_'))
        if len(found) != 1:
            sys.exit('[ERROR] release %s: want one %s*%s, found %s' % (rev['tag'], name, ext, [f.name for f in found] or 'none'))
        f = found[0]
        got = hashlib.sha256(f.read_bytes()).hexdigest()
        if got != rev.get(prefix + key):
            sys.exit('[ERROR] %s sha256 %s, patina.rev says %s' % (f.name, got, rev.get(prefix + key)))
        print('[OK]', f.name)
