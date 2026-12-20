# Patina checks on rig 8, 2026-12-20

Kit: build/up-term-full.lha, 20 Dec 02:42, md5 b9995b0e05add5402a8810c00667c93d, UP-Term dacbe777, pins Patina 6875a6f24f83 and Winner 35c5ab09f63d.
Rig: rig 8, OS 3.1, --max, 800x600 24 bit, Directory Opus as Workbench replacement. Winner, patina-menu, patina-gui and patina-index in
VTC:Apps/bin had the kit's md5s before and after the runs. patina-flat on the rig was not compared.

**The run stopped early: free disk space fell to 1.89 GB, under the 2 GB limit of the brief.** Check 1 is incomplete. Checks 2 and 3 have no rig result.

## Check 1: patina_menu_rig.py (ledger row 2070): INCOMPLETE

ok in the last valid run (22 rows): start, rows_no_terminal, rows_over_terminal, open_timing, type_th, esc_up, enter_slash, viewer_rows, drill_redraw,
enter_th, right_enters, lamiga_minus_sv, app_index (31 of 31), app_categories, dopus_present, dopus_quit, dopus_listers, minimal, cold_launch,
theme_preview_live, theme_list_opens_current, deskpreview_text.

| Row | Result | Verdict |
|---|---|---|
| gtheme, step T15 | FAIL 23 of 24, twice: terminal background after the gruvbox pick is 1a1b26 / 222222, want 282828 | Probably the product limitation in ledger lines 339-344 (no free pens on a deep screen), not a failure to follow the theme. See below |
| pkg_text | FAIL: "a small feed package is not installed" | Harness: the row needs one uninstalled feed package of its list, and the full kit installed them all |
| bar_agents_no_terminal | FAIL: "a terminal window is open: run this row on a fresh rig" | Harness precondition, not rerun |
| theme_enter_back | ok in m5, FAIL in m6 | No verdict: a probe of this agent drove the rig during m6. Rerun |
| theme_preview_per_key | FAIL in m5 (000000 before and after Down, saved theme vantablack); m6 invalid as above | Open. Order dependency on the black saved theme is a guess. Rerun with a non-black saved theme |
| pkg_text_search | steps ok so far, stopped before its verdict | Not finished |
| pkg_text_fail, pkg_text_uhc | not reached | pkg_text_uhc may fail anyway: upkg-uhc did not install (rc 14, ledger 5675/5691) |
| app_icons, group_icons, dopus_absent | not started | Need OS 3.2 and --no-dopus |

T15 evidence: six separate gruvbox picks by a probe all reached 282828, and theme-active held bg = 282828. `penprobe` on this Workbench, after the runs:
`depth 24 entries 32 exclusive -1 -1 exact -1 shared-free 0`, so no new colour can be allocated and a window gets the nearest existing pen. The white
theme (FFFFFF) showed d8dee9 and d4be98, probably for the same reason. Not shown: the pen table at the moment of a T15 failure.

Harness fixes on main, not pushed, not reviewed: 35af72fe (read the menu only once its window is open), a49b3f0e (Rescan apps is under the menu label
Patina; before it app_index gave 22 of 31), 24478a54 (the set-up takes the Patina programs from their pinned builds; before it the pkg_text rows stopped).

### One freeze, cause unknown

12:42:34 to 12:42:54, row right_enters: "the Amiga stopped answering while GetEnv was running (nothing for 25 s, and a ping got no reply)". The host
emulator used 95 % CPU. fs-uae.log held no guru or wild PC line, the debug stream was silent, and guru/ps could not be read because wasabid did not
answer. It did not return after the restart. Same kind as the two "daemon did not answer" stops in row 2070. The run under Stack 262144 was not made.

### Not explained

- After the reboot `List ENVARC:upkg` showed no upkg-winner record, although Winner runs and its install had passed.
- The boot console prints "Can't find UP-Term:Python3".

## Check 2: backdrop after a reboot, 24 and 8 bit: PASS 4 of 4 (later the same day)

Result: deep-backdrop.md, section "After a reboot". The text below is the state before that run.

Expected pixels are in deep-backdrop.md: 24 bit nord 191c23, latte f8f9fb; 8 bit nord 191c23, latte d7d8dc. Pick a theme with patina_desk_rig.py pick(),
then `stop --keep` and `start --max --keep-sys`; `rig.py aga256` sets 8 bit. The WBPattern error was not looked for.

## Check 3: "Not installed (upkg-patina package)": FAIL from source, fixed in 25585839, PASS on screen

The new text "Not installed: upkg-patina" is whole on rig 8 at 800x600. The text below is the state before the fix.

prefs/upprefs.c:466 returns the 35-character text. Its field PG_AM_FLATSTATUS (prefs/prefs_ui.c, row 7, column 0) is 14 characters wide, and ctl_w()
gives 14 * font width + 8, which is 120 pixels with an 8 pixel font. The text needs 280. The field is created with GTTX_Clipped TRUE, so the text is cut.
Proposed fix: widen the field to about 36 characters if the page still fits 640 pixels (column 1 has nothing on row 7), or shorten the text to
"Not installed". No package was removed, so nothing needed to be restored.

## State left

Rig 8 is stopped with --keep. build/rig8 (about 1.7 GB, mostly sys.hdf) holds the full kit. The pkg_text_search run was ended in the middle, so its local feed
setting may still be on that disk: check upkg's feed before trusting package results from this copy.

## Later runs, rig 8 (2026-12-20 afternoon)

- patina_menu_rig on 24 bit, KS 3.1: 22 rows PASS, then bar_agents_no_terminal, pkg_text_search, pkg_text_fail and pkg_text_uhc PASS.
- OS 3.2 without DOpus: app_icons 10 of 10, group_icons 9 of 9, dopus_absent 11 of 11.
- gtheme T15 FAIL, 23 of 24 checks, two runs: after a gruvbox pick the terminal background is 1a1b26 or 222222, want 282828. Six separate gruvbox picks by a probe all gave 282828. Cause not proven; a 24 bit screen without free pens is the guess. An 8 bit run is not made.
- "rename into place failed" when a row put ENV:Patina/prefs back: rig tool, fixed in d84e49d1.
