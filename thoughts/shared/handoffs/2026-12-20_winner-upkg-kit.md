---
date: 2026-12-20
topic: Full kit with the new package names (upkg-, Winner), then rig and A1200 checks
tags: [handoff, release, kit, winner, patina, upkg]
status: draft
---

# Task

Build the full kit from local mains with the new names, run the rename rig tests, then install the whole set on
the owner's A1200 for the eye check. Ledger: `thoughts/spot/todos.md` (git-ignored; trust it over memory).

S = `/private/tmp/claude-501/s/501134551527/scratchpad` (the old session's scratchpad; a reboot can clear it).

# State

- Full kit, third try: queued detached through buildq. Result `$S/fullkit3.rc`, log `$S/fullkit3.rc.log`, script
  `$S/fullkit3.sh` (ports-kit-check, amiga, dist, dist-check, dist-full, dist-boot; the ports stage passed earlier).
- Try 2 failed in `dist`: Patina's make got UP-Term's `LHA=` path, found its freshly unpacked sources newer and rebuilt
  `build/host/lha` in place while other targets ran; the next `lha` call died with SIGKILL. Fixed in UP-Term's Makefile
  (`PIN_KIT_VARS = -o $(LHA) ...`). Dry run shows Patina no longer rebuilds it. Winner's dry run stopped earlier, at the
  upkgui stamp, so there it is unproven until the kit passes. That in-place copy caused the SIGKILL is inferred.
- Local mains, NOT pushed: UP-Term, Patina 6875a6f24, winner 35c5ab0 (remote still spotUP/dovetail).
  upterm-ports 0112957 is pushed. Kit worktree: `/Users/spot/Code/upterm-ports/.claude/worktrees/kit-main`.
- No agents and no rigs running. Pins (`tools/patina.rev`, `tools/winner.rev`): tag and sha256 stay `pending` until release.

# Owner decisions

- Prefix `up-` becomes `upkg-` in the next release; `up-term` and `up-term-src` keep their names. upkg-patina stays 1.3.
- No released users yet: no download-first patch, no old-name copies (say so in the release note).
- Development `up-winner` on the A1200 is removed by hand.
- The push approval covered upterm-ports only.

# Next steps

1. Read `fullkit3.rc`. 0: check every `===` stage in the log, then run `tests/test_dist_launch.py` (fails until
   upkg-pi exists). Expect only upkg-* packages plus up-term in `build/ipk`; check that
   `build/dist/upkg-*/Files/install.dos` has `Type ENV:UPTCHECK`.
   Then remove the stale generated `build/dist/up-*` drawers (not up-term).
2. Rig tests on a throwaway rig (7, 8 or 9), one at a time because a rig costs about 1.7 GB of disk. All commands
   start with `UPTERM_RIG=N python3 tools/rig/upkg_rename_rig.py`:
   - `--old $S/rel131 --only upgrade`
   - `--old $S/rel131 --only installer-shell`, then `--only installer-vsh`
   - `--only nostack` (no `--old`)
   Each case deletes the rig's UP-Term drawer and settings. `$S/rel131` holds the v1.3.1 files (72 MB); delete it afterwards.
3. Other rig checks: `tools/rig/patina_oldname_rig.py`, full `patina_menu_rig` run (row 2070), UPKG-RESIZE,
   RIG9-FREEZE repeat, backdrop after reboot in 24 and 8 bit, installer refusal text in upkg,
   width of "Not installed (upkg-patina package)" in Prefs.
4. A1200: ask the owner, install the full new kit, run `tools/rig/a1200_drift.py`, then owner eye check of the theme
   dialog (Style > Patina theme).
5. Release gate: UP-Term main ships only together with Winner; full tiling run first. Ask before any push and before
   renaming spotUP/dovetail to spotUP/winner.

# Gotchas

- Builds only through buildq with a new `--result` name each time. Hooks reject bare make in Bash text; use a script file.
- Rig start from the main checkout needs `UPTERM_ROOT=/Users/spot/Code/UP-Term-workspace` and `--purpose`.
  `$S/r9env.sh` and `$S/kit-latest.sh` point at a removed worktree: do not use. `$S/env.sh` holds a token: do not print.
- A1200 helper: `bash $S/stat.sh <ami.py args>`. Never reboot it, never a bare `Assign X:`.
- Before any rig or A1200 test read `thoughts/shared/research/test-register.md`; add one row after each run.
- Any UP-Term commit outside thoughts, tests and tools/rig makes the drift check call the kit stale.
- On the A1200 delete `Rushhours:uptkit-full` later; keep `Rushhours:UP-Term-backup-1219` and `ENVARC:Amarchy`.
- Not ours, leave alone: uncommitted CLAUDE.md and stash@{0} in ~/Code/Patina, rigs 5 and 6, `build/rig-saved`
  entries from 2026-12-19.

# Artifacts

- `thoughts/shared/plans/2026-12-19_upkg-prefix.md`, `thoughts/shared/release-2026-12-12/upkg-prefix-hand.md`
- `thoughts/shared/release-2026-12-12/deep-backdrop.md`, `thoughts/shared/drafts/2026-12-19-next-release-notes.md`
- `thoughts/shared/research/2026-12-20-ixemul-eintr.md` (fix held until after the release)
