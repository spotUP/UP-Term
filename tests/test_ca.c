/* test_ca.c -- host test of copper/ca.c (copper ANSI colours, pure part): ca_assign's ranking, ca_shift, and that
   ca_frag's fragments pass piccopper's pcpValid; `make test ONLY=ca` */
#include <stdio.h>
#include <string.h>
#define PCP_HOST
#include "../copper/piccopper.c"
#include "../copper/ca.c"
#include "../render/pen_rule.h"

static int fails;
static void check(int ok, const char *what) { if (!ok) { fails++; printf("[ERROR] %s\n", what); } }

static void t_assign(void)
{
    UWORD cnt[16] = {0}; unsigned char ex[16] = {0}; struct CaRow a, b; WORD k;
    cnt[1] = 5; cnt[3] = 80; cnt[4] = 5; cnt[9] = 20; cnt[12] = 80; cnt[7] = 300; ex[7] = 1;
    for (k = 2; k <= 8; k *= 2) {
        ca_assign(cnt, ex, 16, k, &a);
        check(a.n == (k < 5 ? k : 5), "ca_assign: n is min(k, colours used and not exact)");
        check(a.col[0] == 3 && a.col[1] == 12, "ca_assign: equal weights rank the lower index first");
        if (k >= 4) check(a.col[2] == 9 && a.col[3] == 1, "ca_assign: tie 1 vs 4 keeps 1");
        memset(&b, 0xa5, sizeof b); ca_assign(cnt, ex, 16, k, &b);
        check(a.n == b.n && !memcmp(a.col, b.col, a.n), "ca_assign: deterministic");
    }
    ca_assign(cnt, ex, 16, 8, &a);
    for (k = 0; k < a.n; k++) check(a.col[k] != 7, "ca_assign: a colour the stock pens show exactly gets no copper pen");
    memset(cnt, 0, sizeof cnt);
    check(ca_assign(cnt, ex, 16, 4, &a) == 0, "ca_assign: an empty row assigns nothing");
}

static void t_shift(void)
{
    struct CaRow r[6]; WORD i;
    for (i = 0; i < 6; i++) { r[i].n = 1; r[i].col[0] = (unsigned char)i; }
    ca_shift(r, 6, 2);
    check(r[0].col[0] == 2 && r[3].col[0] == 5 && r[3].n == 1 && r[4].n == 0 && r[5].n == 0, "ca_shift: up 2");
    for (i = 0; i < 6; i++) { r[i].n = 1; r[i].col[0] = (unsigned char)i; }
    ca_shift(r, 6, -1);
    check(r[0].n == 0 && r[1].col[0] == 0 && r[5].col[0] == 4, "ca_shift: down 1");
    ca_shift(r, 6, 9);
    for (i = 0; i < 6; i++) check(r[i].n == 0, "ca_shift: a scroll of the whole screen blanks every row");
}

static struct PcpEnt e[2 * 8 * 8 * 4 * 2];

/* what the screen shows: the colour register reg holds at (line, h) once the copper ran pcpMerge's list of e alone,
   from stock (the merged list's restores included) */
static struct PcpEnt mo[4 * 2 * 8 * 8 * 4 * 2];
static UWORD shown(const struct PcpEnt *f, LONG fn, const UWORD *stock, UWORD reg, WORD line, UWORD h)
{
    struct PcpFrag fr; LONG i, m; UWORD v = stock[(reg - 0x180) / 2];
    fr.e = (struct PcpEnt *)f; fr.n = fn; fr.cls = PCP_CLS_CONSOLE;
    m = pcpMerge(&fr, 1, stock, 0, 1, mo, (LONG)(sizeof mo / sizeof *mo), 0, -9);   /* the wrap the ca_frag calls here get: none */
    for (i = 0; i < m && (mo[i].line < line || (mo[i].line == line && mo[i].h <= h)); i++)
        if (mo[i].reg == reg) v = mo[i].val & 0xfff;
    return v;
}

