# UPKG-RESIZE: is it still on main?

Date 2026-12-13. UP-Term main 2115853c, upterm-ports main e154ecb, kit checkout kit-main 5229845.
Source and git reading only. Nothing was compiled, run or tested, on the host or on an Amiga.

## Verdict: unclear as a whole, so the row stays open

The row holds two symptoms (owner, 2026-10-27, A1200, upkg from v1.7).

| Symptom | Verdict | Why |
|---|---|---|
| B. After a resize every second row of `upkg browse` is blank | Fixed in source, not proven on an Amiga. One small gap is left (install box) | ports e336bf5, merged 6564772 |
| A. `upkg browse` freezes when the Shell is resized during an install | Unclear. The cause was never established | The fix made for it (ports bdc147a) has no visible effect on the Amiga read path |

No UP-Term commit since the row was written addresses either symptom. The fixes are in upterm-ports.
6564772, bdc147a and deed802 are all ancestors of the kit checkout 5229845 (2 Dec 16:03). Its staged
`upkg` and `upkg-ui` are dated 2 Dec 18:12 and 18:13. That the binaries contain the fixes follows from
those dates; the binaries were not inspected.

## The path, from size event to redraw

1. Intuition NEWSIZE, `vtwin_resize` (UP-Term `render/vtwin.c:1392`), `vt_resize` (:1403). The engine
   reflows the primary screen only (`engine/vtengine.c`, `vt_resize`, `reflow_screen`).
2. `h_resized` (`handler/vtcon_handler.c:1083`): `sync_size` writes the new size to the ConUnit first,
   then `post_sizewindow` sends IECLASS_SIZEWINDOW. The size is not stale on the normal path.
3. ixemul `library/ix_sigwinch.c` turns the event into SIGWINCH for the program.
4. ncurses sets `have_sigwinch`. The next `getch` or `doupdate` (`tty/tty_update.c:874-884`) calls
   `_nc_update_screensize` (`tinfo/lib_setup.c:621`):
   - size differs: `resizeterm`, which sets `clearok(curscr)` and queues KEY_RESIZE;
   - size is the one ncurses already has: only KEY_RESIZE is queued, no `clearok`.
5. `run()` in upterm-ports `pkgs/upkg-ui/src/ui.c:767-776` handles KEY_RESIZE.

## Symptom B: blank rows

**Invariant that breaks:** ncurses `curscr` must equal what the terminal shows. libupkgui draws on
vtcon's primary screen (it leaves the alternate one), and vtcon reflows that screen on every resize.
When ncurses sees no new size, it sends only a difference against a `curscr` that is no longer true.

**Proven from code**
- Before e336bf5 the unchanged-size case repainted only the difference. Now `ui.c:773` calls
  `clearok(curscr, TRUE)` for every KEY_RESIZE, so the list and the dialogs are repainted in full
  whatever the reflow did. This covers the reported case at any list or dialog prompt.
- The reflow can insert blank rows on a height-only change: in the Amiga personality `rewrap_line`
  (`engine/vtengine.c` ~7418-7485, `eager` set in `reflow_pass`) gives a line that ends exactly at the
  margin, and is not marked wrapped, the empty row after it.

**Inference**
- That rule is the likely origin of "every second row blank" for a full-width frame. The path that
  leaves such rows unmarked was not found, and the earlier host replays (20 cases,
  `thoughts/spot/term-findings/upkg-resize-rows.md`) did not show it.
- Why the owner's ncurses saw no new size, in order of likelihood:
  1. The size changed and came back, or two SIGWINCHs arrived for one new size. Confirm: log the size
     read at each KEY_RESIZE.
  2. LINES and COLUMNS were in the environment. ncurses prefers them over the ioctl
     (`lib_setup.c` 460-590). vsh sets them unexported (`shell/sh_exec.c`, `sh_check_winsize`), but
     `import_locals` (`shell/vsh.c` ~2671) exports every local variable vsh inherits, so inherited ones
     stay exported. Confirm: `env` shows them in that Shell. Exclude: it does not. **In this case the
     fix is only partial:** the repaint is full but uses the old size.

**Gap left: the install box**
- While a command runs, `ui_program_line` only draws and refreshes; nobody reads keys. A resize to a
  really new size is repainted in full by `doupdate` at the next output line. A SIGWINCH with a size
  ncurses already has (up one row and back between two output lines) only queues KEY_RESIZE.
- `ui_program_done` then calls `flushinp()`, which empties the ncurses key queue
  (`tinfo/lib_kernel.c:186-188`), KEY_RESIZE included. The closing box can stay scrambled until the
  next full repaint. It is cosmetic and rare.

## Symptom A: the freeze

**Proven from code**
- ports bdc147a retries `read` and `waitpid` on EINTR. In ixemul neither call returns EINTR here:
  `stream_read` (`library/unp.c` 1710-1800) loops after a signal, and `wait4` (`library/vfork.c`)
  sets `err = EINTR` after its sleep but clears it at the top of the next pass. The host test failed by
  cutting the install short, which is not a freeze. So bdc147a is not evidence that the Amiga freeze
  is fixed.
- ports deed802 (patch 0052) replaced the blocking `waitpid` by a WNOHANG poll that also sees Ctrl-C.
  upkg can no longer sleep forever inside `wait4`. It still waits for a child that never ends.
- While the box is open, keys have no effect by design. A slow or stuck child looks like a freeze.

**Possible causes, ranked (all inference)**
1. The child (postinst or a program it starts) hangs or never ends after the resize, or its end was
   missed by the old blocking `wait4`. Confirm: during the freeze the child is still in the process
   list. If the child is gone and upkg still waits, the wake-up was lost; deed802 should cover that half.
