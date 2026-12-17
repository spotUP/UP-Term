# Ledger 2067: Patina's first Super+Space after a cold rig boot opens no menu

Date 2026-12-17, rig 4 (060 max, fresh start).

## Verdict: harness, not product

The hotkey is not lost. The menu rig pressed it twice, and the second press closed the menu the first one opened.

- On a fresh boot Patina shows the welcome window (patina.c welcome_maybe, `patina-gui welcome`) on the Workbench
  screen, behind DOpus. gui_open calls mo_register, so the welcome window owns the port PATINA.MENU.
- tools/rig/patina_gui_rig.py clear_zombie_menu (was line 203) treats "PATINA.MENU up and no `Patina` window on the front
  screen" as a zombie and presses Super+Space to end it.
- The commodity (patina.c act_menu_kind, line 157) signals the welcome window to close. Its static `open_kind` is still
  -1 on a fresh commodity, so the toggle does not return and the same press opens the menu.
- clear_zombie_menu then waited 5 s for the port to go. The new menu owns it, so the port stays. open_menu then pressed
  again. MENU-TOGGLE (open_kind == KA_MENU, node root) closed the menu.
- ENV:PATINA_ROWS held the rows of that short-lived menu, which is why the run-1 probe read rows within 0.07 s with
  no window.

Proof (scratchpad probe p3, Patina QUIT then r_start, welcome up, then r_rows_no_terminal), RAM:patina.timing:

    hotkey 4302022 | send | start | font | icons | window 4302039 | ready 4302042 | hotkey 4302299

FAIL with rows listed and `menu up False`. When Patina had already handled a hotkey (open_kind set), the zombie press
only closed the welcome window, and the same steps passed. That is why only a cold commodity failed.

The product behaviour is as intended (MENU-TOGGLE: another owner's window closes and the menu opens). Not changed.

## Fix (commit e5b51939, branch fix/patina-cold-hotkey-2067)

- clear_zombie_menu stops waiting once the menu window shows.
- A new helper, press_menu_key, presses the hotkey only while no menu shows. open_menu and patina_theme_save_rig.open_menu
  (the same double-press pattern) use it.
- tests/test_patina_gui_rig_zombie_menu.py has a cold-welcome case. It FAILs without the fix ("2 presses") and passes with it.

## Rig verdict (rig 4, Patina QUIT first, then menu rig `--no-build --fresh --only start..gtheme` without icon rows)

Log: patina-cold-hotkey-2067-run.log. Stopped by me after app_index to end within budget. Rig 4 stopped.

- rows_no_terminal still FAILs (`menu up False`), for a SECOND cause, in the product:
  timing `hotkey 4306953 | send | start 4306953 | start 4306955 | ... window 4306963 | ready | window 4306978 | ready`.
  There was one press. The menu (warm server, send) and the welcome window (welcome_maybe at commodity start) opened
  within 2 ticks of each other. The welcome window opened 0.3 s after the menu. It became the active window, and the
  drawn menu closes when it loses activation. The welcome's gui_open found PATINA.MENU already owned, so it did not register.
  The menu rig fires the hotkey the moment r_start returns (0.08 s), before the welcome window is up.
- Product fix proposal, NOT done (Patina repo, gui.c gui_open viewer 2): the welcome does not open while a menu owns
  PATINA.MENU (FindPort before the window opens; welcome-shown stays off, so it shows at the next start). The harness
  alternative is to have r_start wait for the welcome window when it is due. That covers up a race real users can hit
  by pressing Super+Space within ~0.5 s of Patina starting.
- ok: start, rows_over_terminal, open_timing, type_th, esc_up, enter_slash, viewer_rows, drill_redraw, enter_th.
- FAIL after enter_th, not analysed (new rows to open):
  - right_enters: Right on Theme gave the Theme/Font/Background rows again and km-hits -4, with 0 expected.
  - lamiga_minus_sv aborted: leftover window 'menuhost' could not be closed.
  - app_index: 17 of 30.
  - dopus_* .. gtheme: not reached.
