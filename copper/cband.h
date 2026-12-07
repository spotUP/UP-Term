/* cband.h -- copper colour bands, the pure part (no Patina, vtcon or Amiga types; host tested by tests/test_cband.c):
 * piccopper fragments that give screen pens exact 24-bit colours on a run of lines (cb_band: Patina's bar and title
 * bands; cb_ramp: the backdrop ramp), cb_join to make one fragment of two, and cb_pick, the pens the colours go to.
 * Design: thoughts/spot/patina-copper-pens-design.md section 3. Every entry is at h 0 (every chipset has the time),
 * on every line: the merge puts a register back to stock at h 0 of the next line (piccopper.h). LACE: a band covers
 * whole line pairs (y0 down to even, y1 up to odd) and the odd line carries its pair's entries (piccopper.h rule).
 */
#ifndef CBAND_H
#define CBAND_H
#include "piccopper.h"

/* the 24-bit colour rgb (0xRRGGBB) as an h 0 entry for pen on line: val the high nibbles, lo PCP_LO | the low ones */
void cb_ent(struct PcpEnt *e, WORD line, unsigned char pen, ULONG rgb);

/* lines y0..y1, every line: pen[i] shows rgb[i] for i < n. Pens 0..31 (colour bank 0), none twice.
   Returns the entry count (sorted for pcpValid), -1 for a bad pen or when out's cap is too small */
LONG cb_band(WORD y0, WORD y1, const unsigned char *pen, const ULONG *rgb, WORD n, WORD lace, struct PcpEnt *out, LONG cap);

/* lines y0..y1: pen runs from top to bottom (each gun linear), one entry per line. Returns the count or -1 */
LONG cb_ramp(WORD y0, WORD y1, unsigned char pen, ULONG top, ULONG bottom, WORD lace, struct PcpEnt *out, LONG cap);

/* a and b (each sorted for pcpValid) as one sorted fragment; the same (line, h, reg) in both: a wins (bands over the
   ramp). Returns the count or -1 when out's cap is too small */
LONG cb_join(const struct PcpEnt *a, LONG an, const struct PcpEnt *b, LONG bn, struct PcpEnt *out, LONG cap);

/* the distance of two 24-bit colours (Patina passes gt_rgb_dist2's rule); smaller is nearer */
typedef long (*cb_dist_fn)(ULONG a, ULONG b);
/* the pen each colour want[i] (i < n) is drawn with: its nearest stock pen (stock[p], p < pens, at most 32), a pen
   an earlier colour took goes to the next nearest unused one, ties to the lower pen. So with the copper band off
   (quiet rule) each colour still shows near itself. All pens taken: the nearest, shared. Returns how many colours
   got a pen of their own (n when every one did) */
WORD cb_pick(const ULONG *want, WORD n, const ULONG *stock, WORD pens, cb_dist_fn dist, unsigned char *pen_out);

#endif
