/* ca.h -- copper ANSI colours, the pure part (no vtcon or Amiga types; host tested by tests/test_ca.c): which ANSI
 * colours of a text row get the row's copper pens (ca_assign), the per-row table's scroll (ca_shift) and the
 * piccopper fragment that loads the pens per row (ca_frag). Design: thoughts/spot/copper-ansi-design.md sections 2, 4.
 * The Amiga side (ca_open, ca_geometry, ca_row, ca_scroll, ca_commit, ca_active, ca_close) is phase 2 (ca_amiga.c).
 */
#ifndef CA_H
#define CA_H
#ifndef PCP_HOST
#include <exec/exec.h>   /* the copied piccopper.h takes its Exec types from its includer */
#endif
#include "piccopper.h"

#define CA_MAXK 8   /* the setting "Copper pens per row": 2, 4 or 8 */

/* one text row: pen pen0 + i shows ANSI colour col[i] for i < n; the rest of the k pens show their stock colour */
struct CaRow { unsigned char n; unsigned char col[CA_MAXK]; };

/* rank a row's colours: cnt[c] = the row's weight of colour c (bg cells by area, fg cells by count), exact[c] = 1 when
   the stock pens show c exactly (costs nothing, never gets a copper pen). The k heaviest of the rest, ties to the
   lower index (deterministic), go to out in rank order; returns out->n */
WORD ca_assign(const UWORD *cnt, const unsigned char *exact, WORD ncol, WORD k, struct CaRow *out);

/* the screen scrolled n rows (n > 0: text moved up, n < 0: down): rows[i] takes rows[i + n]; vacated rows get n = 0 */
void ca_shift(struct CaRow *rows, WORD nrows, WORD n);

/* the fragment for rows r0..r1 (row r starts on line line0 + r * rowh): every row loads all k pens from pen0, an
   assigned pen rgb[col] (12 bits), the rest stock[pen]. he > 0xe2: one set at h 0 of the row's first line (whole width).
   Else the pens load at hb and are put back (PCP_REST) at he on every line of the row. lace: h > 0 entries on even
   lines only (piccopper.h: a second wait at a passed column runs late on the field's line pair).
   e holds (r1 - r0 + 1) * rowh * 2 * k entries at most; returns the count, sorted for pcpValid */
LONG ca_frag(const struct CaRow *rows, WORD r0, WORD r1, WORD line0, WORD rowh, UWORD hb, UWORD he, WORD pen0,
             WORD k, const UWORD *rgb, const UWORD *stock, WORD lace, struct PcpEnt *e);
#endif
