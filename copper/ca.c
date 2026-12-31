/* ca.c -- copper ANSI colours, the pure part (ca.h) */
#include <string.h>
#include "ca.h"

WORD ca_assign(const UWORD *cnt, const unsigned char *exact, WORD ncol, WORD k, struct CaRow *out)
{
    WORD c, i, j;
    if (k > CA_MAXK) k = CA_MAXK;
    out->n = 0;
    memset(out->load, 0, sizeof out->load);
    for (c = 0; c < ncol; c++) {
        if (!cnt[c] || (exact && exact[c])) continue;
        /* insertion into the ranked list: strictly heavier goes first, so an equal weight stays behind the lower index */
        for (i = out->n; i > 0 && cnt[out->col[i - 1]] < cnt[c]; i--) ;
        if (i >= k) continue;
        j = out->n < k ? out->n : k - 1;
        for (; j > i; j--) out->col[j] = out->col[j - 1];
        out->col[i] = (unsigned char)c;
        if (out->n < k) out->n++;
    }
    return out->n;
}

void ca_shift(struct CaRow *rows, WORD nrows, WORD n)
{
    WORD i, m = n < 0 ? -n : n;
    if (m >= nrows) { for (i = 0; i < nrows; i++) rows[i].n = 0; return; }
    if (n > 0) memmove(rows, rows + n, (size_t)(nrows - n) * sizeof *rows);
    else if (n < 0) memmove(rows + m, rows, (size_t)(nrows - m) * sizeof *rows);
    for (i = 0; i < m; i++) rows[n > 0 ? nrows - 1 - i : i].n = 0;
}

#define CENT(H, R, V, L) do { e[n].line = ln; e[n].h = (H); e[n].reg = (R); e[n].val = (V); e[n++].lo = (L); } while (0)

/* row w's borrowed pens in the order they load into o: w->load's, then the rest ascending. Returns the colour clocks
   between two loads' h: 0 while the registers ascend (one WAIT), else PCP_MOVE (pcpValid: one h, ascending registers).
   Safe for any load bytes (a torn row, ca_amiga.c worker_main): every pen comes once */
static WORD load_order(const struct CaRow *w, WORD k, unsigned held, WORD room, unsigned char *o)
{
    WORD i, p, n = 0, step = 0;
    unsigned m = held;
    for (i = 0; i < w->n + k; i++) {
        p = i < w->n ? (i < CA_MAXK ? w->load[i] : k) : i - w->n;
        if (p >= k || (m >> p & 1)) continue;
        if (n && p < o[n - 1]) step = PCP_MOVE;
        o[n++] = (unsigned char)p;
        m |= 1u << p;
    }
    if ((n - 1) * step < room) return step;
    for (p = n = 0; p < k; p++) if (!(held >> p & 1)) o[n++] = (unsigned char)p;   /* no room before he: one run */
    return 0;
}

LONG ca_frag(const struct CaRow *rows, WORD r0, WORD r1, WORD line0, WORD rowh, UWORD hb, UWORD he, const unsigned char *pen,
             WORD k, const UWORD *rgb, const UWORD *stock, WORD lace, unsigned held, WORD wrap, struct PcpEnt *e)
{
    LONG n = 0;
    WORD r, y, p, i, ln, last, step, nb = 0;
    UWORD h;
    unsigned char o[CA_MAXK];
    unsigned hold;   /* the pens set once per row; lace: a line pair shares its waits, every line as before */
    if (k > CA_MAXK) k = CA_MAXK;
    hold = lace ? 0 : held;
    if (he > 0xe2) held = (1u << k) - 1;   /* whole width: every pen is held (one set per line at h 0) */
    for (p = 0; p < k; p++) nb += !(held >> p & 1);
    for (r = r0; r <= r1; r++) {
        const struct CaRow *w = rows + r;
        step = load_order(w, k, held, (WORD)(he - hb), o);
        for (y = 0; y < rowh; y++) {
            ln = (WORD)(line0 + r * rowh + y);
            /* held pens: only this window draws with them, so one set at h 0 and no put-back. An exclusive pen holds
               its colour from the row's first line (PCP_HOLD): on a 68000 every step of a change costs per entry.
               The last line's plain set ends the hold. The rest on every line: the merge gives an entry's register
               back to stock at h 0 of the next line (piccopper.h pcpMerge) */
            last = r == r1 && y == rowh - 1;
            if (y && !last && !nb && hold == held) continue;   /* every pen holds: nothing on the row's other lines */
            for (p = 0; p < k; p++)
                if ((held >> p & 1) && (!(hold >> p & 1) || !y || last))
                    CENT(0, (UWORD)(0x180 + 2 * pen[p]), (UWORD)((p < w->n ? rgb[w->col[p]] : stock[pen[p]]) & 0xfff),
                         (hold >> p & 1) && !last ? PCP_HOLD : 0);
            if (lace && (ln & 1)) continue;
            /* pcpIns puts PCP_MARK between the list's first WAIT and its first MOVE: with a load as that MOVE every load
               of the line lands one MOVE late (rig 6 run 7: the header's first line in the pen's stock colour). A
               put-back at the start of the line, where the pen has its stock colour anyway, takes the mark instead.
               Its 5 MOVEs (AGA: 4 for the put-back) must end before hb */
            if (!n && nb && hb > 2 + 5 * PCP_MOVE) CENT(2, (UWORD)(0x180 + 2 * pen[o[0]]), 0, PCP_REST);
            /* the pens load in the order the row's columns need them: at LeftEdge > 0 the border holds one load
               (ca_span), the others land 1, 2, 3 MOVEs into the text (rig 6 runs 3 and 7) */
            for (h = hb, i = 0; i < nb; i++, h += step) {
                p = o[i];
                CENT(h, (UWORD)(0x180 + 2 * pen[p]), (UWORD)((p < w->n ? rgb[w->col[p]] : stock[pen[p]]) & 0xfff), 0);
            }
            /* beam line 255: the put-backs must end before graphics' wrap WAIT (255, 0xde), or the copper reaches
               that WAIT on line 256 and the list is dead for the rest of the frame (bottom rows lose their colours).
               No put-back there when it would run late: the register goes back at h 0 of the next line.
               shortcut: 4 MOVEs per put-back assumed (AGA 24-bit, bank switch); piccopper's merge should own this
               rule for every client, upgrade when SuperType's piccopper learns the wrap line */
            if (ln >= wrap && ln <= wrap + (lace ? 1 : 0) && he + nb * 4 * PCP_MOVE > CA_WRAPH) continue;
            for (p = 0; p < k; p++)
                if (!(held >> p & 1)) CENT(he, (UWORD)(0x180 + 2 * pen[p]), 0, PCP_REST);
        }
    }
    return n;
}
#undef CENT

