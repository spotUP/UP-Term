/* pen_rule -- how the renderer asks a screen's colour map for a palette colour (render/amiga_render.c obtain()),
 * apart from AmigaOS so the host tests it (tests/test_pens.c).
 *
 * Exact first: while the map has a free entry, the colour gets an entry of its own with exactly its value. Only a
 * full map gives the nearest pen it has (the screen's own colours shared). Asking for the nearest first (graphics'
 * PRECISION_IMAGE) took a Workbench pen for any colour near one even with 242 entries free: on a clean 3.1 or 3.2.2
 * Workbench of 256 colours 55 of the xterm cube's 240 colours drew as Workbench colours ((238,153,0) for
 * (215,135,0); owner 2026-10-11). Each answer is one pen to release, as before. */
#ifndef PEN_RULE_H
#define PEN_RULE_H

/* best(u, 0xRRGGBB, exact): the screen's ObtainBestPen -- exact 1: that colour or -1 (OBP_FailIfBad), exact 0:
 * the nearest pen; -1 when none */
typedef long (*vr_best_fn)(void *u, unsigned long rgb, int exact);

static long vr_obtain_rule(vr_best_fn best, void *u, unsigned long rgb)
{
    long p = best(u, rgb, 1);
    return p >= 0 ? p : best(u, rgb, 0);
}

/* VTCON-16COL-PEN-GRAB: on a screen of 16 colours or fewer the last VR_PEN_RESERVE free entries stay free for
 * SuperType's per-line copper picture pens. free(u): the free entries the screen's planes reach, -1 when no reserve
 * applies (deeper screens: exactly as before). A step that took a free entry past the reserve gives it back
 * (drop) and answers -1, so the caller goes on to its nearest / few_obtain dither path with pens already held. */
#define VR_PEN_RESERVE 3
typedef int (*vr_free_fn)(void *u);
typedef void (*vr_drop_fn)(void *u, long pen);

static long vr_reserve_rule(vr_best_fn best, vr_free_fn nfree, vr_drop_fn drop, void *u, unsigned long rgb, int exact)
{
    int before = nfree(u);
    long p = best(u, rgb, exact);
    if (p >= 0 && before >= 0 && before <= VR_PEN_RESERVE && nfree(u) < before) {
        drop(u, p);
        return -1;
    }
    return p;
}

/* W243: a default colour a program asked for (OSC 10/11) is the colour of the whole window and the strips beside the
 * grid: its own exact entry even out of the reserve (one pen; the nearest shared pen to black on a dark theme is the
 * theme's ground, so the program's black never showed), else the usual rule. raw: best without the reserve. */
static long vr_own_rule(vr_best_fn raw, vr_best_fn best, void *u, unsigned long rgb)
{
    long p = raw(u, rgb, 1);
    return p >= 0 ? p : vr_obtain_rule(best, u, rgb);
}
#endif
