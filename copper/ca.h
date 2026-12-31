/* ca.h -- copper ANSI colours, the pure part (no vtcon or Amiga types; host tested by tests/test_ca.c): which ANSI
 * colours of a text row get the row's copper pens (ca_assign), the per-row table's scroll (ca_shift) and the
 * piccopper fragment that loads the pens per row (ca_frag). Design: thoughts/spot/copper-ansi-design.md sections 2, 4.
 * The Amiga side (ca_open, ca_geometry, ca_row, ca_scroll, ca_active, ca_close) is phase 2 (ca_amiga.c).
 */
#ifndef CA_H
#define CA_H
#include "piccopper.h"

#define CA_MAXK 8   /* the setting "Copper pens" (copper-pens): 2, 4 or 8 */

/* one text row: copper pen pen[i] shows ANSI colour col[i] for i < n; the rest of the k pens show their stock colour.
   load: the i's in the order the row's columns first show their colours (ca_frag loads those pens in that order, the
   ones it does not name after them; ca_assign sets all 0: ascending) */
struct CaRow { unsigned char n; unsigned char col[CA_MAXK]; unsigned char load[CA_MAXK]; };

/* rank a row's colours: cnt[c] = the row's weight of colour c (bg cells by area, fg cells by count), exact[c] = 1 when
   the stock pens show c exactly (costs nothing, never gets a copper pen). The k heaviest of the rest, ties to the
   lower index (deterministic), go to out in rank order; returns out->n */
WORD ca_assign(const UWORD *cnt, const unsigned char *exact, WORD ncol, WORD k, struct CaRow *out);

/* the screen scrolled n rows (n > 0: text moved up, n < 0: down): rows[i] takes rows[i + n]; vacated rows get n = 0 */
void ca_shift(struct CaRow *rows, WORD nrows, WORD n);

/* the fragment for rows r0..r1 (row r starts on line line0 + r * rowh): every row loads all k pens pen[0..k-1], an
   assigned pen rgb[col] (12 bits), the rest stock[pen]. Held pens (bit i of held: pen[i] obtained exclusive, ca_pick)
   and every pen when he > 0xe2: set at h 0, no put-back (nothing else draws with them). A held pen's bit in held: once
   on the row's first line with PCP_HOLD, and a plain set on the last line of row r1 ends the hold. With lace, and for
   the rest: on every line of the row (the merge gives a register back to stock at h 0 of the next line, so a set
   without PCP_HOLD on the first line only left lines 1.. grey).
   Borrowed pens load at hb and are put back (PCP_REST) at he on every line of the row: on AGA a put-back of a 24-bit
   stock colour is 4 MOVEs, and on hires 8 planes a run per held pen spilled into the next line and the loads landed
   20+ columns late (aga256 artefacts 2026-12-06). lace: h > 0 entries on even lines only (piccopper.h: a second wait
   at a passed column runs late on the field's line pair).
   A row's borrowed pens load in CaRow.load's order, one PCP_MOVE apart from hb on.
   A list that would start with a borrowed pen's load gets one put-back before it, for PCP_MARK (ca.c).
   e holds (r1 - r0 + 1) * rowh * 2 * k + 1 entries at most; returns the count, sorted for pcpValid */
/* wrap: the first screen line on beam line 255 (a line no row reaches: none). A borrowed pen's put-back that
   would end past CA_WRAPH there is left out (ca.c) */
#define CA_WRAPH 0xdc
LONG ca_frag(const struct CaRow *rows, WORD r0, WORD r1, WORD line0, WORD rowh, UWORD hb, UWORD he, const unsigned char *pen,
             WORD k, const UWORD *rgb, const UWORD *stock, WORD lace, unsigned held, WORD wrap, struct PcpEnt *e);
/* a row's two copper h (colour clocks, on the copper grid) for text from screen column x to xe (exclusive) in a
   window whose left edge is screen column left (diw, res: pcpRes): *hb where the k loads start, *he where borrowed
   pens go back (past the text). The k MOVEs end by the text's first pixel. They start left of the window only when
   left is 0 (nothing of the screen shows there); further right they never change pens left of the window, and a
   left border narrower than the loads makes them land late (the first text pixels show the pen's previous colour) */
void ca_span(WORD diw, WORD res, WORD left, WORD x, WORD xe, WORD k, UWORD *hb, UWORD *he);
/* a step asked of Intuition and not yet seen to land: asked at LeftEdge from, dx pixels. Both 0: none */
struct CaNudge { WORD from, dx; };
/* how far to move a hires window (its left edge at screen column left, width wide, its text ox further right, on a
   screen sw wide) so that ca_span's first load lands inside it: to the good place nearest to where the user dropped
   it, at most 2 pixels from the drop, right before left, on the screen; 0: it is good, or none is near.
   Asked each time the window has been quiet. MoveWindow is relative and waits while the user drags, so a step asked
   at one place can be added to the next drop: a window that is neither at a->from nor at a->from + a->dx was dropped
   a->dx pixels from where it is now. The same place is not asked twice, so a move Intuition has not made yet, or
   that something undid at once, is not repeated */
