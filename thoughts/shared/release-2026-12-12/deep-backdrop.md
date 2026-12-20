# Workbench backdrop black on a 24-bit screen (DEEP-BACKDROP)

Patina branch `fix/deep-backdrop`, commits 136d0a0, 960e393 and fc68ec7, main f288573 merged in. Not pushed, not merged. patina-gui md5 starts 4ed0925c.

## Root cause (two halves)

1. Workbench draws WBPattern tile pens 4-7 with screen pens 2^depth-8+pen. The 24-bit screen's ColorMap has 32 entries, so those pens lie
   behind its end and draw 000000. Pens 0-3 are drawn as they are. Measured with tokyo-night: pen 0 1a1b26, 1 0e0e14, 2 a9b1d6, 3 7aa2f7, 4-7 000000.
2. Patina read the depth from BitMap.Depth. Picasso96 keeps bytes per pixel there: 4 on this screen. A rule "depth > 8" therefore never fired.
   Only GetBitMapAttr(BMA_DEPTH) gives 24.

## Fix

- render/desk_core.c: deeper than 8 planes, the backdrop uses tile pen 1 (dark theme) or 2 (light theme).
- patina/desk_dos.c: dk_tile_depth() asks GetBitMapAttr; used for the theme change, the flat look and the start. Up to 8 planes: pen 4 / 7 as before.

## Rig 8 (800x600x24, then 640x256x8)

| Screen | Theme | Before | After |
|---|---|---|---|
| 24 bit | nord | 000000, label d8dee9 15.54:1 | pen 1, 191c23, label 12.62:1, window tone 1.37:1 |
| 24 bit | catppuccin-latte | 000000, label 4c4f69 2.63:1 | pen 2, f8f9fb, label 7.58:1, window tone 1.07:1 |
| 8 bit | nord | pen 4, 191c23, 12.62:1 | pen 4; same palette, pen 4 = 191c23 (pixels not read after a clean redraw) |
| 8 bit | catppuccin-latte | not measured (the pick with the old program did not take) | pen 7, d7d8dc, label 5.61:1 |

Host: desk 4073 checks, 0 failed. Without the core fix 368 fail; with BitMap->Depth put back 1 fails. The test checks pens 4 / 7 at depths 3-8 in every theme.

## The two oddities on the 8-bit screen (2026-12-20, rig 8, 640x256x8)

Branch head fc68ec7 (main merged in f7e274d). Old programs = main f288573 (patina-gui crc 8d24cfd0), new = fc68ec7 (d18fbbb5). The file on the
rig was compared with the build before every run.

**A. Program Error of SYS:Prefs/WBPattern: an older bug, not caused by the branch; fixed in fc68ec7.**

- Text, as the user read it: "wbpattern.prefs, object is in use". `ui list` shows only the OK button, so a script cannot read the text.
- The stock editor raises the requester when another program has ENV:Sys/wbpattern.prefs open. Proven with a rexx script that holds the file open for
  reading during a pick. Every theme load in every Patina process opens the file for reading (gt_tile_pen, render/gthemes_core.c:489), and a
  pick makes them all load the theme. Which process held it in the case without our script is not proven: the snoop trace lost those events.
  IPrefs as the reader is not excluded.
- One pick writes the file once (patina/desk_dos.c, dk_apply); dk_flat_pens writes again only when its bytes differ. From source, not from a trace.
- Fix: dk_editor writes the tile itself with the retrying copy that Revert already uses (dk_env_fix, at most 6 s) and does not run WBPattern.
  Host: desk 4075 checks, 0 failed; 2 fail without the fix.

| Programs | Picks, script does not touch the file | Picks with a reader holding the file |
|---|---|---|
| old | 1 requester in 14 picks (nord 1 of 8, latte 0 of 6); 2 of the nord picks wrote nothing, the file was already equal | 5 of 5 (12 s hold) |
| new | 0 in 10 (5 nord, 5 latte) | 0 of 4 (8 s hold), tile pen right each time |

**B. Pens 0-3 keep nord's colours: not reproduced, cause not found.** Latte pens 0-3 were right in every latte pick that was sampled for 45 s:
old 9 of 9, new 7 of 7. In the new runs they were right at the first or second sample (at most 10 s). One old pick was made with the requester of A
still open: the pick then skipped parts (PATINA_DEFERRED=1, a foreign window on the Workbench) but pens 0-3 were still latte's. So A can disturb the next
pick, but the link to B is not proven. The Winner panel was open in these picks; a run with the panel closed was not made.

## Open

- The Pointer and Palette parts still run the stock editor and could meet the same error in theory; not seen.
- Not tested on a rig: 15/16-bit screens.
- A custom Desktop Backdrop colour does not show on deep screens. white and vantablack have a backdrop equal to the window tone.
- Icon edges in light themes are still smoothed against the old tone (ip_ground, render/iconpen_core.c:18).
- Other raw BitMap->Depth reads (gthemes_dos.c:126, flat.c, iconpen_dos.c, icon_gfx.c, desk_dos.c) also see 4 on this screen; not changed.
- ~/Code/winner needs new copies of patina/desk_dos.c, render/desk_core.c, render/desk_core.h (tools/patina-core.txt). UP-Term does not share them.

## After a reboot (2026-12-20, rig 8, KS 3.1, Directory Opus as Workbench, Patina 55eee86 / Winner 70f29d2)

Theme picked in the drawn menu, rig rebooted on the same system disk, uncovered backdrop read from the pixels before Winner started (24 bit nord: with Winner running).

| Screen | Theme | Expected | Read |
|---|---|---|---|
| 24 bit | nord | 191c23 | 191c23 |
| 24 bit | catppuccin-latte | f8f9fb | f8f9fb |
| 8 bit | nord | 191c23 | 191c23 |
| 8 bit | catppuccin-latte | d7d8dc | d7d8dc |

ENV: and ENVARC: wbpattern.prefs were equal after every reboot. No requester in five picks. With Directory Opus running the live backdrop does not
follow a pick until the reboot (ledger row DOPUS-BACKDROP-STALE). `rig.py aga256` and `rig.py rtg` clone a fresh system disk, so the pick must be made after them;
`rig.py reboot` keeps the disk.
