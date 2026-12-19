# Winner split, step 5 (Release A): second pin in UP-Term

Branch `rename/winner`, worktree `/Users/spot/Code/UP-Term-wt-winner`, start 01a5468f, head ff9d06fe. Not pushed, not merged.
Main has one commit more (c1dbec03, a rig test); not merged into the branch. A trial merge has no conflicts.

## Commits
- 293fd4e0 Pin Winner beside Patina and build each package from the repo that owns it
- 8863262c Rig tools: start Winner and read its settings from ENV:Winner
- afd43104 Name Winner and Flat in the installer, uninstaller, preferences and docs
- ff9d06fe Tests: follow the files that moved to the Winner pin

## Pins
- `tools/winner.rev` = e90164cd210b16d663fb05d2d8f4bfe7062cc9b1: window manager, package up-winner 1.7, drawer dist/addons/winner, kit target dist-winner.
- `tools/patina.rev` = cb447310d187adeea6d63bce20d50fae5ef0a65f: the look only, package up-flat, id flat. Winner's own tools/patina.rev names the same commit.
- Both commits are local only. Other checkouts need these branches until they are pushed.

## Decisions
- tools/kitsize.py owns the mapping package to pin (WINNER_SRC, addon_dir, parts_file); tests and tools read it there.
- Rig tools: names changed, tool file names and PATINA_* environment sentinels kept.
- Upgrade: the rename row up-patina to up-winner is in the package table; rig setup also Breaks and removes the old Patina name.
- Release A only: nothing from step 2 / release B.

## Checks
- kit.rc 0 (up-winner.lha and up-flat.lha built); pins.rc 0; test_patina_upcore.py --strict rc 0, no blocking drift.
- 225 affected tests ran. The tests changed after that run were rerun: all rc 0 (stage_rig, gui_rig_setup_breaks_any_copy, menu_rig_stale_guard, rig_ixp6, dist_addons, dist_packages, dist_manifest, dist_iconlib, dist_installer, dist_safeoff, dist_versions, dist_ipk, menu_on_move, qmark_commands, wb_lock_guard, wbstartup_icons, build_stamp). test_uptelnetd failed once, then rc 0 on a rerun; cause not found.
- No Amiga and no rig run.

### Still failing, 37 files
Same rc on main (27; return codes compared, not every message): chkabort_suite (muiredir not listed), installer_rig_args, installer_rig_reboot_libs, keymap_amiga_alloc and nobreak (need a file argument), menu_rig_row_abort, rig_late_sysreq, rig_reboot, rig_slow_boot, rig_start_assign_race, rig_start_exit, rig_start_race, kit_ixnet_guard, rig_clear, rig_dopus_os_default, rig_fsuae_log, rig_handler_fallback, rig_help, rig_kit, rig_screenmode, rig_stage, rig_start_guards, rig_sysreq_capture, rig_tmux_guard, rig_uhc_stays, rig_upterm_bin, rig_watchdog.

Pass on main, fail here:
- Same failure in a clean export of 01a5468f, so not from this branch: rig_a500_user_startup, rig_fixtures (fingerprint test), rig_kit_shadow_keymap, rig_kit_stamp, tools/test_rig_upterm, installer_rig_exception_verdict. The last needs `make rig-helpers`. The first, fourth and fifth miss programs (vsh, UP-Term-Prefs) in the boot shadow list, and build/amiga/vsh is not built here. For rig_fixtures and rig_kit_shadow_keymap the missing build is only the likely cause.
- dist_launch: build/up-pi.lha not built here. dopus_toolbar: build/lucide/lucide-static-1.66.0.tgz not downloaded here.

Not compared on main:
- cube_check: no PIL module.
- host_deps: build/render_host does not rebuild when copper/piccopper.h, ca.h or ca_amiga.h changes. The rule and the headers are unchanged since 01a5468f, so the gap is older than this branch. Its target list also names build/patina_host, which no longer exists.

## Real differences between the repos (reported, not edited)
- engine/vtengine.h: UP-Term newer (vt_full_pending, vt_scroll_pending, vt_scroll_as_redraw) than both pins.
- render/amiga_render.h: UP-Term newer (cursor_late, vr_copper_state).
- engine/vtengine.c differs and is in no list; newer side not checked.
- tests/data/flat_glyph_golden.inc: the pins are newer.
- tools/mkversions.sh: UP-Term newer.
- dist/bar.conf in UP-Term is an orphan; it differs from Winner's in two header lines only.

## Found, older than this branch, left as is
- tools/rig/a1200_drift.py reads only the base install.dos, so it does not see either add-on. tests/test_a1200_drift.py is pytest style without a main: run as a file it runs nothing, so its rc 0 is no proof.
- UP-Term-Prefs looks for UP-Term:bin/patina-flat, but up-flat installs in Flat:. "Not installed" can show while Flat is installed and stopped.

## Left
- Merge to main, then rerun there the 8 tests that pass on main and fail here.
- Push the Patina and Winner branches before another checkout builds these pins.
- Rig check of an upgrade from up-patina to up-winner.
- Remove the worktree after the merge (main session).
