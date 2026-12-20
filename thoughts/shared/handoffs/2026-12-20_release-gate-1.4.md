---
date: 2026-12-20
topic: UP-Term 1.4 release, approved, upgrade test first
tags: [release, winner, patina, kit]
status: final
---

# Task

Release UP-Term 1.4 with Patina 2.0 and Winner 1.7. Ledger: `thoughts/spot/todos.md`, rows UPGRADE-131-14 and RELEASE-GATE-1.4.

# Owner's answers (2026-12-20)

- Test the upgrade from 1.3.1 with the old Patina running BEFORE any release.
- Rename spotUP/dovetail to spotUP/winner and push main of UP-Term, Patina and Winner: approved, done.
- Publish Patina v2.0 and Winner v1.7: approved, after the upgrade test passes. The source tag v1.4 in spotUP/UP-Term is part of the same answer.
- UP-Term v1.4 on spotUP/UP-Term-releases: create it as a DRAFT only. Ask the owner, with the notes, before it goes live as Latest.

# Done

- Repository renamed, local remote of ~/Code/Winner set to spotUP/winner.
- Pushed: UP-Term 6d2b0626, Winner 82cf371 (CI green), Patina d1bbf15 (CI green). Patina's first CI run failed: gcc on Linux
  refused an unset variable in tests/test_flat_core_patina.c. Test-only fix in d1bbf15, so the Patina pin (7c67b722) is one commit behind.
- Proof kit 1.4 at 6d2b0626: rc 0 for every stage, and test_dist_ipk, _versions, _manifest, _slim OK. It is in build/ and serves the upgrade test.
- A1200: the three uptkit drawers are deleted. The settings from before are in `Rushhours:UP-Term-save-1220` (14 files).
- Local: old pins in build/patina (kept 7c67b722 and the released 97a535ff) and scratchpads 304618539453 and 682536457502 are deleted.

# Next steps

1. Opus agent: the upgrade test. Brief: `thoughts/spot/brief-upgrade-131-14.md`. A product fault is fixed and the test repeated before step 2.
2. Patina and Winner: `make release-assets` in each, release v2.0 and v1.7 with the lha and ipk files. Tag the commit the assets are built from.
3. Set commit, tag and sha256 in `tools/patina.rev` (d1bbf15 or later) and `tools/winner.rev`, run `make patina-assets winner-assets`, commit.
4. Re-cut the kit with no commit while it builds (the handlers embed HEAD), rerun the four tests, push UP-Term main, tag v1.4 on the built commit.
5. Draft release v1.4 on spotUP/UP-Term-releases (RULES.md "Release steps"), check the asset count against the index.
   Notes: `thoughts/shared/drafts/2026-12-19-next-release-notes.md` without its last section "For the owner". Then ask the owner.

# Learnings

- Kit builds need `UPTERM_ROOT=/Users/spot/Code/UP-Term-workspace`,
  `UPTERM_PORTS=/Users/spot/Code/upterm-ports/.claude/worktrees/kit-main`, `PATINA_GIT=/Users/spot/Code/Patina`,
  `WINNER_GIT=/Users/spot/Code/winner`. Script: `thoughts/spot/kit14.sh`
  (stages ports-kit-check, amiga, dist, dist-check, dist-full, dist-boot, through buildq).
- `tests/test_dist_slim.py` run by hand needs `PORTS_KIT=<kit-main>/build/kit/userland`.
- "FAIL 2 broken: seen" in the kit log is output of tests/test_rig_verdicts.py, not a failure.
- The released kit 1.3.1 uses the old package names up-patina 1.6 and up-flat 1.2.

# Limits

Never reboot the A1200, never a bare Assign. Leave alone: uncommitted CLAUDE.md and stash@{0} in ~/Code/Patina, rigs 5 and 6
(OpenMUI session), build/rig-saved entries from 2026-12-19, the untracked file tools/rig/-.
Keep `Rushhours:UP-Term-backup-1219`, `Rushhours:UP-Term-save-1220` and `ENVARC:Amarchy`.
