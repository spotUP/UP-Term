# Winner and Flat: final check on rig 8 (2026-12-19)

Under test: UP-Term-wt-winner 3a9353f5 (Winner a148831, look 15e6b0c), packages as built, nothing rebuilt. FS-UAE, 060, 800x600 24 bit.
UP-Term on the rig: the built 1.3 kit's own installer over the rig image's 1.0 (`make dist-base` was stale, not rebuilt).
Every program on the rig was compared with UP-Term-wt-winner/build by size and CRC32 after each install and reboot:
Winner 486908 3e9d09b9, patina-menu 92e64ddc, patina-index 6618a149, amnotify e72eb000, AmTile c9727bb3,
patina-flat 296596 7a7731c6, patina-icons 9a9b96f7, patina-gui 1dc92f58.

## Step 1: upgrade from running Patina 1.6 and the old up-flat

| Path | Old Patina ended | Start beside, no reboot | After reboot |
|---|---|---|---|
| install.dos by Execute | NO | two window managers | one, Winner only |
| upkg (up-patina 1.6 installed by upkg, then up-winner) | yes, the package removal runs its Uninstall | not tried | one, Winner only |

- Settings (prefs, bar.conf, tile.conf with test markers) reach ENVARC:Winner and ENV:Winner in both paths.
- Execute path: Patina and all PATINA ports live on. A plain start of Winner gives two bars at (0,587 800x13), two menu servers, both STATUS answers enabled=1.
- Cause: install.dos (source dist/addons/winner/install.dos:156, built :258) deletes UPTREAL:bin/Patina without QUIT. The Amarchy block above it sends QUIT. Winner's own uniqueness check (winner/cx.c:87) uses its own name.
- Fix tested on the rig with a patched scratch copy, from a freshly booted Patina 1.6: before that Delete, the same block as for Amarchy with `"ADDRESS PATINA 'QUIT'"`. Patina, its menu and gui servers and all PATINA ports were gone; Winner started alone.

## Step 2: upgrade from a planted, running Amarchy

- Execute in the AmigaDOS Shell: 21 of 21 checks. upkg with an up-winner .ipk formed by tools/pkgs.py from the staged tree: 21 of 21.
- Checked: Amarchy ended, old programs, icons, data and startup blocks gone, other startup lines kept, settings in Patina and Winner with keys renamed, after reboot only Winner.
- First upkg run failed with rc 12 before it changed anything: up-flat had been installed by Execute, so upkg did not know it. up-winner depends on it.

## Step 3: live theme change, full set running

| Screen | Theme | Locale and ScreenMode list text | Changed pixels in 8 to 10 s |
|---|---|---|---|
| DOpus 24 bit / stock Workbench 24 bit | gruvbox | 8.16:1 / 8.16:1 | 0 / 0 |
| same | catppuccin-latte | 7.06:1 / 7.06:1 | 0 / 0 |
| same | nord | 9.25:1 / 9.25:1 | 0 / 0 |

Stock Workbench numbers are from the run with Keep clicked and no window open at each pick (nw2b). Two earlier sweeps left Locale open, IPrefs asked to close windows and the colours were mixed; they are not used.

## Step 4: desktop icon labels, full set running

| Screen | dark themes | catppuccin-latte |
|---|---|---|
| Stock Workbench 24 bit | gruvbox 11.62:1, nord 15.54:1 | 2.63:1 |
| DOpus 24 bit, booted dark | hackerman 18.11, gruvbox 11.18, nord 14.96 | 2.53:1 |
| DOpus 24 bit, booted in latte | hackerman 1.28:1 | 5.61:1 |

The 1.13:1 of the earlier run does not occur with the full set, but light themes fail. There are two causes.

- Stock Workbench: the backdrop is 000000 in every theme, so only dark themes are readable. The theme's WBPattern tile names pen 4 (dark) or 7 (light), render/desk_core.c:588 desk_backdrop_pen_at and :921 desk_wbpattern_pick. Measured by copying tiles to ENV:Sys/WBPattern.prefs in nord: tile pen 0 gives 2e3440, 1 gives 191c23, 2 gives d8dee9; pens 4, 5, 6 and 7 all give 000000. Our guess for why (not traced): Workbench adds 2^depth - 8 to pens 4-7 from the real depth of 24, outside the 256 pens; desk_palette_pen (:392) caps the depth at 8. An 8 bit screen showed the right tone in older runs.
- Proposed fix (not tested beyond the tile test): on a screen deeper than 8 planes, name a tile pen from 0 to 3. Pen 1 is the dark tone in dark themes. A light theme needs a choice: pen 0 is the window tone and gives 7.06:1, but the backdrop then equals the window interior.
- DOpus: the backdrop keeps the colour of the theme at boot, the label changes at once. With DOpus a pick writes ENVARC only (desk_dos.c:181-186). `dopus refresh background` and `dopus refresh all` do not repaint it. Options, untested: keep the label pen matched to the visible backdrop until the next boot, reopen the DOpus display, or tell the user to reboot.
- render/desk_core.c is the same file in the main Patina checkout, so the Winner branch did not cause the first one.

## Step 5: menu after a Winner restart

PASS on the DOpus rig. QUIT ended all WINNER ports and the menu and gui servers in 1.5 s. After the start the drawn menu (patina-gui, 575x504) and the text menu (patina-menu, 296x224) opened twice each with the same rows, "Key bindings" opened the viewer from both, and Esc closed everything. With patina-icons loading the machine, Winner had not ended 6 s after QUIT; a start in that time met the old one and left none running. The menu says "Quit Patina" because the rig's base keymap is older than the branch (dist/keymap:356 says "Quit Winner").

## Package findings

- up-flat is still 1.2-r1, which dist/released.txt line 7 lists with another hash. upkg upgrade would skip the new one. Raise it in dist/packages.txt line 55. up-winner's dependency on up-flat names no version.
- up-winner ends with rc 20 and no text when UP-Term is missing or older than 1.2; the reason is only in ENV:UPTCHECK (install.dos lines 72-83, made by tools/mkappaddons.py).

## Limits

- Second start of the rig (no DOpus): installed from the same build/dist, CRC not read again. Its UP-Term version stamp said 1.0, so I wrote 1.3 into UP-Term:UP-Term.version to let up-winner install.
- Not checked: 8 bit screens, KS 3.2, real Amiga, theme change during the patina-icons write, upkg with a running Patina started beside Winner.
