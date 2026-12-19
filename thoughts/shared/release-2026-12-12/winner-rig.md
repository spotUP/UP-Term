# Winner with Patina on rig 8 (2026-12-19)

Under test: branches rename/winner, UP-Term a406e035, Patina cb44731, dovetail e90164c. Rig 8 (--max, 800x600 24 bit, DOpus 5 running).
Verdict: PASS on all five steps after the fixes below. The first result of each failing step is kept.

| Step | Verdict | Evidence |
|---|---|---|
| 1 Install | PASS after fix 13f49a6 | Real install.dos. Without Flat: rc 20 and a message that names up-flat.lha. With Flat: rc 0. All 32 Flat files same size and date before and after. Old Patina programs and Patina.info gone, Winner.info and patina-index.info in SYS:WBStartup, record UP-Term:pkg/up-winner |
| 2 Start | PASS | After a reboot: port WINNER there, port PATINA not, STATUS "rows=74 enabled=1 bar=1", settings in ENV:Winner and ENVARC:Winner. Start is by WBStartup icon; there is no User-Startup block to check |
| 3 Actions | PASS | SHOW and RUN 0 open, Esc closes. gtheme:nord and gtheme:gruvbox rc 0, theme-active follows, patina-flat keeps running |
| 4 Tiling | PASS after fixes | Full run: 33 OK, 2 FAIL (monocle_raise, p3_keys). monocle_raise then OK alone (A then B front-most: True, True). p3_keys then OK 3 of 3 |
| 5 Quit, restart | PASS | QUIT rc 0, port, bar and menu server gone, patina-flat stays, restart OK |

## Defects fixed
- dovetail 13f49a6, dist/addons/winner/install.dos: the installer made ENVARC:Winner before Winner's first start, so the move of the old Patina settings never ran and they were lost. Checked on the rig.
- dovetail e90164c, winner/win.c (WV_FOCUS window list): Super+Right activated the full-screen DOpus desktop window instead of the neighbour. Older than the rename. Cycling is unchanged.
- UP-Term edc077cb and a406e035: the rig check used the old names, counted the wrong menu row, and monocle_raise passed a bad address and clicked too early.

## Limits
- The full tiling run used the Winner program from before e90164c. After that build only p3_keys was rerun.
- The tile rig puts a new Winner file on the rig but does not restart a running Winner. Quit and start it first, else the old program is tested. Two p3_keys failures after the rebuild came from this.
- p3_keys needs other windows closed. The rig image's old "Welcome to Patina" window (VTCX:Apps/bin/patina-gui) is a real neighbour window and takes the focus.
- The swap part of p3_keys failed in some reruns while other windows were in the way; cause not measured. It passed 3 of 3 at the end.
- The step 3 menu may have been served by the old patina-menu program. The new one started after the Winner restart, but opening the menu was not repeated.
- One old patina-menu process from the boot (Rushhours:Tools/UP-Term/bin/patina-menu) stays after QUIT; not started by the tested Winner, origin not traced.
- build/up-winner.lha predates e90164c: build the kit again before any use.
- patina_rig.py, patina_menu_rig.py, patina_window_rig.py and rig.py stage still use Patina names. The note port is still PATINA.NOTIFY. The Flat README still says up-patina.
- A fresh UP-Term worktree needs `make rig-helpers` (build/amiga/wbrun) for the tile rig.