static void t_frag(void)
{
    UWORD rgb[16], stock[32]; struct CaRow rows[4]; UWORD cnt[16] = {0}; LONG n; WORD i, k;
    static const unsigned char pen[8] = {8, 9, 10, 11, 12, 13, 14, 15}, gap[2] = {3, 13};
    for (i = 0; i < 16; i++) rgb[i] = (UWORD)(0x111 * (i & 15));
    for (i = 0; i < 32; i++) stock[i] = 0x0f0;
    cnt[2] = 9; cnt[5] = 4; cnt[11] = 30;
    for (i = 0; i < 4; i++) ca_assign(cnt, 0, 16, 4, rows + i);
    rows[2].n = 0;
    for (k = 2; k <= 8; k *= 2) {
        n = ca_frag(rows, 0, 3, 44, 8, 0, 0xe3, pen, k, rgb, stock, 0, 0, -9, e);
        check(n == 4 * 8 * k && pcpValid(e, n), "ca_frag: whole width, one set per line at h 0, valid");
        check(e[0].h == 0 && e[0].line == 44 && e[0].reg == 0x190 && e[0].val == rgb[11], "ca_frag: first pen, heaviest colour");
        check(e[2 * 8 * k + 0].val == 0x0f0, "ca_frag: an unassigned row puts the stock colour back");
        n = ca_frag(rows, 0, 3, 44, 8, 0x40, 0xc0, pen, k, rgb, stock, 0, 0, -9, e);
        check(n == 4 * 8 * 2 * k + 1 && pcpValid(e, n), "ca_frag: window, load at hb and PCP_REST at he on every line, one put-back before them, valid");
        n = ca_frag(rows, 0, 3, 45, 7, 0x40, 0xc0, pen, k, rgb, stock, 1, 0, -9, e);
        check(n > 0 && pcpValid(e, n), "ca_frag: lace, valid");
        for (i = 0; i < n; i++) check(!(e[i].line & 1), "ca_frag: lace keeps h > 0 entries on even lines");
    }
    n = ca_frag(rows, 0, 3, 44, 8, 0x40, 0xc0, gap, 2, rgb, stock, 0, 0, -9, e);
    check(n > 0 && pcpValid(e, n) && e[0].lo == PCP_REST && e[1].reg == 0x186 && e[2].reg == 0x19a, "ca_frag: pens 3 and 13, valid");
    /* aga256 artefacts: held pens loaded at hb with a put-back on every line overran the line's copper time on hires
       8 planes and the loads landed 20+ columns late (first cells and a stripe in stock colours) */
    n = ca_frag(rows, 0, 3, 44, 8, 0x40, 0xc0, gap, 2, rgb, stock, 0, 3, -9, e);
    /* a 68000 took 0.5 s per change with one set per line (928 entries for 29 rows of 4 pens) */
    check(n == 4 * 2 + 2 && pcpValid(e, n), "ca_frag: held pens, one set per row, one on the last line, no put-back");
    for (i = 0; i < n; i++) check(e[i].h == 0 && e[i].lo == (i < 8 ? PCP_HOLD : 0), "ca_frag: held pens load at h 0, the last set ends the hold");
    for (i = 0; i < 2; i++)
        check(shown(e, n, stock, (UWORD)(0x180 + 2 * gap[i]), 44 + 4 * 8, 0) == stock[gap[i]], "ca_frag: stock colours on the line after the last row");
    n = ca_frag(rows, 1, 1, 44, 1, 0x40, 0xc0, gap, 2, rgb, stock, 0, 3, -9, e);
    check(n == 2 && pcpValid(e, n) && !e[0].lo && !e[1].lo, "ca_frag: one row of one line holds nothing");
    n = ca_frag(rows, 0, 3, 44, 8, 0, 0xe3, gap, 2, rgb, stock, 0, 1, -9, e);
    check(n == 4 * 8 + 4 + 1 && pcpValid(e, n), "ca_frag: whole width, a borrowed pen is still set on every line");
    n = ca_frag(rows, 0, 3, 45, 7, 0x40, 0xc0, gap, 2, rgb, stock, 1, 1, -9, e);
    check(n == 28 * 1 + 14 * 2 && pcpValid(e, n), "ca_frag: one held, one borrowed pen, lace, valid");
    for (i = 0; i < n; i++) check(e[i].reg == 0x186 ? e[i].h == 0 : (e[i].h > 0 && !(e[i].line & 1)), "ca_frag: the borrowed pen keeps its span, even lines");
    /* aga256 first-cell pens (rig 44, e86b8258): held pens set at h 0 of the row's first line only; the merge puts
       stock back at h 0 of the next line, so lines 1..7 of every cell drawn with a held pen showed the pen's stock grey */
    {
        static const WORD l0[2] = {44, 45};
        WORD l, y, r, ok = 1;
        for (l = 0; l < 2; l++)
            for (k = 0; k <= 1; k++) {   /* k 0: both pens held, 1: pen 3 held, pen 13 borrowed */
                n = ca_frag(rows, 0, 3, l0[l], 8, 0x40, 0xc0, gap, 2, rgb, stock, l, k ? 1 : 3, -9, e);
                for (r = 0; r < 4; r++)
                    for (y = 0; y < 8; y++)
                        for (i = 0; i < 2 && !(l && ((l0[l] + y) & 1)); i++)   /* lace: an odd line runs as its even pair's field line */
                            ok &= shown(e, n, stock, (UWORD)(0x180 + 2 * gap[i]), (WORD)(l0[l] + r * 8 + y), 0x80)
                                  == (i < rows[r].n ? rgb[rows[r].col[i]] : stock[gap[i]]);
            }
        check(ok, "ca_frag: every line of a row shows its copper colours mid-row (held and borrowed, lace too)");
    }
}

/* a colour map model: held[p] = another program has pen p; depth > 4 has no reserve (vr_pen_free answers -1) */
struct map { int n, depth; unsigned char held[32]; };
static long m_own(void *u, unsigned long pen, int exact)
{
    struct map *m = u;
    if (pen >= (unsigned long)m->n || m->held[pen]) return -1;
    m->held[pen] = 1;
    return (long)pen;
}
static int m_free(void *u)
{
    struct map *m = u; int p, f = 0;
    if (m->depth > 4) return -1;
    for (p = 0; p < m->n; p++) f += !m->held[p];
    return f;
}
static void m_drop(void *u, long pen) { ((struct map *)u)->held[pen] = 0; }
static long m_lend(void *u, WORD pen) { (void)u; return pen > 3 ? pen : -1; }   /* DrawInfo pens 1..3 */
static long m_take(void *u, WORD pen) { return vr_reserve_rule(m_own, m_free, m_drop, u, (unsigned long)pen, 1); }

static long m_mine(void *u, WORD pen) { (void)u; return pen; }

