/* own_pens -- the palette of the terminal's own screen from its theme (THEME-PENS-VTCON, report
 * thoughts/spot/agent-reports/theme-color-order-2026-12-02.md section 4): background, foreground, then the 16 ANSI
 * colours, duplicates dropped, the nearest pair (pm_dist) merged while more than the screen holds; pens 0-2 ordered
 * so a visitor's window and the frames read as the theme (pen 0 = background). Apart from AmigaOS so the host
 * tests it (tests/test_pens.c); handler/vtcon_handler.c own_screen_open is its one user. Every colour is found by
 * an exact pen match afterwards, so nothing depends on pen i = ANSI i. */
#ifndef OWN_PENS_H
#define OWN_PENS_H

#include "pen_match.h"

#define OP_AUTO 0   /* pen-order unset: text-first on a dark theme, stock on a light one */
#define OP_STOCK 1  /* pen 1 darkest (dark) / foreground (light), pen 2 the other: Workbench's own order */
#define OP_TEXT 2   /* pen 1 foreground: hardcoded pen-1 text in a visitor's window is readable */
#define OP_MAX 18   /* background, foreground, 16 ANSI */

/* the frame pens of the screen (SA_Pens roles), indexes into the palette op_build made */
typedef struct op_roles {
    int bg, fg, shine, shadow, fill;
} op_roles;

static long op_luma(unsigned long c)
{
    return 299L * (long)((c >> 16) & 255) + 587L * (long)((c >> 8) & 255) + 114L * (long)(c & 255);
}

static long op_d(unsigned long a, unsigned long b)
{
    pm_target t;
    pm_aim(a, &t);
    return pm_dist(&t, b);
}

/* the darkest (want 0) or lightest (want 1) of out[from..n-1] moved to out[at] */
static void op_take(unsigned long *out, int n, int from, int at, int want)
{
    int i, k = from;
    unsigned long t;
    for (i = from + 1; i < n; i++)
        if (want ? op_luma(out[i]) > op_luma(out[k]) : op_luma(out[i]) < op_luma(out[k]))
            k = i;
    t = out[k];
    for (i = k; i > at; i--)
        out[i] = out[i - 1];
    out[at] = t;
}

/* The palette in out (max entries at most, 3..OP_MAX), its length returned. bg/fg 0xRRGGBB, ansi[16] 0xRRGGBB,
 * order OP_*. roles: where the frames' colours sit. */
static int op_build(unsigned long bg, unsigned long fg, const unsigned long *ansi, int order, int max,
                    unsigned long *out, op_roles *roles)
{
    unsigned long blue = ansi[4];
    int n = 0, i, j, b, dark = op_luma(bg) < op_luma(fg);
    long best, d;
    out[n++] = bg;
    if (fg != bg)
        out[n++] = fg;
    for (i = 0; i < 16; i++) {
        for (j = 0; j < n && out[j] != ansi[i]; j++)
            ;
        if (j == n)
            out[n++] = ansi[i];
    }
    /* too many: the nearest pair is one pen; the earlier (background and foreground first) stays exact */
    while (n > max) {
        b = 1;
        best = -1;
        for (i = 0; i < n; i++)
            for (j = i + 1; j < n; j++)
                if (j > 1 && ((d = op_d(out[i], out[j])) < best || best < 0)) {
                    best = d;
                    b = j;
                }
        for (i = b; i + 1 < n; i++)
            out[i] = out[i + 1];
        n--;
    }
    if (order == OP_AUTO)
        order = dark ? OP_TEXT : OP_STOCK;
    /* out[0] bg, out[1] fg (when not the same); pens 1-2 by the order, pen 3 the ANSI blue */
    if (n >= 3 && fg != bg) {
        if (dark && order == OP_STOCK) {
            op_take(out, n, 2, 1, 0); /* darkest at 1, fg moves to 2 */
        } else {
            op_take(out, n, 2, 2, dark ? 0 : 1);
        }
    }
    for (i = 3; i < n && out[i] != blue; i++)
        ;
    if (i < n && n > 3) {
        unsigned long t = out[i];
        for (; i > 3; i--)
            out[i] = out[i - 1];
        out[3] = t;
    }
    roles->bg = 0;
    roles->fg = 0;
    for (i = 0; i < n; i++)
        if (out[i] == fg)
            roles->fg = i;
    roles->shine = roles->shadow = 0;
    for (i = 1; i < n; i++) {
        if (op_luma(out[i]) > op_luma(out[roles->shine]))
            roles->shine = i;
        if (op_luma(out[i]) < op_luma(out[roles->shadow]))
            roles->shadow = i;
    }
    roles->fill = n > 3 ? 3 : roles->fg;
    return n;
}

#endif
