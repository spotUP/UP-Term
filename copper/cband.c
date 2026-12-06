/* cband.c -- copper colour bands, the pure part (cband.h) */
#include "cband.h"

void cb_ent(struct PcpEnt *e, WORD line, unsigned char pen, ULONG rgb)
{
    UWORD r = (UWORD)(rgb >> 16 & 0xff), g = (UWORD)(rgb >> 8 & 0xff), b = (UWORD)(rgb & 0xff);
    e->line = line;
    e->h = 0;
    e->reg = (UWORD)(0x180 + 2 * pen);
    e->val = (UWORD)((r >> 4) << 8 | (g >> 4) << 4 | b >> 4);
    e->lo = (UWORD)(PCP_LO | (r & 15) << 8 | (g & 15) << 4 | (b & 15));
}

/* LACE: whole line pairs, so every odd line gets the same entries as its even pair */
static void cb_pairs(WORD *y0, WORD *y1, WORD lace)
{
    if (lace) { *y0 &= ~1; *y1 |= 1; }
}

LONG cb_band(WORD y0, WORD y1, const unsigned char *pen, const ULONG *rgb, WORD n, WORD lace, struct PcpEnt *out, LONG cap)
{
    unsigned char ord[32];
    LONG c = 0;
    WORD i, j, y;
    if (n < 0 || n > 32) return -1;
    for (i = 0; i < n; i++) {   /* pen order, ascending: the entries of a line sorted by reg */
        if (pen[i] > 31) return -1;
        for (j = i; j > 0 && pen[ord[j - 1]] > pen[i]; j--) ord[j] = ord[j - 1];
        ord[j] = (unsigned char)i;
    }
    for (i = 1; i < n; i++) if (pen[ord[i]] == pen[ord[i - 1]]) return -1;
    cb_pairs(&y0, &y1, lace);
    if (y1 < y0) return 0;
    if ((LONG)(y1 - y0 + 1) * n > cap) return -1;
    for (y = y0; y <= y1; y++)
        for (i = 0; i < n; i++) cb_ent(out + c++, y, pen[ord[i]], rgb[ord[i]]);
    return c;
}

LONG cb_ramp(WORD y0, WORD y1, unsigned char pen, ULONG top, ULONG bottom, WORD lace, struct PcpEnt *out, LONG cap)
{
    LONG c = 0, span, t, s, g, v;
    ULONG rgb;
    WORD y;
    if (pen > 31) return -1;
    cb_pairs(&y0, &y1, lace);
    if (y1 < y0) return 0;
    if (y1 - y0 + 1 > cap) return -1;
    span = y1 - y0;
    for (y = y0; y <= y1; y++) {
        t = (lace ? (y & ~1) : y) - y0;   /* the odd line of a pair takes its even line's colour */
        rgb = 0;
        for (s = 16; s >= 0; s -= 8) {
            g = (LONG)(top >> s & 0xff);
            v = span ? g + ((LONG)(bottom >> s & 0xff) - g) * t / span : g;
            rgb |= (ULONG)v << s;
        }
        cb_ent(out + c++, y, pen, rgb);
    }
    return c;
}

/* (line, h, reg) order: < 0, 0 or > 0 */
static int cb_cmp(const struct PcpEnt *a, const struct PcpEnt *b)
{
    if (a->line != b->line) return a->line < b->line ? -1 : 1;
    if (a->h != b->h) return a->h < b->h ? -1 : 1;
    return a->reg < b->reg ? -1 : a->reg > b->reg;
}

LONG cb_join(const struct PcpEnt *a, LONG an, const struct PcpEnt *b, LONG bn, struct PcpEnt *out, LONG cap)
{
    LONG i = 0, j = 0, c = 0;
    int d;
    while (i < an || j < bn) {
        if (c >= cap) return -1;
        d = i >= an ? 1 : j >= bn ? -1 : cb_cmp(a + i, b + j);
        if (d <= 0) { out[c++] = a[i++]; if (!d) j++; }
        else out[c++] = b[j++];
    }
    return c;
}

WORD cb_pick(const ULONG *want, WORD n, const ULONG *stock, WORD pens, cb_dist_fn dist, unsigned char *pen_out)
{
    unsigned char used[32] = {0};
    WORD i, p, best, near, own = 0;
    long d, bd, nd;
    if (pens > 32) pens = 32;
    for (i = 0; i < n; i++) {
        best = near = 0; bd = nd = 0x7fffffffL;
        for (p = 0; p < pens; p++) {
            d = dist(want[i], stock[p]);
            if (d < nd) { nd = d; near = p; }
            if (!used[p] && d < bd) { bd = d; best = p; }
        }
        if (bd == 0x7fffffffL) best = near;   /* every pen taken: share the nearest */
        else { used[best] = 1; own++; }
        pen_out[i] = (unsigned char)best;
    }
    return own;
}