static void t_pick(void)
{
    struct map m; unsigned char out[CA_MAXK]; WORD k, p; unsigned held;
    (void)vr_obtain_rule; (void)vr_own_rule;   /* pen_rule.h's other rules: not used here */
    /* 16 colours, top pens 15, 14, 12 and 0..8 held: free 13, 11, 10, 9 -> 4 free, 3 stay for SuperType, 1 for copper */
    memset(&m, 0, sizeof m); m.n = 16; m.depth = 4;
    for (p = 0; p <= 8; p++) m.held[p] = 1;
    m.held[15] = m.held[14] = m.held[12] = 1;
    k = ca_pick(m_take, 0, &m, 16, 4, 0, out, &held);
    check(k == 1 && out[0] == 13, "ca_pick: top pens held, takes the free pen 13 below them");
    check(m_free(&m) == VR_PEN_RESERVE, "ca_pick: 16 colours keep VR_PEN_RESERVE entries free");
    /* 32 colours (no reserve), held 31, 29, 28, 26: non-contiguous 30, 27, 25, 24 ascending */
    memset(&m, 0, sizeof m); m.n = 32; m.depth = 5;
    m.held[31] = m.held[29] = m.held[28] = m.held[26] = 1;
    k = ca_pick(m_take, 0, &m, 32, 4, 0, out, &held);
    check(k == 4 && out[0] == 24 && out[1] == 25 && out[2] == 27 && out[3] == 30, "ca_pick: any free pens, not contiguous, ascending");
    /* 8 colours, only 3 free: all reserved for SuperType -> 0, copper off (CA_NOPENS) */
    memset(&m, 0, sizeof m); m.n = 8; m.depth = 3;
    for (p = 0; p < 5; p++) m.held[p] = 1;
    k = ca_pick(m_take, 0, &m, 8, 4, 0, out, &held);
    check(k == 0 && m_free(&m) == 3, "ca_pick: no pen past the reserve gives 0, nothing kept");
    /* every pen held: 0 */
    memset(m.held, 1, sizeof m.held);
    check(ca_pick(m_take, 0, &m, 8, 4, 0, out, &held) == 0, "ca_pick: all pens held gives 0");
    /* pen 0 is never taken */
    memset(&m, 0, sizeof m); m.n = 32; m.depth = 5;
    for (p = 1; p < 32; p++) m.held[p] = 1;
    check(ca_pick(m_take, 0, &m, 32, 4, 0, out, &held) == 0, "ca_pick: pen 0 (background) is never a copper pen");
    /* 16-colour Workbench, every pen held (Workbench, DOpus, IPrefs): borrows 15..12, none obtained */
    memset(&m, 0, sizeof m); m.n = 16; m.depth = 4;
    memset(m.held, 1, sizeof m.held);
    k = ca_pick(m_take, m_lend, &m, 16, 4, 0, out, &held);
    check(k == 4 && out[0] == 12 && out[3] == 15 && held == 0, "ca_pick: all pens held, borrows 4 top pens");
    /* 32 colours (no reserve), only pen 30 free: 30 obtained, 31, 29, 28 borrowed */
    memset(&m, 0, sizeof m); m.n = 32; m.depth = 5;
    memset(m.held, 1, sizeof m.held); m.held[30] = 0;
    k = ca_pick(m_take, m_lend, &m, 32, 4, 0, out, &held);
    check(k == 4 && out[0] == 28 && out[1] == 29 && out[2] == 30 && out[3] == 31 && held == 4,
          "ca_pick: free pen first and marked held, borrowed fill-up, ascending");
    /* lend refuses DrawInfo pens 1..3 and pen 0 is never asked: 4 colours, 2 asked -> none */
    memset(&m, 0, sizeof m); m.n = 4; m.depth = 2;
    memset(m.held, 1, sizeof m.held);
    check(ca_pick(m_take, m_lend, &m, 4, 2, 0, out, &held) == 0, "ca_pick: never borrows pen 0 or a DrawInfo pen");
    /* rig 3 (RA-15c): the window's paper and ink sat on pens the copper borrowed, so the row colours showed behind
       the text. own = pens 15 (paper) and 13 (ink), every pen held: borrows 14, 12, 11, 10 */
    memset(&m, 0, sizeof m); m.n = 16; m.depth = 4;
    memset(m.held, 1, sizeof m.held);
    k = ca_pick(m_take, m_lend, &m, 16, 4, 1UL << 15 | 1UL << 13, out, &held);
    check(k == 4 && out[0] == 10 && out[1] == 11 && out[2] == 12 && out[3] == 14 && held == 0,
          "ca_pick: a copper pen is never one of the window's own pens (borrowed)");
    /* ca_open_own: every pen is granted. 4 colours, pen 0 the paper: pens 1..3, all held (set at h 0) */
    k = ca_pick(m_mine, 0, 0, 4, 3, 0, out, &held);
    check(k == 3 && out[0] == 1 && out[1] == 2 && out[2] == 3 && held == 7, "ca_pick: a 4 colour screen of the caller's own");
    k = ca_pick(m_mine, 0, 0, 8, 4, 1UL << 7, out, &held);
    check(k == 4 && out[0] == 3 && out[3] == 6 && held == 15, "ca_pick: an 8 colour screen keeps the caller's ink");
    m.held[15] = 0; m.held[9] = 0; m.depth = 5;   /* no reserve: free pens 15 and 9, 15 is the window's */
    k = ca_pick(m_take, m_lend, &m, 16, 2, 1UL << 15 | 1UL << 13, out, &held);
    check(k == 2 && out[0] == 9 && out[1] == 14 && held == 1 && !m.held[15],
          "ca_pick: a copper pen is never one of the window's own pens (free)");
    /* RA-15e: the border's pens join own, so a borrowed copper pen never recolours the window frame */
    check(ca_pen_bit(5) == 1UL << 5 && ca_pen_bit(31) == 1UL << 31, "ca_pen_bit: a border pen 1..31 joins own");
    check(ca_pen_bit(-1) == 0 && ca_pen_bit(0) == 0 && ca_pen_bit(32) == 0,
          "ca_pen_bit: off the raster, pen 0 and bank 1+ add nothing");
    memset(m.held, 1, sizeof m.held);
    m.depth = 4;
    k = ca_pick(m_take, m_lend, &m, 16, 4, ca_pen_bit(15) | ca_pen_bit(14) | ca_pen_bit(-1), out, &held);
    check(k == 4 && out[0] == 10 && out[3] == 13 && held == 0,
          "ca_pick: all pens held, never borrows a pen the window frame shows");
}