void ca_span(WORD diw, WORD res, WORD left, WORD x, WORD xe, WORD k, UWORD *hb, UWORD *he)
{
    WORD b = (WORD)PCP_WAITH(diw, x, res) - (k - 1) * PCP_MOVE;   /* the last of the k MOVEs lands at beam x or before */
    /* left 0: what is left of the window is outside the display window, the loads may start there (rig result-4, ibmcon-22:
       clamped to the window edge, the first pen landed 1 lores pixel into the text on every row) */
    WORD lw = left > 0 ? ((PCP_BEAMX(diw, left, res) - PCP_LEAD + 3) >> 2) << 1 : 0;
    WORD t = (WORD)PCP_WAITH(diw, x, res), e = ((PCP_BEAMX(diw, xe, res) - PCP_LEAD + 3) >> 2) << 1;
    /* left > 0: no grid point inside a border under 3 lores pixels (hires 4-pixel border = 2) when the edge's grid point
       is past the text's (lw > t): the first load then takes the text's own grid point, at most 3 - border lores pixels
       left of the window, in a borrowed pen only, never later than the text (rig result-5 run 3: LeftEdge 40, 1 hires px
       sliver at the first text column) */
    if (b < lw) b = lw < t ? lw : t;
    if (e <= b) e = b + 2;
    *hb = (UWORD)b; *he = (UWORD)e;
}

/* does ca_span's first load land on screen pixels left of a hires window at left? */
static int outside(WORD diw, WORD left, WORD ox, WORD k)
{
    UWORD hb, he;
    if (left <= 0) return 0;
    ca_span(diw, 1, left, (WORD)(left + ox), (WORD)(left + ox + 1), k, &hb, &he);
    return 2 * (2 * (WORD)hb + PCP_LEAD - diw) < left;
}

void ca_nudge_seen(struct CaNudge *a, WORD left)
{
    if (left == a->from + a->dx) a->from = a->dx = 0;
}

WORD ca_nudge(WORD diw, WORD res, WORD left, WORD ox, WORD width, WORD sw, WORD k, struct CaNudge *a)
{
    static const signed char step[5] = {0, 1, -1, 2, -2};
    WORD i, t, drop = (WORD)(left - a->dx);   /* a step still owed and never seen to land was added to a later drop */
    if (res != 1 || (!outside(diw, left, ox, k) && a->dx >= -2 && a->dx <= 2)) { a->from = a->dx = 0; return 0; }
    if (a->from == left) return 0;
    for (i = 0; i < 5; i++) {
        t = (WORD)(drop + step[i]);
        if (t < 0 || t + width > sw || outside(diw, t, ox, k)) continue;
        a->from = left; a->dx = (WORD)(t - left);
        return a->dx;
    }
    return 0;
}

