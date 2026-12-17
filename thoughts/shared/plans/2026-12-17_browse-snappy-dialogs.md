---
date: 2026-12-17
topic: upkg browse snappiness and in-browser dialogs (ledger rows BROWSE-SNAPPY and BROWSE-DIALOGS)
tags: [upkg, browse, libupkgui, opkg, plan]
status: approved
---

# upkg browse: snappy + dialogs, close-out plan

Ledger rows: thoughts/spot/todos.md BROWSE-SNAPPY (line 1106) and BROWSE-DIALOGS (line 1123).
Owner rule: plan first, owner reviews before any code.

## Headline

Both row designs already landed in October 2026. The 2026-12-13 triage kept both rows open as "no fix found"
because it looked for the wrong evidence (the rows still describe dist/upkg-browse, which was deleted).
What is missing is (a) a run on current main and an owner A1200 verdict, and (b) three small leftovers:
the full feed reload after every action, no key flush after the plain-window paths, and no measured timing.
This plan closes the rows with the least new code.

## Goal (owner's words)

- 2026-10-22: "long pauses when pressing enter to view info and generally between views",
  "doesnt feel snappy as one would expect from a tui app".
- 2026-10-21: "i dont want to leave the browser when i manage files in it, i want it to open dialogs with
  info and actions keyboard navigatable".

Done = the owner on the A1200 says browse feels snappy, and every action (info, install, remove, upgrade,
refusals) stays inside the browser with the chosen colours.

## Current state: what exists

All paths in upterm-ports (/Users/spot/Code/UP-Term/upterm-ports). Browse source lives in opkg patches;
the applied tree is build/src/opkg (line numbers below are from that tree).

| Row design item | State | Where |
|---|---|---|
| One long-lived browser, no upkg-ui process per view | LANDED: `upkg browse` is C inside upkg (opkg-cl), no script | patch 0025 (b15b97b, 1a0e9ff); later edits 0029 0030 0034 0040 0041 0044 0046 0048 0049 0056; libopkg/upkg_browse.c:360 `upkg_browse` |
| dist/upkg-browse thin wrapper / removed | REMOVED | UP-Term 8bb5ee44; keymap points at `upkg browse` (ADDONS-RUN, ledger 1862) |
| `upkg list-browse` writing PREFIX.rows/.info | SUPERSEDED, removed in 0025 | rows come from libopkg/upkg_rows.c `upkg_rows_load` (:163) |
| Feed+status load once | LANDED | src/opkg.c:752-756 loads once at start |
| Info from memory, Enter = no process | LANDED | opkg_cmd.c:1193 `upkg_browse_info` (pkg_hash + open_memstream); host check pkgs/opkg/check/browse_tty.sh counts 0 children for Enter+Back |
| Info box, scrolling, action buttons by keys | LANDED | upkg_browse.c:338 `info_box`, buttons Install / Upgrade,Remove / Remove,Back; ui.c K_TEXTBOX |
| Message box for refusals | LANDED | upkg_browse.c:134 `msg` -> ui.c `ui_message` (K_MSGBOX): "already installed", "not installed", "no newer version" |
| Remove yes/no in-process | LANDED | upkg_browse.c:293 `act`, K_YESNO default No |
| Output box live while the action runs | LANDED | upkg_browse.c:145-235 sink -> `ui_program_line`; upkg_wrap.c `upkg_set_sink`; xsystem pipe; 0024 line buffering; check 3df6a83 fails a buffered build |
| Interactive packages with curses not active | LANDED | upkg_browse.c:188-212: `ui_suspend` (def_prog_mode + endwin), plain run, "Press Return", `ui_resume` |
| Actions in-process via libopkg | LANDED | upkg_rows.c:270 `upkg_rows_run_names` -> `opkg_cmd_exec`; package scripts still sh children (unavoidable) |
| Colours upgrade yellow / installed green / new cyan / available plain | LANDED | upkg_browse.c:71 `row_colour`; colour table fix eaf3118 (ui.c, check colorlate.sh) |
| "new" = since last update (.prev) | LANDED | patch 0023, `upkg list-new` |
| Input flush before a dialog answers | PARTLY: only after the output box | ui.c:914 `flushinp()` in `ui_program_done`; none in `ui_resume` (ui.c:1069) |
| libupkgui split, no copied widgets | LANDED | 45d8ff4; pkgs/upkg-ui/src/ui.c, chrome.c; upkg-ui binary keeps --msgbox/--textbox/--programbox for upkg-ask |

