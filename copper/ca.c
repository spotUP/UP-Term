/* ca.c -- copper ANSI colours, the pure part (ca.h) */
#include <string.h>
#include "ca.h"

WORD ca_assign(const UWORD *cnt, const unsigned char *exact, WORD ncol, WORD k, struct CaRow *out)
{
    WORD c, i, j;
    if (k > CA_MAXK) k = CA_MAXK;
    out->n = 0;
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

LONG ca_frag(const struct CaRow *rows, WORD r0, WORD r1, WORD line0, WORD rowh, UWORD hb, UWORD he, const unsigned char *pen,
             WORD k, const UWORD *rgb, const UWORD *stock, WORD lace, struct PcpEnt *e)
{
    LONG n = 0;
    WORD r, y, p, ln;
    if (k > CA_MAXK) k = CA_MAXK;
    for (r = r0; r <= r1; r++) {
        const struct CaRow *w = rows + r;
        for (y = 0; y < (he > 0xe2 ? 1 : rowh); y++) {
            ln = (WORD)(line0 + r * rowh + y);
            if (he <= 0xe2 && lace && (ln & 1)) continue;
            for (p = 0; p < k; p++)
                CENT(he > 0xe2 ? 0 : hb, (UWORD)(0x180 + 2 * pen[p]),
                     (UWORD)((p < w->n ? rgb[w->col[p]] : stock[pen[p]]) & 0xfff), 0);
            if (he <= 0xe2)
                for (p = 0; p < k; p++) CENT(he, (UWORD)(0x180 + 2 * pen[p]), 0, PCP_REST);
        }
    }
    return n;
}
#undef CENT

WORD ca_pick(ca_take_fn take, void *u, WORD n, WORD k, unsigned char *out)
{
    WORD got = 0, p;
    unsigned char t;
    if (k > CA_MAXK) k = CA_MAXK;
    for (p = (WORD)(n - 1); p > 0 && got < k; p--)
        if (take(u, p) >= 0) out[got++] = (unsigned char)p;
    for (p = 0; p < got / 2; p++) { t = out[p]; out[p] = out[got - 1 - p]; out[got - 1 - p] = t; }   /* ascending: ca_frag's registers per line */
    return got;
}
