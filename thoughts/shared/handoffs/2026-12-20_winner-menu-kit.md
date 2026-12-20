---
date: 2026-12-20
topic: New kit with the Winner menu name, A1200 install, release gate
tags: [handoff, release, a1200, winner, patina]
status: draft
---

# Handoff: new kit with the Winner menu name

## Task

Finish line: the new kit is installed and compared on the A1200, the owner has checked it by eye, the remaining rig
checks are run, and the release gate is ready for the owner.

Owner decisions, 2026-12-20:

- Settings > Patina is renamed to Settings > Winner, with "Winner preferences". Done in source.
- Build a new kit first and install it on the A1200 (base and add-ons, over the network, no reboot), compare the
  installed files with the kit, then one eye check of Style > Patina theme. This install is approved.

## Critical References

- Ledger `thoughts/spot/todos.md`: rows A1200-KIT-UPKG (5692), 2070, RIG8-FREEZE-GETENV (5698), 5668, 5690, 5682.
- Install scripts: `thoughts/spot/a1200-install/` (git-ignored). Paths in them point to `Rushhours:uptkit1220b`.
- Findings: `thoughts/shared/release-2026-12-12/patina-checks-2026-12-20.md`, `deep-backdrop.md`.
- Earlier handoff: `thoughts/shared/handoffs/2026-12-20_winner-upkg-kit.md`.

## Recent Changes (local mains, nothing pushed)

- winner aa2a217, Patina a21dfcf: shared keymap, manual, tests.
- UP-Term 39bbe1ae (rename and pins), d84e49d1 (rig file put-back), 740560c4 (findings).
- Theme colour fault on Enter fixed earlier the same day: winner 1bd7d4d + 70f29d2, Patina 55eee86, UP-Term 73189339.
- The kit of 02:42 (md5 b9995b0e05add5402a8810c00667c93d) on the A1200 holds none of these changes.

## Learnings

- `put` over ENV:Patina/prefs fails with "rename into place failed"; ami raises SystemExit, not Exception.
- upkg-patina without needs-base is by design (stand-alone, owner 2026-10-13).
- upkg-dopus is not installed on the A1200 and is left out of `pkgs.script` on purpose.
- The A1200's own libcryptossh.library and FONTS:IBM files are kept by the installer; the drift check lists them.

## Artifacts

- Kit build: log `/private/tmp/claude-501/s/304618539453/scratchpad/kit.rc.log`, exit code in `kit.rc` beside it.
  Script: `thoughts/spot/a1200-install/kit.sh`.

## Next Steps

1. Kit build: exit code 0, `build/amiga/handler.flags` says `BUILD=` with a commit and no `-dirty`, `build/*.lha` are new.
2. Put `build/up-term-full.lha` and the scripts in `Rushhours:uptkit1220b` (create it and `fk` first), unpack, run
   `a1200inst.py` (answer Later to the reboot), then `pkgs.script`, then `uhc.script`. Every `fk/*.rc` must be 0.
   Check the package file names in `pkgs.script` against the new kit. Unpack the kit's `up-term` drawer locally for
   the comparison, then run `drv.sh <log> [package ...]`.
3. Ask the owner for one eye check on the A1200: Style > Patina theme, Enter; and Settings > Winner.
4. gtheme T15 on an 8 bit rig (`patina_menu_rig.py --only gtheme`).
5. Full tiling run: `tools/rig/patina_tile_rig.py` with `WINNER_BUILD` set to the winner pin's build/amiga.
6. Release gate: tags and sha256 in `tools/patina.rev` and `tools/winner.rev`; ask before any push and before renaming
   spotUP/dovetail to spotUP/winner. UP-Term main ships only together with Winner.

## Other Notes

- Never reboot the A1200; never `Assign X:` without a target.
- Leave alone: uncommitted CLAUDE.md and stash@{0} in ~/Code/Patina, rigs 5 and 6 (OpenMUI session), build/rig-saved
  entries from 2026-12-19 and 20261220-122026, the untracked file tools/rig/-.
- Clean up later: scratchpad 304618539453, `Rushhours:uptkit1220` and `Rushhours:uptkit-full`, old pins in build/patina
  (479 MB). Keep `Rushhours:UP-Term-backup-1219` and `ENVARC:Amarchy`.