/* rig 3 (RA-15c): PAL lace, rows below screen line 422 had no copper colours and the row on it was half coloured.
   Beam line 255: put-backs that run past the line end miss graphics' wrap WAIT and the list dies for the frame */
static void t_wrap(void)
{
    static struct PcpEnt e[4 * 16 * 2 * 4];
    struct CaRow rows[4]; unsigned char pen[2] = {3, 13}; UWORD rgb[16] = {0}, stock[32] = {0};
    LONG n, i; int late = 0, load = 0, rest = 0;
    memset(rows, 0, sizeof rows);
    /* 4 rows of 16 lines from line 400, lace, wrap at 422/423; pen 3 held, pen 13 borrowed, full-width put-back */
    n = ca_frag(rows, 0, 3, 400, 16, 0x40, 0xe0, pen, 2, rgb, stock, 1, 1, 422, e);
    check(n > 0 && pcpValid(e, n), "wrap: valid");
    for (i = 0; i < n; i++) {
        if (e[i].line == 422 || e[i].line == 423) { late += e[i].h > 0x40; load += e[i].h == 0x40; }
        else rest += e[i].lo == PCP_REST;
    }
    check(!late, "wrap: no put-back at the end of beam line 255 (rows below keep their colours)");
    check(load == 1, "wrap: the wrap line still loads its borrowed pen");
    check(rest == 31, "wrap: every other even line keeps its put-back");
    /* a narrow window's put-back ends in time: kept */
    n = ca_frag(rows, 0, 3, 400, 16, 0x40, 0x80, pen, 2, rgb, stock, 1, 1, 422, e);
    for (rest = 0, i = 0; i < n; i++) rest += e[i].lo == PCP_REST;
    check(rest == 32, "wrap: a put-back that ends before the wrap WAIT stays");
}

/* 8 planes: copper pens stay in colour bank 0 (pens 1..31) whatever the screen's pen count */
static int asked_high;
static long spy_take(void *u, WORD pen) { if (pen >= 32) asked_high = 1; return ((struct map *)u)->held[pen & 31] ? -1 : pen; }
static void t_deep(void)
{
    struct map m; unsigned char out[CA_MAXK]; WORD k, p; unsigned held;
    memset(&m, 0, sizeof m); m.n = 32; m.depth = 8;
    for (p = 0; p < 28; p++) m.held[p] = 1;   /* 28..31 free */
    k = ca_pick(spy_take, 0, &m, 256, 8, 0, out, &held);
    check(!asked_high, "ca_pick: 256 colours never asks a pen past 31 (bank 0)");
    check(k == 4 && out[0] == 28 && out[3] == 31 && held == 15, "ca_pick: 256 colours takes the free bank 0 pens");
    check(ca_mode_why(8, 1, 0, 0, 1) == CA_OK, "ca_mode_why: AGA hires 8 planes, 4x fetch runs");
    check(ca_mode_why(8, 0, 0, 0, 1) == CA_OK, "ca_mode_why: AGA low resolution 8 planes, 4x fetch runs");
    check(ca_mode_why(8, 0, 0, 0, 0) == CA_NOMOVES, "ca_mode_why: low resolution 8 planes, 1x fetch, no copper cycles");
    check(ca_mode_why(6, 0, 0, 0, 0) == CA_OK, "ca_mode_why: low resolution 6 planes, 1x fetch keeps cycles");
    check(ca_mode_why(4, 1, 0, 0, 0) == CA_NOMOVES, "ca_mode_why: hires 4 planes, 1x fetch, as before");
    check(ca_mode_why(5, 0, 0, 0, 0) == CA_OK, "ca_mode_why: low resolution 5 planes, as before");
    check(ca_mode_why(6, 0, 0, 1, 1) == CA_DEPTH, "ca_mode_why: HAM or EHB refused");
    check(ca_mode_why(2, 0, 1, 0, 1) == CA_DEPTH, "ca_mode_why: super hires refused, as before");
}