WORD ca_pick(ca_take_fn take, ca_take_fn lend, void *u, WORD n, WORD k, unsigned long own, unsigned char *out,
             unsigned *held)
{
    WORD got = 0, p, i, j;
    unsigned char t, h[CA_MAXK], used[32] = {0};
    if (k > CA_MAXK) k = CA_MAXK;
    if (n > 32) n = 32;   /* bank 0 only: ca_frag's registers 0x180..0x1be, piccopper's BPLCON3 keeps bank 0 */
    for (p = (WORD)(n - 1); p > 0 && got < k; p--)
        if (!(own >> p & 1) && take(u, p) >= 0) { out[got] = (unsigned char)p; h[got++] = 1; used[p] = 1; }
    for (p = (WORD)(n - 1); lend && p > 0 && got < k; p--)
        if (!used[p] && !(own >> p & 1) && lend(u, p) >= 0) { out[got] = (unsigned char)p; h[got++] = 0; }
    for (i = 1; i < got; i++)   /* ascending: ca_frag's registers per line */
        for (j = i; j > 0 && out[j - 1] > out[j]; j--) {
            t = out[j]; out[j] = out[j - 1]; out[j - 1] = t;
            t = h[j]; h[j] = h[j - 1]; h[j - 1] = t;
        }
    *held = 0;
    for (i = 0; i < got; i++) if (h[i]) *held |= 1u << i;
    return got;
}

unsigned long ca_pen_bit(long pen) { return pen > 0 && pen < 32 ? 1UL << pen : 0; }

WORD ca_nearest(const UWORD *stock, WORD n, const unsigned char *cop, WORD k, UWORD rgb12)
{
    WORD p, i, best = -1;
    long d, bd = 0x7fffffffL, dr, dg, db;
    for (p = 0; p < n; p++) {
        for (i = 0; i < k && cop[i] != p; i++) ;
        if (i < k) continue;
        dr = (long)((stock[p] >> 8) & 15) - ((rgb12 >> 8) & 15);
        dg = (long)((stock[p] >> 4) & 15) - ((rgb12 >> 4) & 15);
        db = (long)(stock[p] & 15) - (rgb12 & 15);
        d = dr * dr + dg * dg + db * db;
        if (d < bd) { bd = d; best = p; }
    }
    return best;
}

WORD ca_exact(const UWORD *stock, WORD n, const unsigned char *cop, WORD k, WORD pen, UWORD rgb12)
{
    WORD i;
    if (pen < 0 || pen >= n) return 0;
    for (i = 0; i < k; i++) if (cop[i] == pen) return 0;
    return (stock[pen] & 0xfff) == (rgb12 & 0xfff);
}

WORD ca_mode_why(WORD depth, int hires, int shres, int hamehb, int fetch4)
{
    if (depth > 8 || shres || hamehb) return CA_DEPTH;   /* HAM/EHB: a bank 0 pen also drives other colours */
    /* bitplane DMA takes every even cycle mid-line: hires 4+ planes, low resolution 7+, unless AGA fetches 4x */
    if (!fetch4 && depth >= (hires ? 4 : 7)) return CA_NOMOVES;
    return CA_OK;
}

const char *ca_why_text(int why)
{
    static const char *const t[] = {"", "graphics card screen", "screen depth not supported",
                                    "no copper time in this screen mode", "out of memory", "copper process did not start",
                                    "no pens left outside the screen's own", "other windows use all copper slots"};
    return why > CA_OK && why <= CA_NOSLOT ? t[why] : "";
}

static void st_str(char **o, char *end, const char *t) { while (*t && *o < end) *(*o)++ = *t++; }
static void st_num(char **o, char *end, long n)
{
    char b[12];
    int i = 0;
    unsigned long u = n < 0 ? (unsigned long)-n : (unsigned long)n;
    if (n < 0) st_str(o, end, "-");
    do b[i++] = (char)('0' + u % 10); while ((u /= 10) != 0);
    while (i > 0 && *o < end) *(*o)++ = b[--i];
}

void ca_state_text(char *out, int cap, const WORD *v, const unsigned char *pen)
{
    static const char *const busy[] = {"moved ", "screen ", "front ", "cover ", "lost "};
    static const char *const f[] = {" lit ", " open ", " set ", " ents "};
    char *o = out, *end = out + cap - 1;
    int i;
    if (cap < 1) return;
    st_str(&o, end, v[0] ? "showing" : "waiting");
    if (v[5]) {
        st_str(&o, end, " (");
        for (i = 0; i < 5; i++) if (v[5] >> i & 1) st_str(&o, end, busy[i]);
        if (o[-1] == ' ') o[-1] = ')';
    }
    st_str(&o, end, " slot "); st_num(&o, end, v[1]);
    st_str(&o, end, " pens ");
    for (i = 0; i < v[2]; i++) {
        if (i) st_str(&o, end, ",");
        st_num(&o, end, pen[i]);
        if (v[3] >> i & 1) st_str(&o, end, "*");
    }
    for (i = 0; i < 4; i++) { st_str(&o, end, f[i]); st_num(&o, end, v[4 + (i ? i + 1 : 0)]); }
    *o = 0;
}

int ca_retry(WORD lset, WORD *tries)
{
    if ((lset != PCP_YIELD && lset != PCP_NOMEM) || ++*tries > CA_RETRY) { *tries = 0; return 0; }
    return 1;
}
