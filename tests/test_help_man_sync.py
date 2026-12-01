#!/usr/bin/env python3
"""help_man_sync: the GETTING STARTED section of man/patina.1 is exactly what tools/gen_patina_help.py makes from
dist/patina.help, and the generated amhelp.inc carries both sections. A hand edit of either side fails."""
import os
import subprocess
import sys
import tempfile

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Patina's sources (patina split S9): the pinned Patina source the patina-src target extracts
pin = [l.split()[1] for l in open(os.path.join(root, "tools/patina.rev")) if l.startswith("commit")][0]
src = os.path.join(root, "build/patina", pin, "src")
gen = os.path.join(src, "tools", "gen_patina_help.py")
help_, man = (os.path.join(src, p) for p in ("dist/patina.help", "man/patina.1"))
kmap = os.path.join(root, "dist/keymap")

r = subprocess.run([sys.executable, "-I", gen, "--check", help_, kmap, man], capture_output=True, text=True)
print(r.stdout.strip() or r.stderr.strip())
if r.returncode:
    sys.exit(1)

with tempfile.TemporaryDirectory() as d:
    inc = os.path.join(d, "amhelp.inc")
    subprocess.run([sys.executable, "-I", gen, help_, kmap, inc], check=True)
    text = open(inc).read()
    for name in ("amhelp_welcome", "amhelp_help"):
        if "static const char %s[]" % name not in text:
            print("[FAIL] amhelp.inc lacks %s" % name)
            sys.exit(1)
    if "{key:menu:root}" not in text:
        print("[FAIL] amhelp.inc lost the placeholders")
        sys.exit(1)
print("[OK] amhelp.inc has both sections with placeholders")