static void t_nearest(void)
{
    UWORD st[4] = {0x000, 0xF00, 0xE00, 0x00F};
    unsigned char cop[1] = {1};
    check(ca_nearest(st, 4, cop, 1, 0xF00) == 2, "ca_nearest: skips the copper pen, takes the next nearest");
    check(ca_nearest(st, 4, cop, 0, 0xF00) == 1, "ca_nearest: no copper pens, exact pen");
    check(!strcmp(ca_why_text(CA_NOSLOT), "other windows use all copper slots") && !strcmp(ca_why_text(CA_OK), "")
          && !strcmp(ca_why_text(99), ""), "ca_why_text: shared refusal words, empty for on or unknown");
}

/* RA-15c: on 16 colours the renderer holds the nearest pen for bright yellow (white); counted exact, the colour never
   got a copper pen and its row stayed white */
static void t_exact(void)
{
    UWORD st[4] = {0x000, 0xFFF, 0xFF5, 0x00F};
    unsigned char cop[1] = {2};
    UWORD cnt[4] = {0, 0, 0, 0};
    unsigned char exact[4];
    struct CaRow a;
    WORD c;
    check(!ca_exact(st, 4, cop, 0, 1, 0xFF5), "ca_exact: bright yellow drawn with the nearest pen (white) is not exact");
    check(ca_exact(st, 4, cop, 0, 1, 0xFFF), "ca_exact: white on the white pen is exact");
    check(!ca_exact(st, 4, cop, 1, 2, 0xFF5), "ca_exact: a copper pen is never exact");
    check(!ca_exact(st, 4, cop, 0, 4, 0xFF5) && !ca_exact(st, 4, cop, 0, -1, 0xFF5), "ca_exact: a pen outside the screen is not exact");
    /* the row of colour 3 (bright yellow) whose held pen is white: the colour gets the row's copper pen */
    for (c = 0; c < 4; c++) exact[c] = (unsigned char)ca_exact(st, 4, cop, 1, 1, c == 3 ? 0xFF5 : 0xFFF);
    cnt[3] = 12;
    check(ca_assign(cnt, exact, 4, 1, &a) == 1 && a.col[0] == 3, "ca_assign: a bright yellow row held on white gets a copper pen");
}

/* the renderer's ANSI pen grab (pens_amiga.c vr_pen_best): any free entry, under the same reserve */
static long m_any(void *u, unsigned long rgb, int exact)
{
    struct map *m = u; long p;
    (void)rgb; (void)exact;
    for (p = 1; p < m->n; p++)
        if (!m->held[p]) { m->held[p] = 1; return p; }
    return -1;
}
static int m_ansi(struct map *m, long *got)
{
    int n = 0; long p;
    while (n < 16 && (p = vr_reserve_rule(m_any, m_free, m_drop, m, 0, 1)) >= 0) got[n++] = p;
    return n;
}

/* rig 42: copper switched on in a window whose renderer already took its ANSI pens down to the reserve was refused
   ("no free pens"). amiga_render.c vr_set_copper gives the renderer's pens back before ca_open */
static void t_order(void)
{
    struct map m; unsigned char out[CA_MAXK]; long got[16]; WORD p; int i, n; unsigned held;
    memset(&m, 0, sizeof m); m.n = 16; m.depth = 4;
    for (p = 0; p < 8; p++) m.held[p] = 1;                       /* 8 free, as penprobe counted */
    n = m_ansi(&m, got);
    check(n == 5 && m_free(&m) == VR_PEN_RESERVE, "order: the renderer alone stops at VR_PEN_RESERVE free");
    check(ca_pick(m_take, 0, &m, 16, 4, 0, out, &held) == 0, "order: copper after the renderer's pens gets none");
    for (i = 0; i < n; i++) m_drop(&m, got[i]);                    /* vr_palette_changed */
    check(ca_pick(m_take, 0, &m, 16, 4, 0, out, &held) == 4, "order: renderer's pens given back first, copper gets 4 of 8 free");
    m_ansi(&m, got);
    check(m_free(&m) == VR_PEN_RESERVE, "order: renderer and copper both active, VR_PEN_RESERVE stay free");
}

static void test_state(void)
{
    static const unsigned char pen[] = {12, 13};
    static const WORD v[] = {0, -1, 2, 1, 5, CA_B_COVER | CA_B_LOST, -1, 2, 640};
    char t[100], s[8];
    ca_state_text(t, sizeof t, v, pen);
    check(!strcmp(t, "waiting (cover lost) slot -1 pens 12*,13 lit 5 open -1 set 2 ents 640"), "state: the /setup words");
    ca_state_text(s, sizeof s, v, pen);
    check(!strcmp(s, "waiting"), "state: cut at the buffer's end");
}

static void t_retry(void)
{
    WORD tries = 0, i, n = 0;
    check(ca_retry(PCP_YIELD, &tries) && ca_retry(PCP_NOMEM, &tries) && tries == 2, "retry: YIELD and NOMEM send again");
    check(!ca_retry(PCP_LIGHT, &tries) && tries == 0, "retry: an installed answer stops and starts the count over");
    check(!ca_retry(PCP_FAIL, &tries) && !ca_retry(PCP_SAME, &tries) && !ca_retry(PCP_HEAVY, &tries), "retry: FAIL, SAME, HEAVY never resend");
    for (i = 0; i < 2 * CA_RETRY; i++) n += ca_retry(PCP_YIELD, &tries);
    check(n == CA_RETRY + (CA_RETRY - 1), "retry: CA_RETRY in a row, then a give-up that starts the count over");
}

