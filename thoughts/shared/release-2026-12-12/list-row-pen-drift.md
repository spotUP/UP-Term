# List row colours change under patina-flat (LIST-ROW-PEN-DRIFT)

Date: 2026-12-19. Status: cause of the changing colours proven, patch tested on rig 7, not committed.
A second defect (list text pen) was found on the way and is NOT fixed.

## Result
- The colours do not differ per start. They change about once a second while patina-flat runs. Two samples
  4 s apart in one run already differ, so earlier checks only saw the moment of sampling.
- Start/stop cycles are not the cause. No pen leaks: after a clean stop every pen patina-flat held is free again.
- It is a real defect that users can see on an 8 bit Workbench while dopus5.library is not loaded.

## Defect 1: the held pens swap places (proven)
1. `flat_pens_refresh_on` (render/flat_core.c, about line 1582, Patina 0df4089) released its four shared pens
   (inbar, dim, knob, sel) and then obtained the same colours again in the order inbar, knob, sel, dim.
   The ColorMap free list is last in, first out, so three of the four colours come back on other pen numbers.
   Pixels already drawn keep their pen number and change colour.
2. Two things trigger it:
   - patina/flat.c:5261-5265: while dopus5.library is absent, the 1 s watch calls `dim_refresh` every second
     (since 54b7324, 2026-11-19);
   - `flat_pens_palsig` hashes all pens, so any program that changes a pen colour triggers one more swap.

Rig 7, FS-UAE --max, KS/OS 3.2.3, 640x256 8 bit AGA, no DOpus, Workbench palette polled every 5 ticks:

| Boot | Binary | Result |
|---|---|---|
| 1 | before patina-flat | no change in 4 s |
| 1, 2, 3 | current 0df4089 (66b57811) | three pens rotate about every 0.86 s; 30 changes in 8 s on boot 3 |
| 2 | only `dim_refresh` removed (5518e953) | quiet when idle, but the pens still swapped when Locale and ScreenMode opened |
| 3 | obtain before release (03df2197), two starts | 0 changes in 8 s, and the same held pens with Locale and ScreenMode open |

Example (boot 2): pens 248/249/251 go 5a5e75/252732/3e4254, 252732/3e4254/5a5e75, 3e4254/5a5e75/252732.
Colours by role: sel 3e4254, inbar 5a5e75, knob 31354d, dim 252732.

Fix: obtain the new pens first, then release the old ones. An unchanged colour then keeps its pen.
Patch: /private/tmp/claude-501/s/501134551527/scratchpad/list-row-pen-drift.patch (also below). It passes `git apply --check` on
0df4089 and the Patina host tests (patina_host). No new test case was written for it.
Trade-off: on a palette change with no free pens left, the new colours are matched while the old pens are still held.

## Defect 2: list text is always pen 249 (measured, cause inferred)
- With patina-flat, the text strokes in the Locale and ScreenMode lists are pen 249 in every run, whatever role 249 has.
  Stock uses pen 1 for text, 3 for the bar, 0 for the ground.
- When 249 happens to be the list ground (sel), text and ground are the same pen and the list looks empty.
  This happened with both patched builds on the first start after a boot. On the second start 249 was the knob
  colour: contrast 1.2:1. The other possible colours give 1.5:1 and 1.6:1. All are too low to read well.
- Likely cause, not proven: 249 = 0xF8 | 1. The list appears to draw only into the low bitplanes (pens 0-3), as after
  SetMaxPen, over a ground patina-flat filled with a pen above 247, whose high bits stay. The Locale window's RastPort
  mask read ff between draws, which neither proves nor excludes this.
- Defect 1 hid this: the text blinked instead of keeping one poor colour. Shipping only the patch makes the colours
  stable, but the list text can then stay invisible. Fix both before a release.
- Where to look: the list ground fill, `flat_noline_pen` / `flat_input_pen` (render/flat_core.c), and the ground box
  handling in patina/flat.c. First step: trace SetMaxPen / SetWriteMask while Locale draws its list.

## Not checked
- The A1200, and a machine with Directory Opus loaded. By the code the 1 s trigger stops there; the palette trigger stays.
- Screens with fewer than 8 bits. Defect 2 on other programs' lists.
- Whether list text was also pen 249 in older patina-flat versions.