WORD ca_nudge(WORD diw, WORD res, WORD left, WORD ox, WORD width, WORD sw, WORD k, struct CaNudge *a);
/* every look, quiet or not: a step seen to land is no longer owed */
void ca_nudge_seen(struct CaNudge *a, WORD left);
/* the window's copper pens (owner 2026-12-06): any free pens, not only a top run. take(u, pen) obtains pen for this
   window alone and answers it, or -1 when another program holds it or the screen's reserve keeps it (pen_rule.h
   vr_reserve_rule on 16 colours or fewer). Pens n-1 down to 1 (pen 0 is every window's background), top first;
   out gets up to k of them in ascending order. 0: none free, copper off (CA_NOPENS) */
typedef long (*ca_take_fn)(void *u, WORD pen);
/* up to k copper pens of n, never pen 0, ascending in out. Free pens first (take obtains them, top first); the rest
   are borrowed from pens other programs hold, where lend allows (lend may be 0). Pens 1..31 only on any depth
   (colour bank 0, the registers ca_frag writes). *held gets bit i for each out[i]
   take obtained: only those go back with ReleasePen */
/* own: bit p set for a pen the window itself draws with (its default paper and ink): never a copper pen, held or
   borrowed, or the row colours would show behind the text and in every default-coloured glyph */
WORD ca_pick(ca_take_fn take, ca_take_fn lend, void *u, WORD n, WORD k, unsigned long own, unsigned char *out,
             unsigned *held);
/* ca_pick's own bit for a pen a ReadPixel returned: bit pen for pens 1..31, else 0 (-1 off the raster, pen 0, bank 1+).
   ca_open folds the pens its window's border shows on the text rows into own (RA-15e: a borrowed pen recolours the
   frame in the copper's lead and put-back span) */
unsigned long ca_pen_bit(long pen);
/* the stock pen (of n, colours stock[] in 12 bits) nearest to rgb12 that is none of the k copper pens cop[], or -1 */
WORD ca_nearest(const UWORD *stock, WORD n, const unsigned char *cop, WORD k, UWORD rgb12);
/* 1 when stock pen pen (of n) shows rgb12 exactly and is none of the k copper pens cop[]: ca_assign's exact[]. A pen
   the renderer holds for a colour may only be the nearest (few_obtain on 16 colours: white for bright yellow) */
WORD ca_exact(const UWORD *stock, WORD n, const unsigned char *cop, WORD k, WORD pen, UWORD rgb12);

/* why copper colours are off: ca_open's refusals (*why), and CA_NOSLOT when other windows use all copper slots */
enum { CA_OK, CA_RTG, CA_DEPTH, CA_NOMOVES, CA_NOMEM, CA_NOWORKER, CA_NOPENS, CA_NOSLOT };
/* a planar screen's refusal, else CA_OK: CA_DEPTH over 8 planes, superhires (shres), HAM or EHB (hamehb);
   CA_NOMOVES where bitplane DMA leaves the copper no cycle mid-line (hires 4+ planes, low resolution 7+) unless
   AGA fetches 4x (fetch4: FMODE bits 1-0 set). 6-8 planes run with copper pens from bank 0 only (ca_pick) */
WORD ca_mode_why(WORD depth, int hires, int shres, int hamehb, int fetch4);
/* the words for a refusal ("" for CA_OK or an unknown value): the [INFO] line, /setup and the Colors page */
const char *ca_why_text(int why);

/* /setup's live readout (RA-15e): v = on, slot, k, held mask, rows lit, the last look's busy bits (CA_B_), the last
   pcpOpen answer, the last pcpSet answer (-2: fragment over the table, never sent), its entry count; pen[k].
   "showing slot 0 pens 12*,13 lit 5 set 2 ents 640" (* a held pen) or "waiting (cover lost) open -1 ..." */
enum { CA_B_MOVED = 1, CA_B_SCREEN = 2, CA_B_FRONT = 4, CA_B_COVER = 8, CA_B_LOST = 16 };
void ca_state_text(char *out, int cap, const WORD *v, const unsigned char *pen);

/* pcpSet's answer to the worker: 1 to send again next pass. PCP_YIELD and PCP_NOMEM install nothing and no other
   path resends, so the window's last change would wait for its next one. At most CA_RETRY tries in a row (about
   2 s of Delay(2) passes); *tries starts over after any other answer or a give-up */
#define CA_RETRY 50
int ca_retry(WORD lset, WORD *tries);

#endif
