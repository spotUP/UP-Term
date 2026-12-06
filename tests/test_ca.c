/* test_ca.c -- host test of copper/ca.c (copper ANSI colours, pure part): ca_assign's ranking, ca_shift, and that
   ca_frag's fragments pass piccopper's pcpValid; `make test ONLY=ca` */
#include <stdio.h>
#include <string.h>
#define PCP_HOST
#include "../copper/piccopper.c"
#include "../copper/ca.c"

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

static void t_frag(void)
{
    UWORD rgb[16], stock[32]; struct CaRow rows[4]; UWORD cnt[16] = {0}; LONG n; WORD i, k;
    for (i = 0; i < 16; i++) rgb[i] = (UWORD)(0x111 * (i & 15));
    for (i = 0; i < 32; i++) stock[i] = 0x0f0;
    cnt[2] = 9; cnt[5] = 4; cnt[11] = 30;
    for (i = 0; i < 4; i++) ca_assign(cnt, 0, 16, 4, rows + i);
    rows[2].n = 0;
    for (k = 2; k <= 8; k *= 2) {
        n = ca_frag(rows, 0, 3, 44, 8, 0, 0xe3, 8, k, rgb, stock, 0, e);
        check(n == 4 * k && pcpValid(e, n), "ca_frag: whole width, one set per row, valid");
        check(e[0].h == 0 && e[0].line == 44 && e[0].reg == 0x190 && e[0].val == rgb[11], "ca_frag: first pen, heaviest colour");
        check(e[2 * k + 0].val == 0x0f0, "ca_frag: an unassigned row puts the stock colour back");
        n = ca_frag(rows, 0, 3, 44, 8, 0x40, 0xc0, 8, k, rgb, stock, 0, e);
        check(n == 4 * 8 * 2 * k && pcpValid(e, n), "ca_frag: window, load at hb and PCP_REST at he on every line, valid");
        n = ca_frag(rows, 0, 3, 45, 7, 0x40, 0xc0, 8, k, rgb, stock, 1, e);
        check(n > 0 && pcpValid(e, n), "ca_frag: lace, valid");
        for (i = 0; i < n; i++) check(!(e[i].line & 1), "ca_frag: lace keeps h > 0 entries on even lines");
    }
}

int main(void)
{
    t_assign(); t_shift(); t_frag();
    printf(fails ? "[ERROR] test_ca: %d failed\n" : "[OK] test_ca%.0d\n", fails);
    return fails != 0;
}