2. upkg waits in the pipe read because some process still holds the write end. Confirm: the child is
   gone, upkg is idle, and another process from the install is alive.
3. A package with install questions: browse suspends the UI and then waits for Return (patch 0025).
   Confirm: Return brings the list back.
4. The read loop spins on a signal that stays pending (ledger row IXEMUL-EINTR). Confirm: upkg uses
   close to 100 % CPU. The code argues against it: the caller's mask is restored and `setrun` forces the
   task switch that delivers the signal. `sig_launch` was not read to the end.

## Proposed fix (text only, not applied)

upterm-ports `pkgs/upkg-ui/src/ui.c`, `ui_program_done()`, directly after `flushinp();`:

    clearok(curscr, TRUE); /* flushinp also dropped a queued KEY_RESIZE: repaint in full */

- Callers reached: `ui_read_lines` (upkg-ui program box), opkg `run_action` (patch 0025) and `run_box`
  (patch 0041). All get one extra full repaint when a command ends.
- Tests: add to `pkgs/opkg/check/browse_resize.sh` a SIGWINCH with the size unchanged during the
  install, and require the closing box to be drawn again in full. `pkgs/upkg-ui/check/resize.sh` stays.
- This closes the gap in B only. Do not write a fix for A before the Amiga run names the cause.
- If the run shows LINES and COLUMNS in the environment, that needs its own fix; it was not designed here.

## Amiga test

Preparation: install the 1.3 kit. Open an UP-Term Shell. Have a test package without install questions
whose postinst prints a line, sleeps 5 s, and repeats that four times. Note the output of
`echo $TERM $LINES $COLUMNS` and `env | grep -E 'LINES|COLUMNS'`.

1. Run `upkg browse`. Make the window one row taller, then two rows shorter, then narrower.
   - PASS: after each step every row of the list and frame is there, at the new size.
   - Reported failure: every second row is blank.
2. Select the test package and press `i`. After the first postinst line make the window taller. After
   the next line make it taller and at once back to the old height.
   - PASS: the output goes on, `[OK] upkg install <name>` appears in an intact box, Return goes back to
     the list, `q` leaves.
   - Reported failure: the output stops and no key works, also well after the postinst should have ended.
3. Repeat 1 and 2 in a window with the AMIGA personality (`TERM` is `vtcon-amiga`).

If step 2 freezes, do not reboot first. From another Shell note which processes of the install are
alive and how much CPU upkg uses, then press Return, then Ctrl-C. That answers the ranking above.

## Not checked

`sig_launch` to its end, the exact program that ran in the owner's window, and whether the staged
binaries really contain the fixes. No search was made for other ncurses programs with the same defect.

## 2026-12-19: run on rig 8

Kit of 2026-12-19 13:07 (upterm-ports c5b16aa, IXPIPE handler 4108 bytes), KS 3.1, `--max`. The kit's
Install, install.dos and Uninstall were re-assembled in a scratch copy because the tree had newer ones.
Cases RI (install) and RL (list) of `tools/rig/upkg_browse_extra_rig.py`; runs and logs are in
`thoughts/shared/research/test-register.md`.

### (a) Resize during an install: fixed

- Old handler (3900 bytes, October upkg), one run: the install froze. The box stopped at SLOW-FIRST, no
  `[OK]`, package not installed, `q` dead. wasabi ps: upkg, sh and sh all in `wait`, none spinning.
- Current handler, XTERM window, 4 of 4 runs: the box reaches SLOW-LAST and `[OK]`, `up-a-slow` is in
  list-installed, Return goes back to the list, `q` ends the browser.
- Current handler, AMIGA window: run 8 installed the package too, with a garbled picture (below).
- Cause: `upkg-freeze.md` (two IXPIPE processes shared one jmp_buf; ixemul-vtcon ca06465). The control
  changed upkg and the handler together, so it does not separate that fix from opkg patches 0042 and 0052.
- The handler is loaded at mount. A machine updated without a reboot still runs the old one.

### (b) Resize on the list: open

XTERM passed in 5 of 6 runs, AMIGA in 4 of 4; runs 7 and 9 dragged 20 times each. Run 6 failed in XTERM:

- After the second drag (shorter, 560x210) the window showed the shell's startup picture, the list's title
  row at the bottom, and the shell prompt over it.
- Later drags left every second row blank: rows 1, 4, 6, 8, 10 and 2, 4, 7, 9, 11, 13.
- `q` was typed on the shell prompt while Status still listed upkg.

No ps or snoop was taken, the script did not do that yet (it does now). The same steps passed in runs 4, 5,
7, 9 and the last one. Cause unknown. The blank rows look like the owner's report; that it is the same fault
is not shown.

### AMIGA window: wrong terminfo entry, fixed on a branch

Without any resize, Down did nothing and old text stayed on the screen. Broken rule: TERM describes the
window. `vtcon-amiga` was `vtcon` minus bce and xenl, but the AMIGA personality also ignores CSI G (hpa),
CSI r (csr), ESC 7 and ESC 8 (sc, rc), as console.device does, and sends its keys with the 8-bit CSI.

Branch `fix/vtcon-amiga-caps`, commit ad981e44. `tests/test_terminfo_amiga.py` runs the entry's sequences on
the engine in both personalities and compares the key strings: 23 failures without the fix, OK with it. On
rig 8 with the new entries in the kit: 28 of 28 checks, and three times Down opens the fourth row.

### Not checked

- The A1200 and other Kickstarts.
- Other programs in an AMIGA window with the new key strings (nvim, vim, nano).
- Colour sequences the AMIGA personality may ignore (SGR 90-107, 38;5, 48;5).