/* ca_span: the k loads (MOVE i lands at beam 2 * hb + PCP_LEAD + i * 2 * PCP_MOVE lores) end by the text's first
   pixel; a window left of 0 keeps them off the pixels left of it. Rig result-4 ibmcon-22: a 16-colour hires window
   at left 0 had its loads clamped to the window edge, the first landed 1 lores pixel into the text (a red sliver) */
static void t_span(void)
{
    static const WORD diws[] = { 0x81, 0x5c }, lefts[] = { 0, 8, 37, 40, 200 }, ks[] = { 1, 2, 4, 8 }, oxs[] = { 2, 4, 6, 300 };
    WORD d, res, l, k, o;
    UWORD hb, he;
    for (d = 0; d < 2; d++) for (res = 0; res <= 2; res++) for (l = 0; l < 5; l++) for (k = 0; k < 4; k++)
        for (o = 0; o < 4; o++) {
            WORD left = lefts[l], ox = oxs[o], x = left + ox, first, last, tx = PCP_BEAMX(diws[d], x, res);
            WORD edge = PCP_BEAMX(diws[d], left, res);
            ca_span(diws[d], res, left, x, x + 80, ks[k], &hb, &he);
            first = (WORD)(2 * hb + PCP_LEAD); last = (WORD)(first + (ks[k] - 1) * 2 * PCP_MOVE);
            check(!(hb & 1) && he > hb, "ca_span: hb on the copper grid, he after it");
            check(2 * he + PCP_LEAD >= PCP_BEAMX(diws[d], x + 80, res), "ca_span: the put-backs start past the text");
            check(first <= tx, "ca_span: the first load lands by the text's first column");
            /* left of the window only when the border holds no grid point, and then by under one grid step */
            if (left > 0) check(first >= edge || (first == 2 * PCP_WAITH(diws[d], x, res) + PCP_LEAD && edge - first < 4 - (tx - edge)),
                                "ca_span: no pen changes left of the window beyond the copper grid");
            if (left > 0 && tx - edge >= 3) check(first >= edge, "ca_span: a 3-lores border keeps every load inside the window");
            if (left == 0 || ox == 300) check(last <= tx, "ca_span: every load lands by the text start");
        }
    ca_span(0x81, 1, 0, 4, 644, 1, &hb, &he);   /* the rig window: hires, left 0, a 4-pixel border */
    check(2 * hb + PCP_LEAD <= PCP_BEAMX(0x81, 4, 1), "ca_span: left 0 hires window, the load lands by the text start");
    ca_span(0x81, 1, 40, 44, 604, 1, &hb, &he);   /* rig 6 run 3: hires, LeftEdge 40, a 4-pixel border */
    check(2 * hb + PCP_LEAD <= PCP_BEAMX(0x81, 44, 1), "ca_span: LeftEdge 40 hires window, the load lands by the text start");
}

/* rig result-8 B4: a hires window with a 4-pixel border at LeftEdge 8, 40, 200 coloured up to 3 pixels of its left
   neighbour. leaks: how many hires pixels left of the window the first load lands */
static WORD leaks(WORD diw, WORD left, WORD ox, WORD k)
{
    UWORD hb, he; WORD x;
    ca_span(diw, 1, left, left + ox, left + ox + 80, k, &hb, &he);
    x = (WORD)((2 * hb + PCP_LEAD - diw) * 2);
    return left > 0 && x < left ? left - x : 0;
}