## Patch
```diff
--- a/render/flat_core.c
+++ b/render/flat_core.c
@@ -1561,27 +1561,35 @@
         s->pen_inbar = 0;
         s->pen_sel = 0;
     }
+}
+
+static void pens_drop(const flat_pens *p, const flat_pen_ops *o)
+{
+    if (p->inbar >= 0)
+        o->release(o->ctx, p->inbar);
+    if (p->dim >= 0)
+        o->release(o->ctx, p->dim);
+    if (p->knob >= 0)
+        o->release(o->ctx, p->knob);
+    if (p->sel >= 0)
+        o->release(o->ctx, p->sel);
 }
 
 void flat_pens_release(flat_pens *p, const flat_pen_ops *o, flat_state *s, const void *screen, unsigned epoch)
 {
-    if (pens_here(p, screen, epoch)) {
-        if (p->inbar >= 0)
-            o->release(o->ctx, p->inbar);
-        if (p->dim >= 0)
-            o->release(o->ctx, p->dim);
-        if (p->knob >= 0)
-            o->release(o->ctx, p->knob);
-        if (p->sel >= 0)
-            o->release(o->ctx, p->sel);
-    }
+    if (pens_here(p, screen, epoch))
+        pens_drop(p, o);
     pens_forget(p, s);
 }
 
 void flat_pens_refresh_on(flat_pens *p, const flat_pen_ops *o, const flat_state *s, flat_state *store, const void *screen, unsigned epoch,
                           int depth)
 {
-    flat_pens_release(p, o, store, screen, epoch);
+    /* LIST-ROW-PEN-DRIFT: obtain before release, so an unchanged colour keeps its pen. Released first, the pens come back from
+     * the LIFO free list in another order, and what is already drawn with them changes colour. */
+    flat_pens old = *p;
+    int held = pens_here(p, screen, epoch);
+    pens_forget(p, store);
     if (!screen)
         return;
     p->screen = screen;
@@ -1613,6 +1621,8 @@
         if (p->dim >= 0 && store)
             store->pen_dim = (uint8_t)p->dim;
     }
+    if (held)
+        pens_drop(&old, o);
     p->palsig = flat_pens_palsig(o, depth);         /* after the obtains: a pen an obtain wrote is part of the signature */
 }
 
```

## Fix on branch fix/list-pens (2026-12-19)

Patina commits b0db768 (defect 1) and acd8df3 (defect 2), from main 0df4089. Not merged, not pushed. Final binary md5 e4e9b6f65b06eb53e4b36f7f9a15bd08.

**Result: both pen defects are fixed, but the 4.5:1 goal is NOT met in Locale and ScreenMode.** A third defect, below, sets that contrast.

### Root cause of defect 2 (proven by a RastPort trace)

- gadtools calls `SetMaxPen(rp, 3)` before it draws list rows, so the RastPort write mask is 03. Text in pen 1 writes planes 0-1 only.
- The list ground from patina-flat is a held pen above 247, so planes 2-7 stay set. Pen 1 comes out as 0xF9 = 249, pen 2 as 250.
- The asl file requester has the same fault by another route: it calls `SetWriteMask(rp, 3)` once, before its RastPort has a layer.
- Fix: patina-flat patches `SetMaxPen` and passes 255 when the surface has a ground that it recorded. For asl, `rf_gbox` lifts the mask at the first erase on that ground.

### Numbers, rig 7 --max --os32, 640x256 8 bit, no DOpus

Final binary, clean boot, starts 1 and 2 (the same result in both):

| List | Before | After |
|---|---|---|
| Locale, ScreenMode, normal row | pen 249, 1.2-1.6:1 or invisible | pen 1 (0e0e14) on 248/249 (3e4254), 1.93:1 |
| Locale, ScreenMode, selected row | changed with the pen swap | pen 0 (1a1b26) on pen 5 (3e4254), 1.72:1 |
| File requester, normal row (two starts, not after a clean boot) | 1.21-1.49:1 | pen 2 (a9b1d6) on 250/251, 4.71:1 |
| Colour changes of the held pens in 8 s, ScreenMode open | 30 | 0 |

The selected bar and the list ground have the same colour (3e4254), so the bar itself does not show.

### Follow-up defect, not fixed: theme colours written by pen number

- `ip_sync` (render/iconpen_core.c:371) writes the theme colours to pens 0-3 by pen number. It does not use the `desk_live_pen_src` remap (render/desk_core.c:650) that `dk_live_palette` (patina/desk_dos.c:371) uses.
- The theme names TEXT as pen 2 (a9b1d6). The live DrawInfo on this rig has TEXT = pen 1, which gets 0e0e14. Text in the correct pen is therefore dark on a dark ground.
- With a9b1d6 on 3e4254 the contrast is 4.71:1, which meets the goal.
- Fix idea: give `ip_sync` the live DrawInfo pens through `ip_ops` and apply the same remap. The code is shared with patina-icons.
- A desktop whose pen map already has TEXT = 2 should not show this. Not checked.

### Tests

- `test_refresh_never_recolours_a_drawn_pen` (last in, first out pens) and `test_list_text_writes_all_planes_on_our_ground`. Each fails when its fix is removed.
- `flat-budget`, `patina-flat` and `test` pass on the final source. `flat_rf_c` headroom is 68 against the limit of 64, so there is almost no stack room left in that path.

### Not checked

The real A1200, screens with fewer than 8 bits, a desktop with DOpus, the file requester after a clean boot and its selected row, programs other than Locale, ScreenMode and the file requester.
