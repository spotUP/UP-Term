---
date: 2026-12-20
topic: A1200 has the new kit, tiling run still open
tags: [release, winner, patina, a1200, rig]
status: final
---

# Task

Release UP-Term together with Winner. Finish line: owner eye check done, full tiling run passed, release gate answered by the owner.

# Done

- Kit installed on the A1200, base and add-ons, no reboot. 29 add-ons compared: patina and winner differed, were reinstalled with
  `upkg install --force-reinstall`, and then had 0 differences. The other 27 had 0. Base: only the 5 known lines.
- gtheme on an 8 bit rig: 24 of 24.

# Open, in order

1. Owner eye check on the A1200 (Style > Patina theme, Enter; Settings > Winner). See ledger row A1200-KIT-UPKG for the answer.
2. Full tiling run, `tools/rig/patina_tile_rig.py` with WINNER_BUILD: 33, 34 and 33 of 35 in three runs.
   - `p3_keys`: harness fault, proven. The "Welcome to Winner" window takes Super+Right. End the rig's patina-gui in `s_start`.
   - `float_toggle`: 2 of 3 full runs failed, never alone. Cause unknown, a product fault is not ruled out. Print STATUS in its
     message, then one fresh full run.
   - Findings: `thoughts/shared/release-2026-12-12/rig7-t15-tiling-2026-12-20.md`. Rig 7 is stopped and kept.
3. Release gate. Nothing is pushed. Tags and sha256 in `tools/patina.rev` and `tools/winner.rev` are still "pending".
   Ask the owner before any push, tag, or rename of spotUP/dovetail to spotUP/winner.
4. Small: `winner.1` line 36 says Winner starts from S:User-Startup; it starts from SYS:WBStartup. Fix in the Winner repo.
5. Cleanup: `Rushhours:uptkit1220`, `uptkit1220b`, `uptkit-full` on the A1200, scratchpads 304618539453 and 682536457502, old pins in
   build/patina. Keep `Rushhours:UP-Term-backup-1219` and `ENVARC:Amarchy`. `uptkit1220b/save` holds the settings from before.

# Learnings

- `upkg` refuses a package with the installed version number (rc 20, message only on stderr). Compare first, then
  `--force-reinstall` only what differs.
- A reinstall of upkg-winner stops Winner. Start it with `Run <NIL: >NIL: UP-Term:bin/Winner`; no reboot needed.
- `thoughts/spot/a1200-install/` has the tools: `stat.sh` (remote commands), `drv.sh` (compare, run with zsh).

# Limits

Never reboot the A1200, never a bare Assign. Leave alone: uncommitted CLAUDE.md and stash@{0} in ~/Code/Patina, rigs 5 and 6
(OpenMUI session), build/rig-saved entries from 2026-12-19, the untracked file tools/rig/-.