Proof runs on record (all pre-date patches 0041-0063):
- Phase 4 (script era) rig 4 12/12: thoughts/shared/research/2026-10-21_phase4-browse-rig.md.
- In-process browse: rig 4 upkg_browse_rig.py 13/13 after the colour fix (2026-10-23, research/2026-10-22_browse-libopkg.md "R1");
  rig 8 upkg_browse_rig 13/13 + upkg_browse_extra_rig 13/13 (2026-10-26, ledger 2445). So row 1123's
  "no record of the Phase 4 rig run" is wrong; the record is in those files.
- No owner A1200 verdict on snappiness of the in-process browse is recorded (ledger grep "snapp", "browse" + "A1200").

## What is still slow or loose (read in source, not measured)

1. After every install/remove/upgrade, `hash_reload` (upkg_rows.c:262-268) drops the hash and re-parses
   every feed list plus the status files. UPKG-SPEED (ledger 1104) measured the feed+status load at about
   3 s on an A1200. Feeds do not change on install/remove/upgrade; only the status does.
2. `ui_resume` (ui.c:1069) does not flush keys. After the interactive path (upkg_browse.c:198-208) and the
   Launch path (:439-441), keys typed into the plain window can answer the list.
3. Each view does `erase()` + full draw (ui.c:497-499). On a vtcon console at 640x256 this may be a
   visible full repaint per view; unmeasured.
4. Startup load (~3 s A1200) is the same one-off cost as any `upkg` run. Caching the parsed index is
   UPKG-SPEED item 3, not this plan.

## Design (what changes)

Nothing in the architecture. One browser process stays; dialogs stay as they are. Changes are only:

- D1 Measure first: time each transition on the A1200 (or rig --a1200): start to list, Enter to info box,
  Back to list, action end to list. Owner's feel is the gate; numbers decide whether D2/D3 are needed.
- D2 Status-only reload after an action (if D1 shows the post-action pause matters): reload status files
  without re-parsing feeds. Needs a libopkg-level reset of installed state on the existing hash
  (pkg->state_status/state_want/installed_files) or a cached copy of the parsed feed set. Root-level in
  libopkg, inside a new or existing upkg patch; the full reload stays for `update`.
- D3 Key flush on resume: `flushinp()` in `ui_resume` (ui.c:1069), one line, covers interactive installs,
  Launch, and every future suspend caller (patina-menu links libupkgui too; a flush there is also correct).
- D4 Redraw cost: only if D1 shows a visible repaint, replace the per-view `erase()` with ncurses'
  own diff (draw the frame once, `werase` only the body). Not planned unless measured.

## Phases

Each phase: edit in build/src/opkg and commit there BEFORE `make opkg` (make re-extracts and deletes
uncommitted work), then `make opkg-patches` and keep only the touched patch (it renumbers 0001-0024 headers;
restore those from git). Builds go through `~/.claude/bin/buildq --purpose "<session>: browse-snappy" --result <scratchpad>/browse.rc -- <cmd>`; one upkg build in the queue at a time.

### Phase 0: verify current main (no code)
- Run tools/rig/upkg_browse_rig.py and tools/rig/upkg_browse_extra_rig.py (B3, B4) on a fresh rig with a
  kit from current upterm-ports main. Files: none. Test: both PASS. Proves the landed design still works
  after 0041-0063.
- Owner A1200 check (needs a kit with current upkg; which upkg the A1200 has now is unverified):
  in the Shell `upkg browse`; Down to up-vim; Enter (info box); Back; Enter, Install; OK; Enter, Remove, y;
  OK; `i` on an installed row (message box); q. PASS = no Shell text between screens, colours as chosen,
  and the owner calls it snappy. FAIL = owner names the slow step.
- If PASS with no slow step: tick both rows with the proofs, skip Phases 1-3 (D3 still recommended).

### Phase 1: measure (only if Phase 0 owner check names a slow step)
- Add an env-gated timing line (UPKG_BROWSE_TRACE=1: ms per transition to a file in T:) in upkg_browse.c,
  or time from the rig with wasabi screen polling. Files: libopkg/upkg_browse.c (patch 0025 chain).
  Test: rig --a1200 run prints the four timings; host check that the trace is silent when unset.