static void t_nudge(void)
{
    static const WORD px[8] = {2, 3, 0, 0, 0, 0, 0, 1}, dx[8] = {2, 1, 0, 0, 0, 0, 0, -1};
    static const struct CaNudge none = {0, 0};
    WORD l, d, k, m, i, at, n; struct CaNudge from;
    for (l = 40; l < 48; l++) {
        from = none;
        check(leaks(0x81, l, 4, 4) == px[l - 40], "nudge: the pixels coloured left of the window by LeftEdge");
        check(ca_nudge(0x81, 1, l, 4, 400, 640, 4, &from) == dx[l - 40], "nudge: to the nearest LeftEdge that colours none");
    }
    for (d = 0x2c; d < 0xa0; d++) for (k = 1; k <= 8; k++) for (l = 0; l <= 240; l++) {
        from = none; m = ca_nudge(d, 1, l, 4, 400, 640, k, &from);
        check(m >= -2 && m <= 2 && !leaks(d, l + m, 4, k), "nudge: 2 pixels at most, none coloured there, any DIWSTRT");
        check(!m == !leaks(d, l, 4, k), "nudge: a good window stays, a bad one moves");
        check(l + m >= 0 && l + m + 400 <= 640, "nudge: the window stays on the screen");
        from = none; check(ca_nudge(d, 1, l + m, 4, 400, 640, k, &from) == 0, "nudge: a saved place does not creep at the next start");
    }
    from = none; check(ca_nudge(0x81, 1, 40, 4, 600, 640, 4, &from) == -2, "nudge: at the right screen edge it goes left");
    from = none; check(ca_nudge(0x81, 1, 1, 4, 639, 640, 4, &from) == -1, "nudge: LeftEdge 1 at the right screen edge goes to 0");
    from = none; check(ca_nudge(0x81, 1, 0, 4, 640, 640, 4, &from) == 0, "nudge: a full width window stays");
    from = none; check(ca_nudge(0x81, 1, -8, 4, 400, 640, 4, &from) == 0, "nudge: a window left of the screen stays");
    for (l = 0; l < 8; l++) { from = none; check(ca_nudge(0x81, 0, 40 + l, 4, 200, 320, 4, &from) == 0, "nudge: low resolution stays"); }
    /* the move is late (a held drag): asked once, the window is seen at the old place many times */
    for (from = none, n = i = 0, at = 40; i < 20; i++) n += ca_nudge(0x81, 1, at, 4, 400, 640, 4, &from) != 0;
    check(n == 1, "nudge: asked once while the window has not moved");
    ca_nudge_seen(&from, 42);
    check(ca_nudge(0x81, 1, 42, 4, 400, 640, 4, &from) == 0, "nudge: the asked place is good");
    check(ca_nudge(0x81, 1, 40, 4, 400, 640, 4, &from) == 2, "nudge: dragged back to the bad place later, moved again");
    ca_nudge_seen(&from, 42);
    check(ca_nudge(0x81, 1, 57, 4, 400, 640, 4, &from) == 1, "nudge: dragged to another bad place before it settled");
    /* rig result 9 T3: dropped at 144, grabbed again, the step waits, dropped at 95: the step is added to 95 */
    from = none; at = 95 + ca_nudge(0x81, 1, 144, 4, 360, 640, 4, &from);
    ca_nudge_seen(&from, at);
    at += ca_nudge(0x81, 1, at, 4, 360, 640, 4, &from);
    check(at >= 93 && at <= 97 && !leaks(0x81, at, 4, 4), "nudge: dropped at 144 then 95 with the step late, 2 pixels from 95 at most");
    /* the same for every pair of drops, with up to three late steps in a row, at the left, middle and right */
    for (l = 1; l < 24; l++) for (d = 1; d <= 280; d++) for (n = 1; n <= 3; n++) {
        /* the user cannot drop it past the right edge: a last drop at 281 (24 red cases) is no place of a 360 wide
           window, and 278 was the only good one ca_nudge could answer, 3 pixels from it */
        if (d + n - 1 + 360 > 640) continue;
        from = none; at = l;
        for (i = 0; i < n; i++) { at = (WORD)(d + i + ca_nudge(0x81, 1, at, 4, 360, 640, 4, &from)); ca_nudge_seen(&from, at); }
        if (at < 0 || at + 360 > 640) continue;   /* Intuition does not make such a move */
        if (from.dx && at == from.from) continue; /* dropped so that the step ends where it was asked: seen as not moved */
        at += ca_nudge(0x81, 1, at, 4, 360, 640, 4, &from);
        m = (WORD)(at - (d + n - 1));
        check(m >= -2 && m <= 2 && !leaks(0x81, at, 4, 4), "nudge: late steps end 2 pixels from the last drop at most");
    }
}

/* rig 6 run 3 (LeftEdge 40): a row whose first column's colour sat on pen[1] showed that pen's stock colour over the
   whole first glyph; pen[1] loaded one MOVE after pen[0] and the border holds only one load */
/* the h by which register reg's load (not a put-back) on line lands: its h plus one MOVE per entry before it at the
   same (line, h), which the copper runs back to back (pcpMerge keeps one WAIT per h) */
static UWORD landing(const struct PcpEnt *f, LONG fn, WORD line, UWORD reg)
{
    LONG i; UWORD at = 0;
    for (i = 0; i < fn; i++) {
        if (f[i].line != line || f[i].lo == PCP_REST) continue;
        at = i && f[i - 1].line == line && f[i - 1].h == f[i].h && f[i - 1].lo != PCP_REST ? (UWORD)(at + PCP_MOVE) : f[i].h;
        if (f[i].reg == reg) return at;
    }
    return 0xffff;
}

static void t_firstpen(void)
{
    UWORD rgb[16], stock[32], hb, he; struct CaRow row; LONG n; WORD f, k, l, i;
    static const unsigned char pen[4] = {12, 13, 14, 15};
    static const WORD lefts[] = {0, 8, 40, 200};
    UWORD cnt[16] = {0};
    for (i = 0; i < 16; i++) rgb[i] = (UWORD)(0x111 * i);
    for (i = 0; i < 32; i++) stock[i] = 0x7d6;
    memset(&row, 0xff, sizeof row); cnt[3] = 1;
    ca_assign(cnt, 0, 16, 2, &row);
    check(row.load[0] == 0 && row.load[CA_MAXK - 1] == 0, "first pen: ca_assign starts at pen 0");
    for (l = 0; l < 4; l++) for (k = 2; k <= 4; k += 2) for (f = 0; f < k; f++) {
        WORD x = lefts[l] + 4, ok = 1;
        UWORD t = PCP_WAITH(0x81, x, 1);
        memset(&row, 0, sizeof row);
        row.n = (unsigned char)k; row.load[0] = (unsigned char)f;
        for (i = 0; i < k; i++) row.col[i] = (unsigned char)(1 + i);
        ca_span(0x81, 1, lefts[l], x, x + 400, k, &hb, &he);
        n = ca_frag(&row, 0, 0, 44, 8, hb, he, pen, k, rgb, stock, 0, 0, -9, e);
        check(n > 0 && pcpValid(e, n), "first pen: valid fragment");
        for (i = 0; i < 8; i++)
            ok &= landing(e, n, (WORD)(44 + i), (UWORD)(0x180 + 2 * pen[f])) <= t;
        check(ok, "first pen: the first column's colour lands by the text start for any pen order");
        for (i = 0; i < k; i++)
            check(shown(e, n, stock, (UWORD)(0x180 + 2 * pen[i]), 44, (UWORD)(t + k * PCP_MOVE)) == rgb[row.col[i]],
                  "first pen: every pen holds its colour after the loads");
    }
}

