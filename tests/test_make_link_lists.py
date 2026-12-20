#!/usr/bin/env python3
"""Link lists carry the provider of every symbol leaf_core.c needs.

patina/leaf_core.c calls gte_dirty, gte_row and gte_row_label, defined in
render/gthemes_core.c. build/amiga/wbrun and build/amiga/jobprobe linked
leaf_core.c without it, so `make rig-helpers` failed with "undefined symbol
_gte_dirty". This test expands the real link recipes with `make -n -B` (variables
resolved, nothing compiled) and checks, for each (user, provider) pair in PAIRS,
that every link line naming the user also names the provider exactly once.

It also checks that wbrun is built for the 68000: ami.py open runs it on the
--a500 rig, where the 68020 build crashes the machine (WBRUN-68000-GURU).
"""
import os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
# Patina, patina-menu and patina-gui link in Patina now (patina split S9); jobprobe is gone: wbrun is vtcon's one user
TARGETS = ["build/amiga/wbrun"]
PAIRS = [("patina/leaf_core.c", "render/gthemes_core.c")]
MIN_LINES = 1


def link_lines():
    out = subprocess.run(["make", "-n", "-B"] + TARGETS, cwd=ROOT, capture_output=True,
                         text=True).stdout
    lines = []
    for ln in out.splitlines():
        m = re.search(r" -o (\S+)", ln)
        if m and ".c" in ln and not re.search(r" -c ", ln):
            lines.append((m.group(1), ln.split()))
    return lines


def names(word, path):
    # patina.mk names $(PATINA)/patina/... absolute and the pinned overlay's
    # build/patina/<commit>/moved/render/...: the same file under a prefix
    return word == path or word.endswith("/" + path)


lines = link_lines()
bad = []
found = {}
for user, provider in PAIRS:
    users = [(t, w) for t, w in lines if any(names(x, user) for x in w)]
    found[user] = len(users)
    if len(users) < MIN_LINES:
        bad.append("only %d link lines name %s, need %d (parser found nothing?)"
                   % (len(users), user, MIN_LINES))
    for target, words in users:
        n = sum(names(x, provider) for x in words)
        if n == 0:
            bad.append("%s links %s without %s" % (target, user, provider))
        elif n > 1:
            bad.append("%s names %s %d times (double definition)" % (target, provider, n))
for target, words in lines:
    cpus = [x for x in words if x.startswith("-cpu=")]
    if cpus != ["-cpu=68000"]:
        bad.append("%s is built with %s, need -cpu=68000" % (target, cpus))
if bad:
    print("[FAIL] make_link_lists:\n  " + "\n  ".join(bad))
    sys.exit(1)
print("[OK] make_link_lists: %d link lines name leaf_core.c, each with gthemes_core.c once"
      % found[PAIRS[0][0]])
