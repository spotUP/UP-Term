/* ca_amiga.h -- copper ANSI colours, the Amiga part (method (a), per-row palette): one copper worker process per
 * handler (16 KB stack: pcpOpen/pcpSet call RethinkDisplay) owns the piccopper slots of every console window that
 * has Copper colours on, builds each window's fragment from its per-row table (ca.c) and runs the quiet rule
 * (SuperType follower.c fRun :369-382: off at once on a window move, screen drag, cover or a lost list; back after
 * 3 quiet looks). No vtcon types here (dc-telnet reuse). Design: thoughts/spot/copper-ansi-design.md sections 2, 4.
 * Every call below runs on the window's own task; only the worker touches piccopper.
 */
#ifndef CA_AMIGA_H
#define CA_AMIGA_H
#include <intuition/intuition.h>
#include "ca.h"

typedef struct ca_win ca_win;

/* ca_open's refusals (*why) */
enum { CA_OK, CA_RTG, CA_DEPTH, CA_NOMOVES, CA_NOMEM, CA_NOWORKER, CA_NOPENS };

/* the window's copper colours with k pens per row, or NULL and *why. Refused: RTG or a chunky screen, more than
   5 planes, super hires, a screen whose fetch leaves no slot for mid-line MOVEs (OCS/ECS hires 4 planes, finding 3;
   no line-wide tier, owner V4), or no free pen to obtain (any free pens, not only the top ones). Fewer than k pens when another program holds some
   (ca_k gives the count) */
ca_win *ca_open(struct Window *w, WORD k, WORD *why);
/* the text grid: first cell at (ox, oy) in the window, cells cw x ch, cols x rows. Rows past the old count start
   blank; a change re-places the fragment */
void ca_geometry(ca_win *c, WORD ox, WORD oy, WORD cw, WORD ch, WORD cols, WORD rows);
/* the window's k copper pens, ascending, not contiguous */
const UBYTE *ca_pens(const ca_win *c);
WORD ca_k(const ca_win *c);
/* screen row y's assignment becomes *a with each assigned colour's 12-bit RGB in rgb12[col]: 1 when it changed (the
   row's cells must all be drawn again) */
WORD ca_row(ca_win *c, WORD y, const struct CaRow *a, const UWORD *rgb12);
/* the copper pen colour col has on screen row y, or -1 (stock path) */
WORD ca_pen(const ca_win *c, WORD y, WORD col);
/* rows top..bottom-1 moved up by n (down when n < 0), as the blit did; the vacated rows go blank */
void ca_scroll(ca_win *c, WORD top, WORD bottom, WORD n);
/* 0 while the quiet rule has the colours off: draw with stock pens */
WORD ca_active(const ca_win *c);
/* 1 once after ca_active changed: the caller draws the window again */
WORD ca_flipped(ca_win *c);
/* the colours off and the window's slot given back (waits for the worker) */
void ca_close(ca_win *c);
#endif