### Phase 2: fixes the numbers pick
- D3 always: pkgs/upkg-ui/src/ui.c `ui_resume` + `flushinp()`. Test: new host check
  pkgs/upkg-ui/check/resumeflush.sh (pty: suspend, type a key, resume, the menu must not see it); fails before.
- D2 if post-action > ~1 s: libopkg status-only reload, new patch (next free number after 0063).
  Files: libopkg/upkg_rows.c `hash_reload`, libopkg/pkg_hash.c. Test: host check in pkgs/opkg/check that
  install then remove from browse shows correct row kinds (installed -> available -> installed) and that
  `update` still does the full reload; rig upkg_browse_rig.py colour steps (green 0 -> N -> 0).
- D4 only if measured.

### Phase 3: kit + owner check
- Kit rebuild with the new upkg (`make dist`, buildq), rig rerun of both browse rigs, owner A1200 check as Phase 0.
- Tick rows 1106 and 1123 with commits + rig report + owner verdict.

## Risks

- D2 touches libopkg state handling; a stale flag means a row shows the wrong colour or an upgrade
  resolves against old state. Mitigation: host check covers the flips; full reload stays as fallback after `update`.
- Rig timings under JIT/host load are noisy (UPKG-SPEED note); only the A1200 or rig --a1200 counts.
- The A1200's current upkg version is unknown; a Phase 0 owner check on an old kit would judge old code.
- Patch regeneration renumbers headers of 0001-0024; restore them from git each time.
- Package scripts remain sh children; an install will never be instant. "Snappy" must mean the browser's
  own transitions, not install duration.

## VETO-ABLE DECISIONS

1. Scope. Options: (a) verify + D3 + D2-if-measured (Recommended) / (b) verify only, close rows if owner
   says snappy / (c) also cache the parsed index at update (UPKG-SPEED item 3). Trade-off: (a) fixes the known
   leftovers cheaply; (b) is fastest but leaves the key leak; (c) also speeds startup but is a cache with
   invalidation risk and belongs to UPKG-SPEED.
2. Gate for closing. Options: (a) owner A1200 verdict (Recommended) / (b) rig PASS only. Trade-off: the
   complaint is feel on hardware; a rig cannot prove it.
3. Timing. Options: (a) now, before other 1.7-tagged work (Recommended) / (b) after the next release.
   Trade-off: rows say "IN 1.7, blocks re-pin"; leaving them open blocks the re-pin note, but Phase 0 is cheap.
4. Post-action reload (D2). Options: (a) only if Phase 1 measures > ~1 s (Recommended) / (b) always do it /
   (c) never, accept the pause. Trade-off: (b) changes libopkg state handling without proof it matters.
5. Key flush on resume (D3). Options: (a) flush in `ui_resume` for every caller (Recommended) /
   (b) flush only in upkg browse. Trade-off: (a) also changes patina-menu behaviour (keys typed during a
   suspended program are dropped there too), which is the same bug class.
6. Refresh feeds from inside browse (row 1106 mentioned update; P2b skipped it, no key exists; `U` is
   Update All = upgrade). Options: (a) no new key (Recommended) / (b) add a key (e.g. `r` Refresh) that runs
   `upkg update` in the output box and reloads. Trade-off: (b) is new scope with a new keybinding and the
   full reload cost.
7. Redraw (D4). Options: (a) only if measured (Recommended) / (b) rework now. Trade-off: unmeasured
   rework in shared libupkgui risks patina-menu and upkg-ask regressions.
8. Ledger rows. Options: (a) rewrite both rows to the current state, tick when Phase 3 passes (Recommended) /
   (b) tick 1123 now (all its items landed and rig-proven on 2026-10-26) and keep 1106 for the A1200 verdict.
   Trade-off: (b) closes sooner, but 0041-0063 landed since the last rig proof.

## Owner decisions (2026-12-17)

1. Scope: verify on current main, add the typed-ahead key flush, add a lighter post-action reload only if timing shows the pause is over ~1 s. No list caching at update (stays UPKG-SPEED, after 1.7).
2. Close gate: rig re-run on current main first, then owner A1200 check with the current kit (time Enter-info and the post-install pause). Both rows stay open until that verdict.
3. Key flush location: libupkgui resume, so patina-menu gets it too.
4. Extras: no refresh key; whole-screen redraw stays unless A1200 timing shows it hurts.
