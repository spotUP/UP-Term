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

/* ca_open's refusals (*why): the CA_* enum in ca.h, words from ca_why_text */

/* the window's copper colours with k pens per row, or NULL and *why. Refused: RTG or a chunky screen, HAM, EHB,
   super hires, a screen whose fetch leaves no slot for mid-line MOVEs (ca_mode_why: hires 4+ or low resolution 7+
   planes without AGA 4x fetch, finding 3; no line-wide tier, owner V4), or no pen at all: free pens first (obtained, exclusive), then pens other programs hold are borrowed, never pen 0
   and never one of the screen's DrawInfo pens (ca_k gives the count) */
/* own: bit p for each pen the window draws its default paper and ink with (never copper pens, ca_pick) */
ca_win *ca_open(struct Window *w, WORD k, ULONG own, WORD *why);
/* ca_open on a screen the caller opened and whose pens are all its own: k up to every pen but 0, no pen obtained,
   and DrawInfo's and the frame's pens too, so nothing but the text may be drawn on the grid's scan lines */
ca_win *ca_open_own(struct Window *w, WORD k, ULONG own, WORD *why);
/* the worker may move this window 1 or 2 pixels sideways (hires, once it has stood still and before the colours come
   back) where no copper position lies inside its left border (ca_nudge). Off unless asked; never a backdrop or
   borderless window. After ca_open */
void ca_may_move(ca_win *c);
/* read the screen's palette again; returns 1 when a stock colour changed */
WORD ca_recolour(ca_win *c);
/* the text grid: first cell at (ox, oy) in the window, cells cw x ch, cols x rows. Rows past the old count start
   blank; a change re-places the fragment */
void ca_geometry(ca_win *c, WORD ox, WORD oy, WORD cw, WORD ch, WORD cols, WORD rows);
/* the window's k copper pens, ascending, not contiguous */
const UBYTE *ca_pens(const ca_win *c);
WORD ca_k(const ca_win *c);
/* the live state in words for /setup (ca_state_text) */
void ca_state(const ca_win *c, char *out, int cap);
/* pen itself, or when it is one of the copper pens the nearest other stock pen: the grid never draws a stock colour
   with a pen the copper reloads */
WORD ca_spare(const ca_win *c, WORD pen);
/* 1 when stock pen pen shows rgb12 exactly and the copper never reloads it (ca_exact on the window's stock colours) */
WORD ca_shows(const ca_win *c, WORD pen, UWORD rgb12);
/* screen row y's assignment becomes *a with each assigned colour's 12-bit RGB in rgb12[col]: 1 when it changed (the
   row's cells must all be drawn again) */
WORD ca_row(ca_win *c, WORD y, const struct CaRow *a, const UWORD *rgb12);
/* the copper pen colour col has on screen row y, or -1 (stock path) */
WORD ca_pen(const ca_win *c, WORD y, WORD col);
/* the colour each screen pen (the first 32) shows on screen row y right now, 12 bits; y < 0: the stock colours.
   Returns the screen's number of pens */
WORD ca_shown(const ca_win *c, WORD y, UWORD *rgb12);
/* rows top..bottom-1 moved up by n (down when n < 0), as the blit did; the vacated rows go blank */
void ca_scroll(ca_win *c, WORD top, WORD bottom, WORD n);
/* 0 while the quiet rule has the colours off: draw with stock pens */
WORD ca_active(const ca_win *c);
/* 1 when screen row y has colours on copper pens (ca_pen gives a pen there while active): the only rows whose ink
   changes when ca_active changes */
WORD ca_lit(const ca_win *c, WORD y);
/* 1 once after ca_active changed: the caller draws the ca_lit rows again */
WORD ca_flipped(ca_win *c);
/* the colours off and the window's slot given back (waits for the worker) */
void ca_close(ca_win *c);
#endif