/* the beam position (lores pixels, as PCP_BEAMX) from which register reg shows val on line, on the list pcpMerge and
   pcpIns make of f: PCP_MARK, the LOCT MOVEs and put-backs that run on into the next line (227 colour clocks) count */
static WORD lands(const struct PcpEnt *f, LONG fn, const UWORD *stock, const UWORD *slo, WORD line, UWORD reg, UWORD val)
{
    struct PcpFrag fr; struct PcpCop c[7]; LONG i, m; WORD j, n, l = -1, pos = 0; UWORD at = 0;
    fr.e = (struct PcpEnt *)f; fr.n = fn; fr.cls = PCP_CLS_CONSOLE;
    m = pcpMerge(&fr, 1, stock, slo, 1, mo, (LONG)(sizeof mo / sizeof *mo), 0, -9);
    for (i = 0; i < m; i++) {
        n = pcpIns(mo, i, 0, 0, 1, 0, &at, c);
        for (j = 0; j < n; j++) {
            if (!c[j].op) {
                if ((WORD)c[j].a != l) { pos = (WORD)c[j].a == l + 1 ? pos - 227 : 0; l = (WORD)c[j].a; }
                if (pos < (WORD)c[j].v) pos = (WORD)c[j].v;
                continue;
            }
            if (l == line && c[j].a == reg && c[j].v == val) return (WORD)(2 * pos + PCP_LEAD);
            pos += PCP_MOVE;
        }
    }
    return 0x7fff;
}

/* rig 6 run 7: the header's first line in the pen's stock colour (LeftEdge 8, 40, 200: PCP_MARK ran before the list's
   first load), and column 3 of a row of three colours one pixel late (LeftEdge 40: its pen loaded third) */
static void t_firstline(void)
{
    static const unsigned char pen[4] = {4, 5, 6, 7};
    static const WORD lefts[] = {0, 8, 40, 200}, col[3] = {15, 3, 0};   /* the column that first shows rows[1].col[i] */
    static const struct CaRow rows[2] = { {1, {7}, {0}}, {3, {2, 1, 7}, {2, 1, 0}} };   /* the header; page 1 row 1 */
    UWORD rgb[16], stock[32], slo[32], hb, he; LONG n; WORD i, l, y, x, ok;
    for (i = 0; i < 16; i++) rgb[i] = (UWORD)(0x111 * i);
    for (i = 0; i < 32; i++) { stock[i] = 0x7d6; slo[i] = PCP_LO | 0xca7; }
    for (l = 0; l < 4; l++) {
        x = lefts[l] + 4;
        ca_span(0x81, 1, lefts[l], x, 636, 4, &hb, &he);
        n = ca_frag(rows, 0, 1, 25, 8, hb, he, pen, 4, rgb, stock, 0, 0, -9, e);
        check(n > 0 && pcpValid(e, n), "first line: valid fragment");
        for (ok = 1, y = 0; y < 8; y++)
            ok &= lands(e, n, stock, slo, (WORD)(25 + y), 0x188, rgb[7]) <= PCP_BEAMX(0x81, x, 1);
        check(ok, "first line: the list's first row has its colour by the text start on every line");
        for (ok = 1, y = 0; y < 8; y++) for (i = 0; i < 3; i++)
            ok &= lands(e, n, stock, slo, (WORD)(33 + y), (UWORD)(0x180 + 2 * pen[i]), rgb[rows[1].col[i]])
                  <= PCP_BEAMX(0x81, x + 8 * col[i], 1);
        check(ok, "first line: three colours land by the columns that first show them");
    }
}

/* load bytes a torn row may hold (every value, twice the same) still load each pen once */
static void t_loadorder(void)
{
    static const unsigned char pen[4] = {4, 5, 6, 7};
    struct CaRow r = {4, {1, 2, 3, 4}, {3, 3, 200, 1}}; UWORD rgb[16] = {0}, stock[32] = {0}; LONG n; WORD i, m = 0;
    n = ca_frag(&r, 0, 0, 44, 1, 0x40, 0xc0, pen, 4, rgb, stock, 0, 0, -9, e);
    check(n == 9 && pcpValid(e, n) && e[1].reg == 0x18e && e[2].reg == 0x18a, "load order: named pens first");
    for (i = 1; i < 5; i++) m |= 1 << ((e[i].reg - 0x188) >> 1);
    check(m == 15, "load order: every pen loads once");
    n = ca_frag(&r, 0, 0, 44, 1, 0x40, 0x44, pen, 4, rgb, stock, 0, 0, -9, e);
    check(n == 9 && pcpValid(e, n) && e[1].reg == 0x188, "load order: no room before the put-backs, one run");
}

int main(void)
{
    test_state();
    t_assign(); t_shift(); t_frag(); t_pick(); t_deep(); t_nearest(); t_exact(); t_order(); t_wrap(); t_retry(); t_span(); t_nudge(); t_firstpen(); t_firstline(); t_loadorder();
    printf(fails ? "[ERROR] test_ca: %d failed\n" : "[OK] test_ca%.0d\n", fails);
    return fails != 0;
}
