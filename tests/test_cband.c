/* test_cband.c -- host test of copper/cband.c (copper colour bands, pure part): every builder's fragment passes
   piccopper's pcpValid, LACE pairs carry the same entries, cb_join's precedence, cb_pick's collisions;
   `make test ONLY=cband` */
#include <stdio.h>
#include <string.h>
#define PCP_HOST
#include "../copper/piccopper.c"
#include "../copper/cband.c"

static int fails;
static void check(int ok, const char *what) { if (!ok) { fails++; printf("[ERROR] %s\n", what); } }

static struct PcpEnt e[4096], f[4096], j[8192];

static void t_band(void)
{
    static const unsigned char pen[3] = {5, 1, 3}, dup[2] = {2, 2}, big[1] = {32};
    static const ULONG rgb[3] = {0x12ab3c, 0xffffff, 0x000000};
    LONG n, i, k;
    n = cb_band(10, 20, pen, rgb, 3, 0, e, 4096);
    check(n == 11 * 3 && pcpValid(e, n), "cb_band: 3 pens on 11 lines, valid");
    check(e[0].line == 10 && e[0].reg == 0x182 && e[1].reg == 0x186 && e[2].reg == 0x18a, "cb_band: a line's pens ascend");
    check(e[2].val == 0x1a3 && e[2].lo == (PCP_LO | 0x2bc), "cb_band: 24-bit colour, high nibbles in val, low in lo");
    for (i = 0; i < n; i++) check(e[i].h == 0, "cb_band: h 0 only");
    check(cb_band(10, 20, dup, rgb, 2, 0, e, 4096) == -1, "cb_band: a pen twice is refused");
    check(cb_band(10, 20, big, rgb, 1, 0, e, 4096) == -1, "cb_band: pen 32 (bank 1) is refused");
    check(cb_band(10, 20, pen, rgb, 3, 0, e, 32) == -1, "cb_band: too small a cap is refused");
    check(cb_band(20, 10, pen, rgb, 3, 0, e, 4096) == 0, "cb_band: no lines, no entries");
    /* LACE: 11..20 becomes 10..21, whole pairs, the odd line the same entries as its pair */
    n = cb_band(11, 20, pen, rgb, 3, 1, e, 4096);
    check(n == 12 * 3 && pcpValid(e, n) && e[0].line == 10 && e[n - 1].line == 21, "cb_band: lace covers whole line pairs");
    for (i = 0; i + 3 < n; i += 6)
        for (k = 0; k < 3; k++)
            check(e[i + k].line + 1 == e[i + k + 3].line && e[i + k].reg == e[i + k + 3].reg && e[i + k].val == e[i + k + 3].val
                  && e[i + k].lo == e[i + k + 3].lo, "cb_band: lace odd line carries its pair's entries");
}

static void t_ramp(void)
{
    LONG n, i;
    n = cb_ramp(0, 15, 4, 0x000000, 0xf0f0f0, 0, e, 4096);
    check(n == 16 && pcpValid(e, n), "cb_ramp: one entry per line, valid");
    check(e[0].val == 0x000 && e[15].val == 0xfff && e[15].lo == PCP_LO, "cb_ramp: ends exact");
    for (i = 1; i < n; i++) check(e[i].val >= e[i - 1].val, "cb_ramp: monotone");
    n = cb_ramp(0, 15, 4, 0xf0f0f0, 0x000000, 0, e, 4096);
    check(n == 16 && e[0].val == 0xfff && e[15].val == 0 && e[15].lo == PCP_LO, "cb_ramp: downwards, ends exact");
    n = cb_ramp(3, 14, 4, 0x000000, 0xffffff, 1, e, 4096);
    check(n == 14 && pcpValid(e, n) && e[0].line == 2 && e[n - 1].line == 15, "cb_ramp: lace whole pairs, valid");
    for (i = 0; i < n; i += 2) check(e[i].val == e[i + 1].val && e[i].lo == e[i + 1].lo, "cb_ramp: lace pair same colour");
    check(cb_ramp(0, 15, 40, 0, 0, 0, e, 4096) == -1 && cb_ramp(0, 15, 4, 0, 0, 0, e, 8) == -1, "cb_ramp: bad pen, cap");
}

static void t_join(void)
{
    static const unsigned char bar[2] = {1, 4};
    static const ULONG rgb[2] = {0xff0000, 0x00ff00};
    LONG an, bn, n, i;
    an = cb_band(10, 13, bar, rgb, 2, 0, e, 4096);
    bn = cb_ramp(0, 40, 4, 0x000000, 0x0000ff, 0, f, 4096);
    n = cb_join(e, an, f, bn, j, 8192);
    check(n == 41 + 4 && pcpValid(j, n), "cb_join: bar band over the ramp, one entry per key, valid");
    for (i = 0; i < n; i++)
        if (j[i].line >= 10 && j[i].line <= 13 && j[i].reg == 0x188) check(j[i].val == 0x0f0, "cb_join: the band wins its key");
    check(cb_join(e, an, f, bn, j, 10) == -1, "cb_join: too small a cap is refused");
    check(cb_join(e, an, f, 0, j, 8192) == an && cb_join(e, 0, f, bn, j, 8192) == bn, "cb_join: one side empty");
}

static long d2(ULONG a, ULONG b)
{
    long s = 0, x; int k;
    for (k = 0; k < 24; k += 8) { x = (long)(a >> k & 0xff) - (long)(b >> k & 0xff); s += x * x; }
    return s;
}

static void t_pick(void)
{
    static const ULONG stock[4] = {0xaaaaaa, 0x000000, 0xffffff, 0x6688bb};
    static const ULONG want[3] = {0x5080c0, 0x101010, 0x080808}, many[6] = {0, 0, 0, 0, 0, 0}, tie[1] = {0x555555};
    static const ULONG two[2] = {0x555555, 0x555555};
    unsigned char out[6];
    check(cb_pick(want, 3, stock, 4, d2, out) == 3, "cb_pick: three colours, three pens of their own");
    check(out[0] == 3 && out[1] == 1, "cb_pick: nearest stock pen");
    check(out[2] != 1 && out[2] != 3, "cb_pick: a collision takes the next nearest unused pen");
    check(cb_pick(many, 6, stock, 4, d2, out) == 4 && out[4] == 1 && out[5] == 1, "cb_pick: pens run out, share the nearest");
    cb_pick(tie, 1, stock, 2, d2, out);
    check(out[0] == 0, "cb_pick: nearest of 0xaaaaaa / 0x000000 for 0x555555");
    {
        static const ULONG eq[2] = {0x808080, 0x808080};
        cb_pick(two, 2, eq, 2, d2, out);
        check(out[0] == 0 && out[1] == 1, "cb_pick: ties go to the lower pen");
    }
}

int main(void)
{
    t_band(); t_ramp(); t_join(); t_pick();
    if (fails) { printf("[ERROR] test_cband: %d failed\n", fails); return 1; }
    printf("[OK] test_cband\n");
    return 0;
}
