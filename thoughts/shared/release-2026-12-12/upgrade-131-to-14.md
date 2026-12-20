---
date: 2026-12-20
topic: Upgrade of a released UP-Term 1.3.1 system to the 1.4 kit
tags: [release, upgrade, rig, winner, patina]
status: complete
---

# Upgrade from 1.3.1 to 1.4

Verdict: PASS on rig 7 (emulated, 800x600, RIG_NO_BUILD=1), with the kit in `build/` made at 6d2b0626.
Nothing was rebuilt and no product code was changed.

## Start point

- The released 1.3.1 files were installed. VERSIONS on the rig: `UP-Term 1.3 d6cec71e`, `up-patina 1.6 d6cec71e`,
  `up-flat 1.2 d6cec71e`. The base of release v1.3.1 calls itself 1.3. The installed `Patina` has the md5 of the
  released archive's.
- Settings changed, all different from the defaults: theme gruvbox; bar clock `%H.%M day %d` and CPU segment off;
  tiling on, gap 11, layout master-stack, ratio 65; key super+j bound to a probe command in `keymap.user`.

## Runs

| Run | Old Patina | Route |
|---|---|---|
| A | running | base 1.4 `install.dos`, `upkg update`, `upkg upgrade`, then Winner by hand, then a rig reboot |
| B | not running | as A, without the reboot |
| C | running | base 1.4 `install.dos`, then `install.dos` of the upkg-patina and upkg-winner archives |
| D | (after C) | `upkg update`, `upkg upgrade` on the system that C left |

The local feed was used, because 1.4 is not published.

## Results

| Check | Result | Evidence |
|---|---|---|
| Return codes | PASS | 0 for every install, update and upgrade step |
| Versions | PASS | UP-Term 1.4, upkg-winner 1.7, upkg-patina 2.0, all 6d2b0626 |
| Old package records gone | PASS for A, B, D | only upkg-patina 2.0-r1 and upkg-winner 1.7-r1; run C: see observation 1 |
| Old Patina process gone | PASS | 1 before, 0 after. In A the old package's removal quits it; in C it still ran when Winner's installer started, and that installer quit it (`upkg-winner` `install.dos` lines 289-294) |
| `UP-Term:bin/Patina` gone | PASS | all runs |
| Winner runs after install | PASS | started by hand, as the installer tells the user; it does not start itself (line 475) |
| Winner runs after reboot (A) | PASS | one Winner process, started from SYS:WBStartup; port WINNER answers |
| One window manager only | PASS | Winner 1, Patina 0; WBStartup holds only Winner.info and patina-index.info |
| Settings carried over | PASS | `prefs`, `bar.conf`, `tile` byte-identical between the old Patina and the Winner drawer in ENVARC: and ENV:, in runs A, B and C; `keymap.user` unchanged |
| Settings in effect after reboot (A) | PASS | bar text `18.09 day 20`, no CPU segment; AMTILE `on ... master-stack 1 65`; two shells at x 11 width 498 and x 520 width 269, so gap 11 and ratio 65 percent; super+j ran the probe |
| Theme kept | PASS | Workbench colours 282828 161616 d4be98 7daea3, equal to the gruvbox roles, also after reboot |
| No old startup lines | PASS | User-Startup lines that name Patina, Winner or Flat are the same Flat-Pens block before and after |
| No requester or error | PASS | window list: only "Welcome to Winner", "Winner bar" and the Directory Opus windows |

## Observations (no fix needed for 1.4)

1. Run C leaves the package manager's own list at up-patina 1.6 and up-flat 1.2, because an archive installer does not
   write that list. The next `upkg upgrade` (run D) replaced both entries, rc 0; Winner kept running and the checked settings
   stayed. It prints two harmless warnings: `Uninstall does not exist, nothing to uninstall; continuing`.
2. `upkg upgrade` prints `Not upgrading package up-flat which is marked replace (flags=0x184).` The upgrade is complete.
3. The AmTile process of 1.6 keeps running until the reboot. It worked with Winner in all runs.
4. "Welcome to Winner" opens at the first start and again after the reboot, until its box is ticked
   (`winner/winner.c:290`, `patina/help_core.c:142`).
5. `rig.py reboot` ended with rc 1: the boot console said `Can't find UP-Term:Python3`. This comes from the test setup:
   the rig image has the `UP-Term python` block in User-Startup, and the test's clean base has no Python3 drawer.
   `oldname-crash.md` and `patina-checks-2026-12-20.md` record the same message. The rig booted and was used for the checks.

## Not checked

- The real A1200, and the Installer program's Update page: the base was updated with its `install.dos` directly.
- A reboot after runs B, C and D.
- A reboot between the 1.3.1 install and the upgrade: the rig puts the programs of this build over the installed ones at
  boot. Old Patina was therefore started with Run, not from WBStartup. For the same reason the reboot in run A may have
  used this build's copies of the 1.4 programs.
- Other add-ons of 1.3.1 (only up-patina and up-flat were installed), and the published feed.

The sentence in the release notes draft (line 51) that the quit and carry-over lines do not rest on a rig run can go.
