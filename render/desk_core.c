/* desk_core: see desk_core.h */
#include "desk_core.h"
#include "../handler/be32.h"

#include <string.h>

/* the guard floors, ratio times 100 of gt_contrast; measured over the 23 shipped themes (see test_desk.c). The derivation floors
 * (GT_FLOOR_TEXT, GT_STEP_DARK, GT_FLOOR_SEL) live with the role table in gthemes_core.h. */
#define DK_FLOOR_FILL 150 /* the title text on the fill, and the fill on the ground */

#define PT_DEPTH_MAX 3 /* the planes of a WBPattern tile */

/* ---- byte helpers ---- */

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

static unsigned get16(const unsigned char *p)
{
    return ((unsigned)p[0] << 8) | p[1];
}

/* the IFF header of a prefs file: FORM size PREF PRHD 6 zeros; the chunks follow at DK_HDR */
#define DK_HDR 26L

static unsigned char *iff_header(unsigned char *out, long total)
{
    memset(out, 0, (size_t)DK_HDR);
    memcpy(out, "FORM", 4);
    be32_put(out + 4, (unsigned long)(total - 8));
    memcpy(out + 8, "PREF", 4);
    memcpy(out + 12, "PRHD", 4);
    be32_put(out + 16, 6UL);
    return out + DK_HDR;
}

/* the next chunk at *pos of a prefs file: its id in id, body offset and size; 0 at the end or when malformed */
static int next_chunk(const unsigned char *buf, long len, long *pos, char id[4], long *body, long *size)
{
    long p = *pos, n;
    if (p + 8 > len)
        return 0;
    memcpy(id, buf + p, 4);
    n = (long)be32_get(buf + p + 4);
    if (n < 0 || p + 8 + n > len)
        return 0;
    *body = p + 8;
    *size = n;
    *pos = p + 8 + n + (n & 1);
    return 1;
}

static int is_prefs(const unsigned char *buf, long len)
{
    return len >= DK_HDR && !memcmp(buf, "FORM", 4) && !memcmp(buf + 8, "PREF", 4);
}

/* ---- R1.19: pens ---- */

void desk_pens(unsigned char pens[DK_SLOTS])
{
    /* RL8: every slot names the pen of a role of the table */
    int surface = desk_pen_of_role(GR_SURFACE), text = desk_pen_of_role(GR_TEXT), ground = desk_pen_of_role(GR_BACKGROUND);
    pens[DK_DETAIL] = (unsigned char)surface;
    pens[DK_BLOCK] = (unsigned char)ground;
    pens[DK_TEXT] = (unsigned char)text;
    pens[DK_SHINE] = (unsigned char)text;
    pens[DK_SHADOW] = (unsigned char)ground;
    pens[DK_FILL] = (unsigned char)desk_pen_of_role(GR_ACCENT);
    pens[DK_FILLTEXT] = (unsigned char)surface;
    pens[DK_BACKGROUND] = (unsigned char)surface;
    pens[DK_HIGHLIGHTTEXT] = (unsigned char)text;
    pens[DK_BARDETAIL] = (unsigned char)text;
    pens[DK_BARBLOCK] = (unsigned char)surface;
    pens[DK_BARTRIM] = (unsigned char)ground;
    pens[DK_EXTRA] = (unsigned char)text;
}

void desk_pens_flat(unsigned char pens[DK_SLOTS])
{
    int surface = desk_pen_of_role(GR_SURFACE);
    desk_pens(pens);
    pens[DK_SHINE] = (unsigned char)surface;    /* FLAT-SOLID-FILL: highlight, shadow and the active frame fill all take the surface pen, */
    pens[DK_SHADOW] = (unsigned char)surface;   /* so every window is one solid rectangle and only title and glyph colour show focus */
    pens[DK_BARTRIM] = pens[DK_BARBLOCK]; /* S84-WB-TITLE-PENS: the 1 px line under the screen bar takes the bar fill, flat like the footer bar (owner) */
    pens[DK_EXTRA] = pens[DK_BARBLOCK];  /* FLAT-BAR-CONTOUR: slot 12 is BARCONTOURPEN (OS 3.2): the 1 px line along the top of the screen bar, stock FG = a bright "shine" line; the bar background hides it */
    /* S57-LOCALE-LIST-NO-SELECT: FILLPEN stays the accent and FILLTEXTPEN the surface (desk_pens). ListBrowser and GadTools listviews
     * draw the selected row in them; a surface FILLPEN left the Locale Country list with no selected row. Intuition's active border
     * fill takes FILLPEN too: flat_side_fill_pen repaints the sides in the surface (FLAT-TITLE-ACCENT), the title band stays accent. */
}

/* FLAT-SOLID-FILL: the glyph pens of the flat_state block under the flat map: active glyph bright (foreground), inactive
 * glyph dim (accent, a mid grey: the darker slot is too close to the surface to read), box background = surface pen.
 * None may equal the surface pen the frame now takes (shine == shadow == fill == DK_BG), except back. */
int desk_pen_of_role(int role)
{
    static const unsigned char pen[GR_ROLES] = { DK_DARKER, DK_BG, DK_FG, DK_MUTED, DK_ACCENT, DK_SELECTION, DK_MUTED };
    return role >= 0 && role < GR_ROLES ? pen[role] : DK_BG;
}

void desk_flat_glyph_pens(unsigned char *text, unsigned char *line, unsigned char *back)
{
    *text = (unsigned char)desk_pen_of_role(GR_TEXT);
    *line = (unsigned char)desk_pen_of_role(GR_ACCENT);
    *back = (unsigned char)desk_pen_of_role(GR_SURFACE);
}

unsigned long desk_flat_state_calls;

int desk_icons_state(int on, int outline)
{
    return on ? (outline ? 2 : 1) : 0;
}

void desk_flat_state(int flat, int gadgets, int aa, flat_state *s)
{
    unsigned char t, l, b;
    desk_flat_state_calls++;
    desk_flat_glyph_pens(&t, &l, &b);
    s->enabled = (flat || gadgets) ? 1 : 0;
    s->aa = aa ? 1 : 0;
    s->pen_text = t;
    s->pen_line = l;
    s->pen_back = b;
    s->pen_outline = (unsigned char)desk_pen_of_role(GR_ACCENT);
    s->pen_button = (unsigned char)desk_pen_of_role(GR_SELECTION);       /* FLAT-BUTTON-FILL: the theme lighter_background; flat.c falls back to pen_back on a screen without pen 4 */
    s->pen_ptext = (unsigned char)desk_pen_of_role(GR_SURFACE);               /* dark label on the accent fill of a pressed button */
    s->pen_dimtext = (unsigned char)desk_pen_of_role(GR_MUTED);          /* FLAT-BUTTON-DISABLED-DIM: dim label; pen_dim is patina-flat's own (it obtains it) and is left alone */
}

void desk_flat_inbar(const gtheme *t, flat_state *s)
{
    gt_roles r;
    uc_u32 inbar, sel;
    gt_roles_of(t, &r);
    inbar = desk_inbar_rgb(t);
    sel = gt_elem_rgb(t, GTE_BUTTON_FACE, r.c[GR_SELECTION]);
    s->inbar_rgb[0] = (unsigned char)(inbar >> 16);
    s->inbar_rgb[1] = (unsigned char)(inbar >> 8);
    s->inbar_rgb[2] = (unsigned char)inbar;
    s->sel_rgb[0] = (unsigned char)(sel >> 16);      /* S33-PREFS-SKIN-FAIL: patina-flat obtains the button fill pen from this */
    s->sel_rgb[1] = (unsigned char)(sel >> 8);
    s->sel_rgb[2] = (unsigned char)sel;
}

void desk_flat_look(const gtheme *t, flat_state *s)
{
    uc_u32 k = desk_knob_rgb(t);
    const gt_look *l = t->model ? &t->model->look : 0;
    s->corner_radius = l ? l->corner_radius : 0;
    s->border_width = l ? l->border_width : 0;
    s->knob_shape = l ? l->knob_shape : 0;
    s->knob_min = l ? l->knob_min : 0;
    s->glyph_set = l ? l->glyph_set : 0;
    s->ghost_style = l ? l->ghost_style : 0;
    s->hover = l ? l->hover_on : 0;
    s->knob_rgb[0] = (unsigned char)(k >> 16);
    s->knob_rgb[1] = (unsigned char)(k >> 8);
    s->knob_rgb[2] = (unsigned char)k;
}

/* FLAT-BOOT-THEME-FIELDS: the whole theme-and-prefs mapping of flat_state in one call: desk_flat_state, desk_flat_inbar and
 * desk_flat_look. Patina's desk apply (dk_flat_sync_theme) and patina-flat's own start both use it, so a resident started at
 * boot holds the same selection, inactive-bar and look fields as one that was synced later. */
void desk_flat_full(int flat, int gadgets, int aa, const gtheme *t, flat_state *s)
{
    desk_flat_state(flat, gadgets, aa, s);
    desk_flat_inbar(t, s);                  /* S32-INACTIVE-BAR: the theme `inactive` colour, and sel_rgb */
    desk_flat_look(t, s);                   /* TE-6.1: the version-5 look fields and knob colour */
}

/* TE-2.3: the Window Title Bar Inactive element (S32-INACTIVE-BAR); the group Inactive when the model gives it no ref */
uc_u32 desk_inbar_rgb(const gtheme *t)
{
    gt_roles r;
    gt_roles_of(t, &r);
    return gt_elem_rgb(t, GTE_TITLE_BAR_INACTIVE, r.c[GR_INACTIVE]);
}

/* TE-2.3: the Scroll Knob element; the group Muted Text when the model gives it no ref. desk_flat_look writes it into the
 * version-5 flat_state (knob_rgb). */
uc_u32 desk_knob_rgb(const gtheme *t)
{
    return gt_elem_rgb(t, GTE_SCROLL_KNOB, desk_role(t, DK_MUTED));
}

void desk_pens_for(int flat, unsigned char pens[DK_SLOTS])
{
    if (flat)
        desk_pens_flat(pens);
    else
        desk_pens(pens);
}

void desk_start_file_pens(int flat, int palette_ok, unsigned char pens[DK_SLOTS])
{
    desk_pens_for(flat && palette_ok, pens);
}

void desk_pen_plan_for(int depth, desk_pen_plan *p)
{
    p->button = DK_SELECTION;
    p->backdrop = depth >= PT_DEPTH_MAX ? DK_BACKDROP : desk_pen_fold(DK_DARKER, 1 << (depth > 0 ? depth : 1)); /* FLAT-COLOUR-OVERHAUL: pen 7 is its own backdrop pen; FILENAME-PEN: below 3 planes the shared darker pen (5) is off the screen and folds to DK_BG, the same rule as the 4-colour pen map */
    if (depth >= 6) {
        p->icon_first = 32; p->icon_count = 16; p->icon_slot = 0;
    } else if (depth == 4) {
        p->icon_first = 8; p->icon_count = 4; p->icon_slot = 8;   /* S92E-PENS: 12-15 stay for other clients (DOpus, MagicWB tools); 4-11 is Patina's */
    } else if (depth == 5) {
        p->icon_first = 8; p->icon_count = 8; p->icon_slot = 8;
    } else {
        p->icon_first = 0; p->icon_count = 0; p->icon_slot = 0;
    }
}

int desk_pens_reset(const unsigned short *cur, int ncur, int flat, int depth)
{
    unsigned char want[DK_SLOTS];
    int i, ncolors = depth > 0 ? 1 << depth : 256; /* depth <= 0: unknown, no folding */
    if (!cur || ncur <= 0)
        return 1;
    desk_pens_for(flat, want);
    for (i = 0; i < DK_SLOTS && i < ncur; i++) {
        int pen = desk_pen_fold(want[i], ncolors); /* FILENAME-PEN: the live pens of a 4-colour screen are the folded map */
        /* BLOCKPEN-IGNORED: OS 3.2 keeps BLOCKPEN at 1 whatever palette.prefs holds (rig 8, depth 8: 5, 0, 1, 253 all read back 1), so
         * the slot never says whether the map is in force. On a screen of 4+ planes IPrefs puts pens 4-7 on the last four screen pens
         * (WB-TITLE-GREEN: pen 5 reads back 253, the same rule as the palette entries).
         * S85-RESET-BARTRIM: Palette 40.2 (3.1) USE writes BARTRIMPEN 2 to ENV: whatever its input holds (rig 84: work file 0, ENV: 2), so the
         * flat map's 0 never came live and every 3.1 pick waited the full DK_RESET_SECS before Keep. Patina's maps never differ in that slot
         * alone (flat and stock also differ in SHINE and SHADOW), so it carries no verdict. */
        if (i == DK_BLOCK || i == DK_BARTRIM)
            continue;
        if (depth > 3 && pen >= 4 && pen < 8)
            pen = desk_palette_pen(pen, depth);
        if (cur[i] != (unsigned short)pen)
            return 1;
    }
    return 0;
}

int desk_defer_map(const unsigned short *live, int nlive, int flat, int depth, int foreign)
{
    if (foreign <= 0 || !desk_pens_reset(live, nlive, flat, depth))
        return DESK_DEFER_NONE;
    if (!desk_pens_reset(live, nlive, 0, depth))
        return 0;
    return desk_pens_reset(live, nlive, 1, depth) ? DESK_DEFER_SKIP : 1;
}

int desk_reset_done(const void *before, const void *now, const unsigned short *live, int nlive, int flat, int depth)
{
    if (!now || nlive <= 0) /* the screen is closed for about 200 ms in the middle of the reset (rig 7, 3.2): not done, not "a new screen" */
        return 0;
    return now != before || !desk_pens_reset(live, nlive, flat, depth);
}

int desk_editor_waits_iprefs(const char *editor)
{
    /* S57-START-POINTER-HANG: Palette and Pointer too. The start apply ran SYS:Prefs/Pointer USE straight after the Palette USE,
     * while IPrefs still worked on the palette notification; on 3.2 the Pointer editor then never exited after its ENV: write
     * (rig 134, 2026-11-05), Patina blocked in SystemTags before its port, and at boot the system froze. */
    return editor && (!strcmp(editor, "Workbench") || !strcmp(editor, "WBPattern") || !strcmp(editor, "Palette") ||
                      !strcmp(editor, "Pointer"));
}

int desk_iprefs_idle(int have, int waiting, unsigned long sigwait, unsigned long recvd, unsigned long idle_mask)
{
    if (!have)
        return 1;
    return waiting && idle_mask != 0 && sigwait == idle_mask && (recvd & idle_mask) == 0;
}

/* ---- R1.2: palette.prefs ---- */

#define PAL_BODY 400L
#define PAL_4PENS 16
#define PAL_8PENS 80
#define PAL_COLORS 144

/* an 8-bit channel to the 16-bit of ColorSpec: byte replication, so 0xff is 0xffff */
static unsigned wide(uc_u32 c, int shift)
{
    unsigned b = (unsigned)((c >> shift) & 0xff);
    return (b << 8) | b;
}

/* FILENAME-PEN: the one place the pen maps of a palette.prefs body are written. The 8-colour table keeps the pens as they are; the
 * 4-colour table (pens 0-3 only) folds every pen at or above the colour count to DK_BG, so a role on pen 5 (DK_DARKER) never names a
 * pen the screen does not have. */
int desk_pen_fold(int pen, int ncolors)
{
    return pen >= ncolors ? DK_BG : pen;
}

static void put_pen_tables(unsigned char *body, const unsigned char pens[DK_SLOTS])
{
    int i;
    for (i = 0; i < DK_SLOTS; i++) {
        put16(body + PAL_4PENS + 2 * i, (unsigned)desk_pen_fold(pens[i], 4));
        put16(body + PAL_8PENS + 2 * i, (unsigned)desk_pen_fold(pens[i], 8));
    }
    put16(body + PAL_4PENS + 2 * DK_SLOTS, 0xffff);
    put16(body + PAL_8PENS + 2 * DK_SLOTS, 0xffff);
}

/* the palette.prefs body for ncolors colours (rgb16[i] = 16-bit r, g, b) and the pen map pens */
static long palette_fill(int ncolors, const unsigned char pens[DK_SLOTS], const unsigned short rgb16[][3], unsigned char *out, long cap)
{
    unsigned char *body;
    int i;
    if ((ncolors != 4 && ncolors != 8) || cap < DK_PALETTE_SIZE)
        return 0;
    body = iff_header(out, DK_PALETTE_SIZE);
    memcpy(body, "PALT", 4);
    be32_put(body + 4, (unsigned long)PAL_BODY);
    body += 8;
    memset(body, 0, (size_t)PAL_BODY);
    put_pen_tables(body, pens);
    for (i = 0; i < ncolors; i++) {
        unsigned char *e = body + PAL_COLORS + 8 * i;
        put16(e, (unsigned)i);
        put16(e + 2, rgb16[i][0]);
        put16(e + 4, rgb16[i][1]);
        put16(e + 6, rgb16[i][2]);
    }
    put16(body + PAL_COLORS + 8 * ncolors, 0xffff);
    return DK_PALETTE_SIZE;
}

long desk_palette(const gtheme *t, int ncolors, const unsigned char pens[DK_SLOTS], unsigned char *out, long cap)
{
    unsigned short rgb16[8][3];
    int i;
    if (ncolors != 4 && ncolors != 8)
        return 0;
    for (i = 0; i < ncolors; i++) {
        uc_u32 c = desk_role(t, i);
        rgb16[i][0] = (unsigned short)wide(c, 16);
        rgb16[i][1] = (unsigned short)wide(c, 8);
        rgb16[i][2] = (unsigned short)wide(c, 0);
    }
    return palette_fill(ncolors, pens, (const unsigned short (*)[3])rgb16, out, cap);
}

/* FLAT-PEN5-MAGENTA: the screen pen a palette.prefs ColorSpec entry sets. IPrefs (3.2, rig 11 depth 8, measured) puts entries 0-3 on
 * pens 0-3 and entries 4-7 on the LAST four pens, 2^depth - 8 + entry; at depth 3 that is the entry itself, at depth 2 there is none. */
#define PAL_ENTRIES 8
int desk_palette_pen(int entry, int depth)
{
    int n;
    if (entry < 0 || entry >= PAL_ENTRIES || depth < 1)
        return -1;
    n = 1 << (depth > 8 ? 8 : depth);
    if (entry < 4)
        return entry < n ? entry : -1;
    return n >= PAL_ENTRIES ? n - PAL_ENTRIES + entry : -1;
}

int desk_palette_entry_of(int pen, int depth)
{
    int e;
    for (e = 0; e < PAL_ENTRIES; e++)
        if (desk_palette_pen(e, depth) == pen)
            return e;
    return -1;
}

int desk_live_role_pens(int depth, int out[4])
{
    int p, n = 0, have = 1 << (depth > 8 ? 8 : depth < 1 ? 1 : depth);
    for (p = 0; p < DK_ROLES && p < have; p++)
        if (desk_palette_entry_of(p, depth) < 0 && n < 4)
            out[n++] = p;
    return n;
}

/* FLAT-LIVEBASE-SAVED: the colour a live role pen has when the user's palette rules. A pen some entry reaches takes the saved
 * palette.prefs colour (desk_palette_rgb, the per-depth map); a pen none reaches (4-7 deeper than 3) is never in the file, it keeps the
 * graphics.library default (measured rig 11, OS 3.2: 0000ff ff00ff 00ffff ffffff). Never a snapshot of the live screen: an open menu
 * holds those pens with its own colours. */
uc_u32 desk_live_baseline(const unsigned char *saved, long savedlen, int pen, int depth)
{
    static const uc_u32 stock[4] = {0x0000FFUL, 0xFF00FFUL, 0x00FFFFUL, 0xFFFFFFUL};
    long c = saved ? desk_palette_rgb(saved, savedlen, pen, depth) : -1;
    if (c >= 0)
        return (uc_u32)c;
    return pen >= 4 && pen < 8 ? stock[pen - 4] : 0;
}

uc_u32 desk_pen_colour(const gtheme *t, int pen, int flat_backdrop)
{
    /* TE-2.2: Desktop Backdrop, Requester Background and Button Face override their pen when the model gives them a ref */
    if (pen == desk_backdrop_pen())
        return gt_elem_rgb(t, GTE_DESKTOP_BACKDROP, flat_backdrop ? gt_darker(t) : t->muted); /* flat: the dark tone, whether flat or the desktop-theme part writes the tile */
    if (pen == DK_BG)
        return gt_elem_rgb(t, GTE_REQUESTER_BACKGROUND, desk_role(t, pen));
    if (pen == DK_SELECTION)
        return gt_elem_rgb(t, GTE_BUTTON_FACE, desk_role(t, pen));
    return desk_role(t, pen);
}

int desk_live_follow(const gtheme *t, int flat, unsigned mask, int depth, int pens[4], uc_u32 rgb[4])
{
    int n, i;
    if (!t || !(flat || ((mask >> DT_PALETTE) & 1)))
        return 0;
    n = desk_live_role_pens(depth, pens);
    for (i = 0; i < n; i++)
        rgb[i] = desk_pen_colour(t, pens[i], flat);
    return n;
}

int desk_live_file_pens(const gtheme *t, int flat, unsigned mask, int depth, int pens[8], uc_u32 rgb[8])
{
    int p, n = 0, have = 1 << (depth > 8 ? 8 : depth < 1 ? 1 : depth);
    if (!t || !(flat || ((mask >> DT_PALETTE) & 1)))
        return 0;
    for (p = 0; p < DK_ROLES && p < have && n < 8; p++)
        if (desk_palette_entry_of(p, depth) >= 0) {
            pens[n] = p;
            rgb[n++] = desk_pen_colour(t, p, flat);
        }
    return n;
}

long desk_palette_live(const unsigned short *rgb4, int nlive, int depth, const unsigned char pens[DK_SLOTS], unsigned char *out, long cap)
{
    unsigned short rgb16[8][3];
    int i, ncolors = desk_palette_pen(4, depth) >= 0 ? 8 : 4;
    if (!rgb4 || nlive <= 0)
        return 0;
    for (i = 0; i < ncolors; i++) {
        int p = desk_palette_pen(i, depth);
        unsigned v = p >= 0 && p < nlive ? rgb4[p] : 0;
        unsigned r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
        rgb16[i][0] = (unsigned short)(r * 0x1111);
        rgb16[i][1] = (unsigned short)(g * 0x1111);
        rgb16[i][2] = (unsigned short)(b * 0x1111);
    }
    return palette_fill(ncolors, pens, (const unsigned short (*)[3])rgb16, out, cap);
}

long desk_palette_pens(const unsigned char *cur, long curlen, const unsigned char pens[DK_SLOTS], unsigned char *out, long cap)
{
    long pos = DK_HDR, body, size;
    char id[4];
    if (!cur || !is_prefs(cur, curlen) || curlen > cap)
        return 0;
    while (next_chunk(cur, curlen, &pos, id, &body, &size))
        if (!memcmp(id, "PALT", 4) && size >= PAL_COLORS) {
            memcpy(out, cur, (size_t)curlen);
            put_pen_tables(out + body, pens);
            return curlen;
        }
    return 0;
}

/* FLAT-PENS-STALE-FILE: 1 when the palette.prefs bytes in cur do not hold exactly the pens in both pen tables (all DK_SLOTS slots), or
 * are not a palette file with a PALT chunk; 0 when a write of pens would change no byte. Compared against the file as it is on disk. */
int desk_palette_pens_stale(const unsigned char *cur, long curlen, const unsigned char pens[DK_SLOTS])
{
    static unsigned char out[DK_PALETTE_SIZE * 4];
    long n = desk_palette_pens(cur, curlen, pens, out, sizeof out);
    return n != curlen || memcmp(cur, out, (size_t)n);
}

/* S56-PALETTE-31-SAFE: one pen list of a PALT body (32 words at off) cut to the DK_PENS_31 pens 3.1 knows, then ffff, the tail zeroed.
 * 0 when the list has no terminator in its 32 words (not a palette we may touch). */
#define PAL_LIST_WORDS 32
/* S57-PAL31-PEN5: the 8-colour list names entries 4-7 the way Palette 40.2 stores them, 0xFEFC + (entry - 4) (entry 5 = 0xFEFD, measured
 * on the editor's own file). IPrefs 40.7 reads a literal 4-7 as that pen number, so a raw pen 5 painted ff00ff magenta at depth 8; the
 * 0xFExx form resolves to the last four pens, where desk_palette puts the entries. Already-stored 0xFExx words pass unchanged. Slot 11
 * (BARTRIM) takes the list's own slot 10 (BARBLOCK) word: Palette 40.2 writes 2 there (rig 87), but IPrefs 40.7 draws the line under the
 * screen bar in it, a light underline on a dark bar (S84-WB-TITLE-PENS, rig 84). Only a 13th word crashes 3.1, not the value of the 12th. */
#define PAL_PEN_C3 0xfefcu /* NDK PEN_C3: entry 4; C2 fefd = entry 5 ... C0 feff = entry 7 */
static void pal_entries_far(unsigned char *body, long off, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        unsigned v = get16(body + off + 2 * i);
        if (v >= 4 && v < PAL_ENTRIES)
            put16(body + off + 2 * i, PAL_PEN_C3 + (v - 4));
    }
}

static int pal_list_31(unsigned char *body, long off)
{
    int n;
    for (n = 0; n < PAL_LIST_WORDS && get16(body + off + 2 * n) != 0xffff; n++)
        ;
    if (n == PAL_LIST_WORDS)
        return 0;
    if (off == PAL_8PENS)
        pal_entries_far(body, off, n < DK_PENS_31 ? n : DK_PENS_31);
    if (n >= DK_PENS_31)
        put16(body + off + 2 * (DK_PENS_31 - 1), get16(body + off + 2 * (DK_PENS_31 - 2))); /* BARTRIM = BARBLOCK: no line under the bar */
    if (n > DK_PENS_31) {
        memset(body + off + 2 * DK_PENS_31, 0, (size_t)(2 * (PAL_LIST_WORDS - DK_PENS_31)));
        put16(body + off + 2 * DK_PENS_31, 0xffff);
    }
    return 1;
}

long desk_palette_31safe(const unsigned char *in, long inlen, unsigned char *out, long cap)
{
    long pos = DK_HDR, body, size;
    char id[4];
    if (!in || !out || !is_prefs(in, inlen) || inlen > cap)
        return 0;
    while (next_chunk(in, inlen, &pos, id, &body, &size))
        if (!memcmp(id, "PALT", 4) && size >= PAL_COLORS) {
            memcpy(out, in, (size_t)inlen);
            return pal_list_31(out + body, PAL_4PENS) && pal_list_31(out + body, PAL_8PENS) ? inlen : 0;
        }
    return 0;
}

int desk_palette_31_fix_plan(int palette_ok, const unsigned char *cur, long curlen, int backup_exists, unsigned char *out, long cap, long *outlen)
{
    long n;
    *outlen = 0;
    if (palette_ok || !cur || curlen <= 0)
        return DK_P31_NONE;
    n = desk_palette_31safe(cur, curlen, out, cap);
    if (n <= 0 || (n == curlen && !memcmp(cur, out, (size_t)n)))
        return DK_P31_NONE;
    *outlen = n;
    return DK_P31_WRITE | (backup_exists ? 0 : DK_P31_BACKUP);
}

int desk_flat_start_refresh(int flat, const unsigned char *cur, long curlen, const unsigned char pens[DK_SLOTS])
{
    return flat && curlen > 0 && desk_palette_pens_stale(cur, curlen, pens);
}

/* FLAT-BACKDROP-SAME-AS-WINDOW: the pen the ROOT tile is drawn in, a dedicated pen of its own. Chosen by measurement: a WBPattern tile has
 * PT_DEPTH_MAX (3) bitplanes, so it can only name pens 0-7. Pens 0-3 are the stock icon pens (pen 1 is DK_MUTED since FILENAME-PEN: the fixed pen of Workbench list-view file names,
 * and the outline of stock icons, which turn muted grey), pen 4 is the flat button fill (DK_SELECTION), and the flat DrawInfo map only ever
 * uses pens 0, 1 and 2. Pen 5 (DK_DARKER) is BLOCKPEN/BARTRIMPEN in the live DrawInfo array since FILENAME-PEN, so the backdrop has pen 7, which is in the tile range and in no DrawInfo slot: recolouring it to the theme dark
 * changes nothing but the backdrop. Never BACKGROUNDPEN: with no pattern the root fills with it, the window interior pen. */
int desk_backdrop_pen_at(int depth)
{
    desk_pen_plan p;
    desk_pen_plan_for(depth, &p); /* L6: the plan is the one source */
    return p.backdrop;
}

/* FLAT-VIS-1: the screen pen the Workbench draws the ROOT tile's backdrop pen in. A 3-plane WBPattern tile names pens 0-7, and
 * Workbench maps them the way IPrefs maps palette.prefs entries (desk_palette_pen): 0-3 as they are, 4-7 to the last four pens
 * 2^depth - 8 + pen. On a Workbench deeper than 3 planes the backdrop (tile pen 7) is screen pen 2^depth-8+7 (255 on 8 planes), the
 * pen palette.prefs entry 7 sets, not pen 7. Below 3 planes the backdrop is the darker pen itself. */
int desk_backdrop_screen_pen(int depth)
{
    int p = desk_palette_pen(desk_backdrop_pen_at(depth), depth);
    return p >= 0 ? p : desk_backdrop_pen_at(depth);
}

int desk_backdrop_pen(void)
{
    return desk_backdrop_pen_at(PT_DEPTH_MAX);
}

/* the ColorSpec of a pen in a palette.prefs (entry desk_palette_entry_of(pen, depth)): its offset in cur, -1 when none */
static long palette_entry(const unsigned char *cur, long curlen, int pen, int depth)
{
    long pos = DK_HDR, body, size, e;
    int want = desk_palette_entry_of(pen, depth);
    char id[4];
    if (want < 0 || !cur || !is_prefs(cur, curlen))
        return -1;
    while (next_chunk(cur, curlen, &pos, id, &body, &size))
        if (!memcmp(id, "PALT", 4) && size >= PAL_COLORS) {
            for (e = body + PAL_COLORS; e + 8 <= body + size && get16(cur + e) != 0xffff; e += 8)
                if (get16(cur + e) == (unsigned)want)
                    return e;
            return -1;
        }
    return -1;
}

static void palette_put_rgb(unsigned char *e, uc_u32 c)
{
    put16(e + 2, wide(c, 16));
    put16(e + 4, wide(c, 8));
    put16(e + 6, wide(c, 0));
}

/* the colour (0xRRGGBB, the high byte of each 16-bit channel) of a pen in a palette.prefs, -1 when it has none */
long desk_palette_rgb(const unsigned char *cur, long curlen, int pen, int depth)
{
    long e = palette_entry(cur, curlen, pen, depth);
    if (e < 0)
        return -1;
    return ((long)cur[e + 2] << 16) | ((long)cur[e + 4] << 8) | (long)cur[e + 6];
}

/* PATINA-EASYREQ-PENS: which file pen (0-3) gives its colour to each live pen 0-3 when the colours go on live (dk_live_palette) and the
 * DrawInfo pens in force are not the ones the file names. 3.1 boots with no ENV:Sys/palette.prefs, so Intuition's default pens hold
 * (TEXT 1, BACKGROUND 0, FILL 3) while the file says TEXT 2: placing by pen number put the muted colour on TEXTPEN (1.06:1, rig 5).
 * The TEXT, BACKGROUND and FILL colours follow the live pens; the other pens take the left-over colours in order. src[i] = file pen
 * for live pen i. Returns 1 when that differs from identity; 0 (src identity) when it matches, or the file, the live pens or depth
 * leave nothing to remap safely. */
int desk_live_pen_src(const unsigned char *pal, long len, int depth, const unsigned short *live, int nlive, int src[4])
{
    static const int slot[3] = { DK_TEXT, DK_BACKGROUND, DK_FILL };
    long pos = DK_HDR, body = -1, size, off;
    int i, j, k, used[4] = { 0, 0, 0, 0 }, set[4] = { 0, 0, 0, 0 }, moved = 0;
    char id[4];
    for (i = 0; i < 4; i++)
        src[i] = i;
    if (!pal || !is_prefs(pal, len) || !live || nlive <= DK_FILL || depth < 2)
        return 0;
    while (body < 0 && next_chunk(pal, len, &pos, id, &body, &size))
        if (memcmp(id, "PALT", 4) || size < PAL_COLORS)
            body = -1;
    if (body < 0)
        return 0;
    off = body + (depth >= 3 ? PAL_8PENS : PAL_4PENS);
    for (j = 0; j <= DK_FILL; j++)
        if (get16(pal + off + 2 * j) == 0xffff)
            return 0; /* list ends before FILL: the file names no pen for a slot */
    for (k = 0; k < 3; k++) {
        unsigned f = get16(pal + off + 2 * slot[k]), l = live[slot[k]];
        if (f > 3 || l > 3 || set[l] || used[f])
            return 0;
        src[l] = (int)f;
        set[l] = used[f] = 1;
    }
    for (i = 0, j = 0; i < 4; i++)
        if (!set[i]) {
            while (used[j])
                j++;
            src[i] = j;
            used[j] = 1;
        }
    for (i = 0; i < 4; i++)
        moved |= src[i] != i;
    return moved;
}

/* S85-FIRST-REDRAW: 1 when every pen the palette.prefs pal sets shows its colour on the live screen (rgb4 = nlive 4-bit 0x0RGB
 * entries, GetRGB4). IPrefs reads a palette notice 1.5-7 s late while it looks idle, so the colours on the screen are the only proof. */
int desk_palette_landed(const unsigned char *pal, long len, const unsigned short *rgb4, int nlive, int depth)
{
    int pen;
    if (!rgb4 || nlive <= 0)
        return 1; /* no screen to read: nothing to wait for */
    for (pen = 0; pen < nlive; pen++) {
        long c = desk_palette_rgb(pal, len, pen, depth);
        if (c >= 0 && rgb4[pen] != (unsigned short)(((c >> 12) & 0xf00) | ((c >> 8) & 0xf0) | ((c >> 4) & 0xf)))
            return 0;
    }
    return 1;
}

/* cur with the colour of one pen replaced; the pen map and the other colours stay. 0 when cur has no such entry or does not fit out. */
long desk_palette_set_rgb(const unsigned char *cur, long curlen, int pen, int depth, uc_u32 c, unsigned char *out, long cap)
{
    long e = palette_entry(cur, curlen, pen, depth);
    if (e < 0 || curlen > cap)
        return 0;
    memcpy(out, cur, (size_t)curlen);
    palette_put_rgb(out + e, c);
    return curlen;
}

long desk_palette_theme(const unsigned char *cur, long curlen, const gtheme *t, int depth, int flat_backdrop, unsigned char *out, long cap)
{
    int p;
    if (palette_entry(cur, curlen, 0, depth) < 0 || curlen > cap)
        return 0;
    memcpy(out, cur, (size_t)curlen);
    for (p = 0; p < DK_ROLES; p++) {
        /* WB-TITLE-GREEN: the role pen goes through the entry that reaches it. On a screen deeper than 3 planes IPrefs resolves the
         * pen map's pen 5 (DK_DARKER: BARTRIMPEN, BLOCKPEN) to screen pen 253, the pen entry 5 sets, so entry 5 holds the dark tone;
         * left at the user's stock colour it drew a green line under the screen title bar. */
        long e = palette_entry(out, curlen, desk_palette_pen(p, depth), depth);
        if (e >= 0)
            palette_put_rgb(out + e, desk_pen_colour(t, p, flat_backdrop));
    }
    /* FLAT-VIS-1: the entry that sets the screen pen the backdrop is drawn in (entry 7 = pen 255 on a deep screen) */
    {
        int bp = desk_backdrop_pen_at(depth), sp = desk_backdrop_screen_pen(depth);
        long e = sp != bp ? palette_entry(out, curlen, sp, depth) : -1;
        if (e >= 0)
            palette_put_rgb(out + e, desk_pen_colour(t, bp, flat_backdrop));
    }
    return curlen;
}

int desk_pens_sync(int flat, const unsigned short *live, int nlive, unsigned char pens[DK_SLOTS], int depth)
{
    desk_pens_for(flat, pens);
    if (!live || nlive <= 0)
        return 0;
    if (flat)
        return desk_pens_reset(live, nlive, 1, depth);
    /* off: undo only what the switch wrote (the live map is the flat one); a system never flat keeps its own pens */
    return !desk_pens_reset(live, nlive, 1, depth);
}

/* ---- R1.3, R1.20: wbpattern.prefs ---- */

#define PT_DEPTH_MAX 3
#define PT_PLANE 32 /* 16 rows of 16 pixels = 2 bytes */
#define PT_DATA (PT_DEPTH_MAX * PT_PLANE)
#define PT_BODY (24 + PT_DATA)
#define PT_CHUNK (8 + PT_BODY)

/* one flat 16x16 pattern into data[PT_DATA]: pen for every pixel */
static void pattern_fill(unsigned char *data, int depth, int pen)
{
    int p, y, x;
    memset(data, 0, PT_DATA);
    for (p = 0; p < depth; p++)
        for (y = 0; y < 16; y++)
            for (x = 0; x < 16; x++) {
                if ((pen >> p) & 1)
                    data[p * PT_PLANE + y * 2 + x / 8] |= (unsigned char)(0x80 >> (x % 8));
            }
}

static void pattern_chunk(unsigned char *at, int which, int depth, const unsigned char *data)
{
    memset(at, 0, PT_CHUNK);
    memcpy(at, "PTRN", 4);
    be32_put(at + 4, (unsigned long)PT_BODY);
    put16(at + 8 + 16, (unsigned)which);
    put16(at + 8 + 18, 1); /* WBPF_PATTERN */
    at[8 + 21] = (unsigned char)depth;
    put16(at + 8 + 22, PT_DATA);
    memcpy(at + 8 + 24, data, PT_DATA);
}

/* the PTRN chunk (from its id) of the file now on disk for which (0 ROOT, 1 DRAWER, 2 SCREEN), its whole length in *clen,
 * or 0. pattern 1: a 16x16 pattern of the size desk_wbpattern writes; pattern 0: a picture (no WBPF_PATTERN, the data is
 * its file name) */
static const unsigned char *prev_chunk(const unsigned char *prev, long prevlen, int which, int pattern, long *clen)
{
    long pos = DK_HDR, body, size;
    char id[4];
    if (!prev || !is_prefs(prev, prevlen))
        return 0;
    while (next_chunk(prev, prevlen, &pos, id, &body, &size))
        if (!memcmp(id, "PTRN", 4) && size >= 24 && get16(prev + body + 16) == (unsigned)which &&
            ((get16(prev + body + 18) & 1) != 0) == pattern && (!pattern || size == PT_BODY)) {
            *clen = 8 + size + (size & 1);
            return prev + body - 8;
        }
    return 0;
}

/* S31-START-APPLY rig 56: the WBPattern editor stores an all-pen-0 chunk with depth 1 where desk_wbpattern writes depth 3 (and 1 for
 * the "none" chunk written with depth 0), so a byte compare planned a backdrop write (and a Workbench reset) on every start. Two files
 * match when the headers match and chunk by chunk: a pattern chunk has the same which/flags and the same pen at every pixel, any
 * other chunk (a picture) the same bytes. */
static int pattern_pen_at(const unsigned char *data, int depth, int x, int y)
{
    int p, pen = 0;
    for (p = 0; p < depth && p < PT_DEPTH_MAX; p++)
        if (data[p * 32 + y * 2 + (x >> 3)] & (0x80 >> (x & 7)))
            pen |= 1 << p;
    return pen;
}

int desk_wbpattern_same(const unsigned char *a, long alen, const unsigned char *b, long blen)
{
    long pa = DK_HDR, pb = DK_HDR, ba, bb, sa, sb;
    char ia[4], ib[4];
    int x, y;
    if (alen != blen || !is_prefs(a, alen) || !is_prefs(b, blen) || memcmp(a, b, (size_t)DK_HDR))
        return 0;
    while (next_chunk(a, alen, &pa, ia, &ba, &sa)) {
        const unsigned char *ca = a + ba - 8, *cb;
        if (!next_chunk(b, blen, &pb, ib, &bb, &sb) || memcmp(ia, ib, 4) || sa != sb)
            return 0;
        cb = b + bb - 8;
        if (memcmp(ia, "PTRN", 4) || sa != PT_BODY || !(get16(ca + 8 + 18) & 1)) {
            if (memcmp(ca, cb, (size_t)(8 + sa)))
                return 0;
            continue;
        }
        if (memcmp(ca, cb, 8 + 20) || memcmp(ca + 8 + 22, cb + 8 + 22, 2))
            return 0;
        for (y = 0; y < 16; y++)
            for (x = 0; x < 16; x++)
                if (pattern_pen_at(ca + 8 + 24, ca[8 + 21], x, y) != pattern_pen_at(cb + 8 + 24, cb[8 + 21], x, y))
                    return 0;
    }
    return !next_chunk(b, blen, &pb, ib, &bb, &sb);
}

/* WALLPAPER-KEPT (user report 2026-11-14, Amiga Forever): a picture the user set (ROOT, DRAWER or SCREEN) is kept byte for
 * byte; the theme's flat tone goes only where the file had a pattern or nothing */
int desk_wbpattern_has_picture(const unsigned char *prev, long prevlen)
{
    long l;
    int w;
    for (w = 0; w < 3; w++)
        if (prev_chunk(prev, prevlen, w, 0, &l))
            return 1;
    return 0;
}

/* Directory Opus "query background desktop" reply: `"<path>" desktop tile ...`. Returns the path length; 0 for "" or a reply with no
 * closed leading quote (the path may hold spaces, so only the quotes delimit it). */
int desk_dopus_picture_parse(const char *reply, char *out, int cap)
{
    const char *q;
    int n;
    if (out && cap > 0)
        out[0] = 0;
    if (!reply || !out || cap < 2 || reply[0] != '"')
        return 0;
    q = strchr(reply + 1, '"');
    if (!q)
        return 0;
    n = (int)(q - reply - 1);
    if (n >= cap)
        return 0;
    memcpy(out, reply + 1, (size_t)n);
    out[n] = 0;
    return n;
}

/* S85-FLAT-ASK: keep 0 = the owner chose "Use theme colour", the pictures count as absent and the flat tone replaces them */
long desk_wbpattern_pick(const gtheme *t, int depth, const unsigned char *prev, long prevlen, int keep_pics,
                         unsigned char *out, long cap)
{
    unsigned char data[PT_DATA], *at;
    const unsigned char *pic[3], *keep;
    long piclen[3], total = DK_HDR, klen;
    int w;
    (void)t;
    for (w = 0; w < 3; w++) {
        pic[w] = keep_pics ? prev_chunk(prev, prevlen, w, 0, &piclen[w]) : 0;
        total += pic[w] ? piclen[w] : PT_CHUNK;
    }
    if (cap < total || cap < DK_WBPATTERN_SIZE)
        return 0;
    if (depth > PT_DEPTH_MAX)
        depth = PT_DEPTH_MAX;
    if (depth < 1)
        depth = 1;
    at = iff_header(out, total);
    for (w = 0; w < 3; w++) {
        if (pic[w]) {
            memcpy(at, pic[w], (size_t)piclen[w]);
            at += piclen[w];
            continue;
        }
        if (w == 0) {
            /* ROOT: one solid darker tone, no dots (dark_background is no pen under OD13) */
            pattern_fill(data, depth, desk_backdrop_pen_at(depth));
            pattern_chunk(at, 0, depth, data);
        } else if (w == 1) {
            /* DRAWER: the panel tone MT_BG, which is pen 0 (OD7) */
            pattern_fill(data, depth, DK_BG);
            pattern_chunk(at, 1, depth, data);
        } else if ((keep = prev_chunk(prev, prevlen, 2, 1, &klen)) != 0) {
            /* SCREEN: the user's own pattern, or the chunk Wbpattern writes for "none" (flags 1, depth 0, 96 zero bytes) */
            memcpy(at, keep, PT_CHUNK);
        } else {
            memset(data, 0, PT_DATA);
            pattern_chunk(at, 2, 0, data);
        }
        at += PT_CHUNK;
    }
    return total;
}

long desk_wbpattern(const gtheme *t, int depth, const unsigned char *prev, long prevlen,
                    unsigned char *out, long cap)
{
    return desk_wbpattern_pick(t, depth, prev, prevlen, 1, out, cap);
}

/* ---- R1.21a: pointer.prefs ---- */

static void rgb_put(unsigned char *p, uc_u32 c)
{
    p[0] = (unsigned char)(c >> 16);
    p[1] = (unsigned char)(c >> 8);
    p[2] = (unsigned char)c;
}

/* RL8 step 4: the flat pointer. Colours 1..3 of every PNTR chunk come from the role table (text fill, surface outline, accent), and a
 * two-plane image loses its third colour (the pixels both planes set, the old shading) to the fill: one fill, one outline, nothing else. */
long desk_pointer(const gtheme *t, unsigned char *buf, long len)
{
    long pos = DK_HDR, body, size, n = 0;
    char id[4];
    gt_roles r;
    if (!is_prefs(buf, len))
        return -1;
    gt_roles_of(t, &r);
    while (next_chunk(buf, len, &pos, id, &body, &size)) {
        unsigned depth, ncol, i;
        uc_u32 col[3];
        if (memcmp(id, "PNTR", 4))
            continue;
        if (size < 32)
            return -1;
        depth = get16(buf + body + 24);
        ncol = (1u << depth) - 1;
        if (depth > 8 || size < 32 + 3L * (long)ncol)
            return -1;
        col[0] = r.c[GR_TEXT];
        col[1] = r.c[GR_SURFACE];
        col[2] = r.c[GR_ACCENT];
        for (i = 0; i < ncol && i < 3; i++)
            rgb_put(buf + body + 32 + 3 * i, col[i]);
        if (depth == 2) {
            long plane = (long)((get16(buf + body + 20) + 15) / 16) * 2 * (long)get16(buf + body + 22), j;
            unsigned char *p0 = buf + body + 32 + 3 * (long)ncol, *p1 = p0 + plane;
            if (plane > 0 && 32 + 3L * (long)ncol + 2 * plane <= size)
                for (j = 0; j < plane; j++)
                    p1[j] &= (unsigned char)~p0[j];
        }
        n++;
    }
    return n;
}

/* ---- R1.22a, R1.4: font.prefs ---- */

#define FP_TYPE 14
#define FP_FRONT 16
#define FP_BACK 17
#define FP_DRAW 18
#define FP_SPECIAL 19
#define FP_NAME 28
#define FP_NAMESIZE 128
#define FP_BODY 156
#define FP_WBFONT 0
#define FP_SCREENFONT 2
#define FP_YSIZE 24

/* the body offset of the WBFONT chunk, -1 when none, -2 when buf is no font.prefs */
static long font_body(const unsigned char *buf, long len, unsigned type)
{
    long pos = DK_HDR, body, size;
    char id[4];
    if (!is_prefs(buf, len))
        return -2;
    while (next_chunk(buf, len, &pos, id, &body, &size))
        if (!memcmp(id, "FONT", 4) && size == FP_BODY && get16(buf + body + FP_TYPE) == type)
            return body;
    return -1;
}

static long wbfont_body(const unsigned char *buf, long len)
{
    return font_body(buf, len, FP_WBFONT);
}

/* text_mode: fp_SpecialDrawMode, 0 plain, 1 outline, 2 shadow in BackPen (prefs/font.h names the byte, no values; the values were measured
 * live, thoughts/shared/research/2026-10-29-patina-p1a-prefs-probe.md line 104, OD10). Anything else is plain. */
long desk_font_pens(unsigned char *buf, long len, int text_mode)
{
    long b = wbfont_body(buf, len);
    if (b == -2)
        return -1;
    if (b < 0)
        return 0;
    buf[b + FP_FRONT] = DK_FG;     /* the label */
    buf[b + FP_BACK] = DK_DARKER;  /* the backdrop */
    buf[b + FP_DRAW] = 0;          /* JAM1 */
    buf[b + FP_SPECIAL] = (unsigned char)(text_mode == DK_ICONTEXT_OUTLINE || text_mode == DK_ICONTEXT_SHADOW ? text_mode : DK_ICONTEXT_PLAIN);
    return 1;
}

/* TE-7-FONT-MAP: one FONT chunk gets the name (and the size when the model gives one). 1 changed, 0 untouched, -2 no prefs */
static int font_chunk_set(unsigned char *buf, long len, unsigned type, const char *name, int size, desk_font_exists_fn exists, void *ctx)
{
    long b = font_body(buf, len, type);
    size_t n = strlen(name);
    if (b == -2)
        return -2;
    if (b < 0 || n == 0 || n >= FP_NAMESIZE || !exists || !exists(ctx, name))
        return 0;
    memset(buf + b + FP_NAME, 0, FP_NAMESIZE);
    memcpy(buf + b + FP_NAME, name, n);
    if (size > 0) {
        buf[b + FP_YSIZE] = (unsigned char)(size >> 8);
        buf[b + FP_YSIZE + 1] = (unsigned char)size;
    }
    return 1;
}

/* The WBFONT chunk follows the icon font and the SCREENFONT chunk the screen font of the theme model (gt_look_font), the v1 font= key
 * names the icon font of a theme without a model. Returns 1 when the file changed, 0 when nothing did, -1 when buf is no font.prefs. */
long desk_font_name(const gtheme *t, unsigned char *buf, long len, desk_font_exists_fn exists, void *ctx)
{
    char name[GT_NAME];
    int size, r, changed = 0;
    if (gt_look_font(t, GT_FONT_ICON, name, (int)sizeof name, &size)) {
        r = font_chunk_set(buf, len, FP_WBFONT, name, size, exists, ctx);
        if (r == -2)
            return -1;
        changed |= r;
    } else if (!is_prefs(buf, len))
        return -1;
    if (gt_look_font(t, GT_FONT_SCREEN, name, (int)sizeof name, &size))
        changed |= font_chunk_set(buf, len, FP_SCREENFONT, name, size, exists, ctx) == 1;
    return changed;
}

/* ---- R1.6: contrast guard ---- */

static int refuse(char *why, int cap, const char *msg)
{
    size_t n = strlen(msg);
    if (cap > 0) {
        if (n >= (size_t)cap)
            n = (size_t)cap - 1;
        memcpy(why, msg, n);
        why[n] = 0;
    }
    return 1;
}

int desk_check(const gtheme *t, char *why, int cap)
{
    uc_u32 darker = gt_darker(t);
    int black = gt_luma(t->bg) == 0;
    if (gt_contrast(t->fg, t->bg) < GT_FLOOR_TEXT)
        return refuse(why, cap, "The text colour is too close to the background.");
    if (gt_contrast(t->bg, t->accent) < DK_FLOOR_FILL)
        return refuse(why, cap, "The title bar text is too close to the title bar colour.");
    if (gt_contrast(t->fg, darker) < GT_FLOOR_TEXT)
        return refuse(why, cap, "The icon labels are too close to the backdrop.");
    if (!black && gt_contrast(darker, t->bg) < GT_STEP_DARK)
        return refuse(why, cap, "The backdrop is too close to the window colour.");
    if (cap > 0)
        why[0] = 0;
    return 0;
}

int desk_plan(unsigned mask, const gtheme *t, char *why, int cap)
{
    if (!mask)
        return 0;
    if (desk_check(t, why, cap))
        return -1;
    return (int)mask;
}

/* R1.22a base: the font.prefs of a machine that has none (a fresh Workbench writes it only on the first Font save):
 * three FONT chunks (WBFONT, SYSFONT, SCREENFONT), topaz.font 8, pens 1/0, JAM2, the layout of the probe note */
long desk_font_default(unsigned char *out, long cap)
{
    long n = 518;
    int k;
    if (cap < n)
        return 0;
    memset(out, 0, (size_t)n);
    memcpy(out, "FORM", 4);
    out[7] = 0xfe, out[6] = 0x01;
    memcpy(out + 8, "PREFPRHD", 8);
    out[19] = 6;
    for (k = 0; k < 3; k++) {
        unsigned char *c = out + 26 + k * 164;
        memcpy(c, "FONT", 4);
        c[7] = 156;
        c[8 + 15] = (unsigned char)k;
        c[8 + 16] = 1;
        c[8 + 18] = 1;
        c[8 + 25] = 8;
        c[8 + 27] = 1;
        memcpy(c + 8 + 28, "topaz.font", 11);
    }
    return n;
}

/* ---- FLAT-P1-2: icontrol.prefs ---- */

#define IC_FLAGS 20L   /* ic_Flags (ULONG) in the ICTL body */
#define IC_VERSION 28L /* ic_Version (UWORD), ic_VersionMagic (UWORD) at 30 */
#define IC_GEOM 34L    /* ic_GUIGeometry[4] */
#define IC_VERSIONED 0x80000000UL /* ICB_VERSIONED */

void desk_geometry_bar(int thin, int bar_height, unsigned char geometry[4])
{
    desk_geometry(thin, geometry);
    if (bar_height > 0) {
        int d = bar_height - DK_STOCK_BORDERTOP;
        geometry[1] = (unsigned char)(signed char)(d < -128 ? -128 : d > 127 ? 127 : d);
    }
}

void desk_geometry(int thin, unsigned char geometry[4])
{
    memset(geometry, 0, 4);
    if (thin)
        geometry[1] = 0xFF;
}

long desk_icontrol(const unsigned char *cur, long curlen, const unsigned char geometry[4], unsigned char *out, long cap)
{
    long pos = DK_HDR, o = 0, n, body, size, ictl_at = -1;
    char id[4];
    unsigned char *ic;
    if (cur && curlen > 0 && !is_prefs(cur, curlen))
        return 0;
    if (!cur || curlen <= 0) {
        if (cap < DK_HDR + 8 + DK_ICTL_SIZE)
            return 0;
        iff_header(out, DK_HDR + 8 + DK_ICTL_SIZE);
        memcpy(out + DK_HDR, "ICTL", 4);
        be32_put(out + DK_HDR + 4, (unsigned long)DK_ICTL_SIZE);
        memset(out + DK_HDR + 8, 0, (size_t)DK_ICTL_SIZE);
        n = DK_HDR + 8 + DK_ICTL_SIZE;
    } else {
        /* copy the file, the ICTL chunk grown to the versioned size; every other chunk goes through unchanged */
        long end = curlen;
        if (cap < curlen + DK_ICTL_SIZE)
            return 0;
        memcpy(out, cur, (size_t)DK_HDR);
        o = DK_HDR;
        while (next_chunk(cur, end, &pos, id, &body, &size)) {
            long start = body - 8, chunk_end = body + size + (size & 1);
            if (chunk_end > end)
                chunk_end = end;
            if (!memcmp(id, "ICTL", 4) && ictl_at < 0) {
                long grown = size < DK_ICTL_SIZE ? DK_ICTL_SIZE : size;
                memcpy(out + o, "ICTL", 4);
                be32_put(out + o + 4, (unsigned long)grown);
                memset(out + o + 8, 0, (size_t)(grown + (grown & 1)));
                memcpy(out + o + 8, cur + body, (size_t)size);
                ictl_at = o + 8;
                o += 8 + grown + (grown & 1);
            } else {
                memcpy(out + o, cur + start, (size_t)(chunk_end - start));
                o += chunk_end - start;
            }
        }
        if (ictl_at < 0) {
            memcpy(out + o, "ICTL", 4);
            be32_put(out + o + 4, (unsigned long)DK_ICTL_SIZE);
            memset(out + o + 8, 0, (size_t)DK_ICTL_SIZE);
            ictl_at = o + 8;
            o += 8 + DK_ICTL_SIZE;
        }
        be32_put(out + 4, (unsigned long)(o - 8));
        n = o;
    }
    if (ictl_at < 0)
        ictl_at = DK_HDR + 8;
    ic = out + ictl_at;
    be32_put(ic + IC_FLAGS, be32_get(ic + IC_FLAGS) | IC_VERSIONED);
    put16(ic + IC_VERSION, 2);
    put16(ic + IC_VERSION + 2, 0);
    memcpy(ic + IC_GEOM, geometry, 4);
    return n;
}

/* 1 when cur is an icontrol.prefs with an ICTL chunk; geom gets its GUI geometry bytes */
static int icontrol_geometry(const unsigned char *cur, long len, unsigned char geom[4])
{
    long pos = DK_HDR, body, size;
    char id[4];
    if (!cur || len <= 0 || !is_prefs(cur, len))
        return 0;
    while (next_chunk(cur, len, &pos, id, &body, &size))
        if (!memcmp(id, "ICTL", 4) && size >= IC_GEOM + 4 && body + IC_GEOM + 4 <= len)
        {
            memcpy(geom, cur + body + IC_GEOM, 4);
            return 1;
        }
    return 0;
}

/* Invariant: the live file is our thin write exactly when it is byte for byte what the writer desk_icontrol makes from the saved pre-thin file
 * (snap) with the live file's own geometry bytes, and it is not the saved file itself. The geometry bytes alone cannot say it: a thin write with
 * a stock-height bar has all-zero geometry, and a user's own file may carry non-zero geometry. */
int desk_icontrol_is_ours(const unsigned char *cur, long curlen, const unsigned char *snap, long snaplen)
{
    static unsigned char tmp[8192 + 64];
    unsigned char geom[4];
    long n;
    if (!snap || snaplen <= 0 || !cur || curlen <= 0 || !icontrol_geometry(cur, curlen, geom))
        return 0;
    if (snaplen + 4 * DK_ICTL_SIZE > (long)sizeof tmp)
        return 0;
    n = desk_icontrol(snap, snaplen, geom, tmp, sizeof tmp);
    return n == curlen && !memcmp(tmp, cur, (size_t)n) && !(curlen == snaplen && !memcmp(cur, snap, (size_t)curlen));
}

int desk_icontrol_decide(int thin, int bar_height, const unsigned char *cur, long curlen, const unsigned char *snap, long snaplen, int *snapshot)
{
    unsigned char have[4] = { 0, 0, 0, 0 }, want[4];
    int have_snap = snaplen >= 0;
    icontrol_geometry(cur, curlen, have);
    *snapshot = 0;
    if (thin) {
        desk_geometry_bar(1, bar_height, want);
        if (!memcmp(have, want, 4))
            return DK_IC_NONE; /* the wanted geometry is there already (also stock, when the bar height equals the stock BorderTop): no second Workbench reset */
        *snapshot = !have_snap; /* a saved pre-thin file is never overwritten by a later apply; a changed bar height rewrites without a new snapshot */
        return DK_IC_WRITE;
    }
    return desk_icontrol_is_ours(cur, curlen, snap, snaplen) ? DK_IC_RESTORE : DK_IC_NONE;
}


/* ---- AM-ICON-NOBORDER: the Workbench icon border (Prefs/Workbench "Border Size", WBNC chunk, struct WorkbenchPrefs.wbp_Borderless) ---- */
#define WBNC_BORDERLESS 20L /* 3 ULONG + struct Rectangle (4 WORD) = 20, then BOOL (a WORD, NDK 3.2 exec/types.h:167) */
#define WBNC_MIN 22L
#define WBNC_GAUGE 38L      /* WorkbenchExtendedPrefs after the 30-byte WorkbenchPrefs: IconMemoryType ULONG 30, LockPens 34, DisableTitleBar 36, DisableVolumeGauge 38 */
#define WBNC_GAUGE_MIN 40L
#define WBNC_STOCK_BODY 50L

static long wbnc_find(const unsigned char *cur, long curlen, long *size)
{
    long pos = DK_HDR, body;
    char id[4];
    if (!cur || curlen <= 0 || !is_prefs(cur, curlen))
        return -1;
    while (next_chunk(cur, curlen, &pos, id, &body, size))
        if (!memcmp(id, "WBNC", 4))
            return *size >= WBNC_MIN ? body : -1;
    return -1;
}

int desk_wbborder_value(const unsigned char *cur, long curlen)
{
    long size, body = wbnc_find(cur, curlen, &size);
    return body < 0 ? -1 : (int)(get16(cur + body + WBNC_BORDERLESS) != 0);
}

/* The 3.2 Prefs/Workbench editor's own file for stock settings, measured on a fresh 3.2 rig: Use with nothing changed writes ENV:Sys/Workbench.prefs,
 * 84 bytes (the stock install has no such file). Body: stack 4096, restart 3 s, precision 16, emboss rect -3 -3 3 3, border word, name length 25,
 * NewIcons, colour icons, then the V45/V47 extension words. */
static const unsigned char wbnc_stock[WBNC_STOCK_BODY] = {
    0, 0, 0x10, 0, 0, 0, 0, 3, 0, 0, 0, 0x10, 0xff, 0xfd, 0xff, 0xfd, 0, 3, 0, 3, 0, 0, 0, 0, 0, 0x19, 0, 1, 0, 1,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x32, 0, 0, 0, 0, 0, 0, 0, 0   /* TitleUpdateDelay 50 ms is the word at 40 (measured file, rig 12) */
};

static long wbnc_stock_file(int borderless, unsigned char *out, long cap)
{
    unsigned char *body;
    long total = DK_HDR + 8 + WBNC_STOCK_BODY;
    if (cap < total)
        return 0;
    body = iff_header(out, total);
    memcpy(body, "WBNC", 4);
    be32_put(body + 4, (unsigned long)WBNC_STOCK_BODY);
    memcpy(body + 8, wbnc_stock, WBNC_STOCK_BODY);
    put16(body + 8 + WBNC_BORDERLESS, borderless != 0);
    return total;
}

long desk_wb_stock(unsigned char *out, long cap)
{
    return wbnc_stock_file(0, out, cap);
}

long desk_wbborder(int flat, const unsigned char *cur, long curlen, int saved, int *save_out, unsigned char *out, long cap)
{
    long size, body = wbnc_find(cur, curlen, &size);
    int now, want;
    *save_out = -1;
    if (saved == DESK_WB_CREATED) {         /* we made the file: off puts the stock border back in the CURRENT file (the user's other tweaks stay) and never deletes it */
        *save_out = -2;
        if (flat || body < 0 || curlen > cap)
            return 0;
        memcpy(out, cur, (size_t)curlen);
        put16(out + body + WBNC_BORDERLESS, 0);
        return curlen;
    }
    if (curlen <= 0) {                      /* no Workbench.prefs: the editor's stock file, border off */
        if (!flat)
            return 0;
        *save_out = DESK_WB_CREATED;
        return wbnc_stock_file(1, out, cap);
    }
    if (body < 0 || curlen > cap)
        return 0;
    now = get16(cur + body + WBNC_BORDERLESS) != 0;
    if (flat) {
        if (now)
            return 0;                       /* already no border: nothing to remember, no second reset */
        *save_out = now;
        want = 1;
    } else {
        if (saved < 0)
            return 0;                       /* we never changed it */
        *save_out = -2;                     /* forget the saved value */
        if (now == saved)
            return 0;
        want = saved;
    }
    memcpy(out, cur, (size_t)curlen);
    out[body + WBNC_BORDERLESS] = 0;
    out[body + WBNC_BORDERLESS + 1] = (unsigned char)want;
    return curlen;
}

/* WB-VOLUME-GAUGE-OFF: wbe_DisableVolumeGauge, the BOOL at body offset 38 of the WBNC chunk (V45 extension, 3.2 Prefs/Workbench "Disable volume gauge") */
static long wbgauge_find(const unsigned char *cur, long curlen)
{
    long size, body = wbnc_find(cur, curlen, &size);
    return body >= 0 && size >= WBNC_GAUGE_MIN && body + WBNC_GAUGE_MIN <= curlen ? body : -1;
}

int desk_wbgauge_value(const unsigned char *cur, long curlen)
{
    long body = wbgauge_find(cur, curlen);
    return body < 0 ? -1 : (int)(get16(cur + body + WBNC_GAUGE) != 0);
}

long desk_wbgauge(int flat, const unsigned char *cur, long curlen, int saved, int *save_out, unsigned char *out, long cap)
{
    long body = wbgauge_find(cur, curlen);
    int now, want;
    *save_out = -1;
    if (body < 0 || curlen > cap)           /* no file, 3.1, or a WBNC chunk without the V45 words: nothing to do */
        return 0;
    now = get16(cur + body + WBNC_GAUGE) != 0;
    if (flat) {
        if (now)
            return 0;                       /* already disabled by the user: nothing to remember or restore */
        *save_out = now;
        want = 1;
    } else {
        if (saved < 0)
            return 0;
        *save_out = -2;
        if (now == saved)
            return 0;
        want = saved;
    }
    memcpy(out, cur, (size_t)curlen);
    out[body + WBNC_GAUGE] = 0;
    out[body + WBNC_GAUGE + 1] = (unsigned char)want;
    return curlen;
}

/* ---- D-TGT, R1.16a ---- */

/* write order: the table order. Files: the ENV: copy is what the OS reads, the ENVARC: copy survives a reboot. */
static const desk_target targets[DT_COUNT] = {
    { "palette", "desktop-palette", { "ENVARC:Sys/palette.prefs", "ENV:Sys/palette.prefs" } },
    { "wbpattern", "desktop-backdrop", { "ENVARC:Sys/wbpattern.prefs", "ENV:Sys/wbpattern.prefs" } },
    { "pointer", "desktop-pointer", { "ENVARC:Sys/pointer.prefs", "ENV:Sys/pointer.prefs" } },
    { "font", "desktop-labels", { "ENVARC:Sys/font.prefs", "ENV:Sys/font.prefs" } },
    { "icontrol", "flat-border-size", { "ENVARC:Sys/icontrol.prefs", "ENV:Sys/icontrol.prefs" } },
};

const desk_target *desk_target_get(int target)
{
    return target >= 0 && target < DT_COUNT ? &targets[target] : 0;
}

int desk_target_by_name(const char *name)
{
    int i;
    for (i = 0; i < DT_COUNT; i++)
        if (!strcmp(name, targets[i].name))
            return i;
    return -1;
}

static int collect(unsigned mask, int reverse, const char **list, int cap)
{
    int n = 0, i, f;
    for (i = 0; i < DT_COUNT; i++) {
        int t = reverse ? DT_COUNT - 1 - i : i;
        if (!(mask & (1u << t)))
            continue;
        for (f = 0; f < 2; f++)
            if (targets[t].files[f] && n < cap)
                list[n++] = targets[t].files[f];
    }
    return n;
}

int desk_snapshot(unsigned mask, const char **list, int cap)
{
    return collect(mask, 0, list, cap);
}

int desk_restore(unsigned mask, const char **list, int cap)
{
    return collect(mask, 1, list, cap);
}

int desk_persist_pairs(unsigned mask, int wbprefs, const char **env, const char **arc, int cap)
{
    int n = 0, t;
    for (t = 0; t < DT_COUNT; t++)
        if (t != DT_ICONTROL && (mask & (1u << t)) && n < cap) {
            arc[n] = targets[t].files[0];
            env[n++] = targets[t].files[1];
        }
    if (wbprefs && n < cap) {
        arc[n] = DESK_WBPREFS_ARC;
        env[n++] = DESK_WBPREFS_ENV;
    }
    return n;
}

unsigned desk_start_persist_mask(unsigned plan, int flat, int pending)
{
    unsigned m = 0;
    if (pending || !plan)
        return 0;
    if (plan & DESK_START_PATTERN)
        m |= 1u << DT_WBPATTERN;
    if ((plan & DESK_START_PALETTE) || flat)
        m |= 1u << DT_PALETTE;
    if (plan & DESK_START_POINTER)
        m |= 1u << DT_POINTER;
    if (plan & DESK_START_FONT)
        m |= 1u << DT_FONT;
    return m;
}

unsigned desk_off_mask(unsigned saved, unsigned desk_mask)
{
    return saved & ~desk_mask & ~(1u << DT_ICONTROL);
}

int desk_env_fix(int want_exists, int got_exists, int equal)
{
    if (!want_exists)
        return got_exists ? DESK_FIX_DELETE : DESK_FIX_NONE;
    return got_exists && equal ? DESK_FIX_NONE : DESK_FIX_COPY;
}

int desk_env_fix_run(const desk_fix_ops *ops, void *ud, int tries)
{
    int a, act;
    for (a = 0;; a++) {
        act = desk_env_fix(ops->want(ud), ops->got(ud), ops->equal(ud));
        if (act == DESK_FIX_NONE)
            return a;
        if (a == tries)
            return -1;
        if (a)
            ops->pause(ud);
        if (act == DESK_FIX_COPY)
            ops->copy(ud);
        else
            ops->del(ud);
    }
}

int desk_copy_name(const char *dir, const char *file, char *out, int cap)
{
    int n = (int)strlen(dir);
    if (n + 1 + (int)strlen(file) + 1 > cap)
        return 0;
    memcpy(out, dir, (size_t)n);
    out[n++] = '/';
    for (; *file; file++)
        out[n++] = (*file == ':' || *file == '/') ? '-' : *file;
    out[n] = 0;
    return 1;
}

int desk_pending_files(unsigned mask, int wbprefs, const char **list, int cap)
{
    int n = desk_snapshot(mask, list, cap);
    if (wbprefs && n < cap)
        list[n++] = DESK_WBPREFS_ENV;
    return n;
}

#define MARKER_HEAD "desk-pending 1\n"

long desk_marker_make(unsigned mask, char *out, long cap)
{
    long n = (long)strlen(MARKER_HEAD);
    int i;
    if (cap < n + 1)
        return 0;
    memcpy(out, MARKER_HEAD, (size_t)n);
    for (i = 0; i < DT_COUNT; i++) {
        long l = (long)strlen(targets[i].name);
        if (!(mask & (1u << i)))
            continue;
        if (n + l + 2 > cap)
            return 0;
        memcpy(out + n, targets[i].name, (size_t)l);
        out[n + l] = '\n';
        n += l + 1;
    }
    out[n] = 0;
    return n;
}

#define REVERT_THEME_HEAD "revert-theme 1\n"

long desk_revert_theme_make(const char *name, char *out, long cap)
{
    long hl = (long)strlen(REVERT_THEME_HEAD), nl;
    if (!name || !name[0] || !out)
        return 0;
    nl = (long)strlen(name);
    if (hl + nl + 1 + 1 > cap)
        return 0;
    memcpy(out, REVERT_THEME_HEAD, (size_t)hl);
    memcpy(out + hl, name, (size_t)nl);
    out[hl + nl] = '\n';
    out[hl + nl + 1] = 0;
    return hl + nl + 1;
}

/* One desk_dos_prev_theme hand-over belongs to exactly one snapshot: it is consumed there, written or not. */
long desk_revert_theme_take(char *held, int pending, char *out, int cap)
{
    char name[96];
    size_t l = held ? strlen(held) : 0;
    if (l >= sizeof name)
        l = sizeof name - 1;
    if (held) {
        memcpy(name, held, l);
        held[0] = 0;                    /* consumed here, whichever way the snapshot goes */
    }
    name[l] = 0;
    if (pending)
        return -1;                      /* FP-1: the first snapshot of an unconfirmed apply stays */
    return name[0] ? desk_revert_theme_make(name, out, cap) : 0;
}

int desk_revert_theme_parse(const char *buf, long len, char *name, int cap)
{
    long hl = (long)strlen(REVERT_THEME_HEAD), nl = 0;
    if (!buf || !name || cap < 1 || len <= hl || memcmp(buf, REVERT_THEME_HEAD, (size_t)hl))
        return 0;
    while (hl + nl < len && buf[hl + nl] != '\n' && buf[hl + nl] != '\r' && buf[hl + nl])
        nl++;
    if (nl < 1 || nl >= cap)
        return 0;
    memcpy(name, buf + hl, (size_t)nl);
    name[nl] = 0;
    return 1;
}

int desk_revert_role_pens(const gtheme *prev, int flat, int palette, int depth, int pens[4], uc_u32 rgb[4])
{
    if (!prev || !(flat || palette))
        return -1;
    return desk_live_follow(prev, flat, (unsigned)palette << DT_PALETTE, depth, pens, rgb);
}

long desk_revert_palette(const gtheme *prev, int flat, int palette, int depth, const unsigned char *base, long baselen,
                         unsigned char *out, long cap)
{
    if (!prev || !palette || !base || baselen <= 0)
        return 0;
    return desk_palette_theme(base, baselen, prev, depth, flat, out, cap);
}

unsigned desk_marker_parse(const char *buf, long len)
{
    long hl = (long)strlen(MARKER_HEAD), pos;
    unsigned mask = 0;
    if (len < hl || memcmp(buf, MARKER_HEAD, (size_t)hl))
        return 0;
    pos = hl;
    while (pos < len) {
        char name[16];
        long n = 0;
        int t;
        while (pos + n < len && buf[pos + n] != '\n' && n < (long)sizeof name - 1) {
            name[n] = buf[pos + n];
            n++;
        }
        name[n] = 0;
        t = desk_target_by_name(name);
        if (t >= 0)
            mask |= 1u << t;
        pos += n;
        while (pos < len && buf[pos] != '\n')
            pos++;
        pos++;
    }
    return mask;
}

int desk_ver_major(const unsigned char *bin, long len)
{
    long i, j;
    for (i = 0; bin && i + 6 < len; i++) {
        if (memcmp(bin + i, "$VER: ", 6))
            continue;
        j = i + 6;
        while (j < len && bin[j] > ' ') /* the program name */
            j++;
        while (j < len && bin[j] == ' ')
            j++;
        if (j < len && bin[j] >= '0' && bin[j] <= '9') {
            int v = 0;
            while (j < len && bin[j] >= '0' && bin[j] <= '9' && v < 10000)
                v = v * 10 + (bin[j++] - '0');
            return v;
        }
    }
    return -1;
}

int desk_pointer_editor_ok(const unsigned char *bin, long len)
{
    return desk_ver_major(bin, len) >= 47;
}

int desk_palette_editor_ok(const unsigned char *bin, long len)
{
    return desk_ver_major(bin, len) >= 47;
}

unsigned desk_gate_mask(unsigned mask, int palette_ok, int *ws_reset)
{
    /* S56-PALETTE-31-SAFE: the palette bit stays on 3.1 too; every palette.prefs written there is 3.1-safe (desk_palette_31safe) */
    /* IControl's ic_GUIGeometry is read on 3.2 only (FLAT-R1: 3.1 accepts the file and changes nothing), so it follows the palette gate; every
     * change reopens the Workbench screen, so the caller closes its windows around it (the same reset as a wbpattern write on 3.1) */
    if (!palette_ok)
        mask &= ~(1u << DT_ICONTROL);
    /* only below 47 does a wbpattern write ask Intuition for a Workbench reset (3.2 measured: a WBPattern USE with a window open posts no requester) */
    *ws_reset = (!palette_ok && (mask & (1u << DT_WBPATTERN)) != 0) || (mask & (1u << DT_ICONTROL)) != 0;
    return mask;
}

/* ---- DESK-PREVIEW-PALETTE: the picker's highlight previews the Workbench colours ---- */

int desk_preview(desk_pv *p, const gtheme *t)
{
    int i;
    if (!p || !p->get || !p->set || p->npens < 1 || p->npens > DK_ROLES)
        return 0;
    if (!t) {                       /* restore */
        if (!p->have)
            return 0;
        for (i = 0; i < p->npens; i++)
            p->set(p->ctx, i, p->saved[i]);
        p->have = 0;
        return 1;
    }
    if (desk_check(t, 0, 0))
        return 0;
    if (!p->have) {
        for (i = 0; i < p->npens; i++)
            p->get(p->ctx, i, &p->saved[i]);
        p->have = 1;
    }
    for (i = 0; i < p->npens; i++)
        p->set(p->ctx, i, desk_role(t, i));
    return 1;
}

void desk_confirm_init(desk_confirm *c)
{
    c->pending = 0;
    c->mask = 0;
    c->deadline = 0;
}

void desk_confirm_begin(desk_confirm *c, long now, unsigned mask)
{
    c->mask = c->pending ? (c->mask | mask) : mask;
    c->pending = 1;
    c->deadline = now + DESK_CONFIRM_SECS;
}

int desk_confirm_tick(desk_confirm *c, long now)
{
    if (!c->pending || now < c->deadline)
        return DC_WAIT;
    c->pending = 0;
    return DC_REVERT_TIMEOUT;
}

int desk_confirm_answer(desk_confirm *c, int keep)
{
    if (!c->pending)
        return DC_WAIT;
    c->pending = 0;
    return keep ? DC_KEEP : DC_REVERT_USER;
}

long desk_confirm_left(const desk_confirm *c, long now)
{
    return c->pending && now < c->deadline ? c->deadline - now : 0;
}

int desk_start_due(int done, int wb_screen_up, int tick_ok, int wb_mode_wait, int wb_ready)
{
    return !done && !wb_mode_wait && ((wb_screen_up && wb_ready) || !tick_ok);
}

int desk_start_hold(int splash_open, long *since, long now)
{
    if (!splash_open)
        return 0;
    if (*since < 0)
        *since = now;
    return now - *since < DESK_START_HOLD_MAX;   /* a splash that never closes does not keep the look off for ever */
}

int desk_wb_ready_state(int wb_version, int answered, int idle_ticks, long elapsed_ticks, long timeout_ticks)
{
    if (wb_version >= DESK_WB_AREXX_VERSION ? answered : idle_ticks >= DESK_WB_IDLE_TICKS)
        return DESK_WBR_READY;
    return elapsed_ticks >= timeout_ticks ? DESK_WBR_TIMEOUT : DESK_WBR_WAIT;
}

int desk_wb_backdrop_invoke(int master_on, int have_port, int root_found, unsigned long root_wflags)
{
    return master_on && have_port && root_found && (root_wflags & BAR_WFLG_WBENCHWINDOW) != 0 && (root_wflags & BAR_WFLG_BACKDROP) == 0;
}

int desk_wb_root_wait(int root_state)
{
    return root_state == DESK_ROOT_NONE;
}

unsigned desk_start_plan(unsigned mask, int flat, int wbok, const unsigned char *wb, long wblen, int saved, int gsaved,
                         const gtheme *th, int depth, const unsigned char *pat, long patlen)
{
    static unsigned char mid[1024], out[1024];
    unsigned plan = 0;
    int keep, gkeep;
    long n, g;
    if (flat && wbok && wblen < (long)sizeof mid) {
        if (wblen < 0)
            wblen = 0;
        n = desk_wbborder(1, wb, wblen, saved, &keep, mid, sizeof mid);
        g = desk_wbgauge(1, n > 0 ? mid : wb, n > 0 ? n : wblen, gsaved, &gkeep, out, sizeof out);
        if (n > 0 || g > 0)
            plan |= DESK_START_WB;
    }
    if ((mask >> DT_WBPATTERN) & 1) {
        n = desk_wbpattern(th, depth, patlen > 0 ? pat : 0, patlen > 0 ? patlen : 0, out, sizeof out);
        if (n > 0 && !desk_wbpattern_same(out, n, pat, patlen))
            plan |= DESK_START_PATTERN;
    }
    return plan;
}

long desk_start_palette(unsigned mask, int flat, const gtheme *th, int depth, const unsigned char *base, long baselen,
                        const unsigned char *cur, long curlen, unsigned char *out, long cap)
{
    long n;
    if (!((mask >> DT_PALETTE) & 1) || !base || baselen <= 0)
        return 0;
    n = desk_palette_theme(base, baselen, th, depth, flat, out, cap);
    if (n <= 0 || (cur && n == curlen && !memcmp(out, cur, (size_t)n)))
        return 0;
    return n;
}

/* S31-START-PARTS: the pointer / font parts of a theme pick, planned at start. Same bytes dk_apply feeds the editor; 0 when the part is
 * off in mask, there is nothing to start from (pointer: no file), the bytes are not a prefs file, or they equal cur (second start). */
long desk_start_prefs(int target, unsigned mask, const gtheme *th, int text_mode, desk_font_exists_fn exists, void *ctx,
                      const unsigned char *cur, long curlen, unsigned char *out, long cap)
{
    long n;
    if (!((mask >> target) & 1))
        return 0;
    if (cur && curlen > 0 && curlen <= cap)
        memcpy(out, cur, (size_t)curlen), n = curlen;
    else if (target == DT_FONT)
        n = desk_font_default(out, cap);
    else
        return 0;
    if (n <= 0)
        return 0;
    if (target == DT_POINTER) {
        if (desk_pointer(th, out, n) <= 0)
            return 0;
    } else if (desk_font_pens(out, n, text_mode) < 0 || desk_font_name(th, out, n, exists, ctx) < 0)
        return 0;
    return (cur && n == curlen && !memcmp(out, cur, (size_t)n)) ? 0 : n;
}

int desk_start_icontrol(unsigned mask, const gtheme *th, const unsigned char *cur, long curlen, const unsigned char *snap, long snaplen, int *snapshot)
{
    return desk_icontrol_decide((mask >> DT_ICONTROL) & 1, gt_look_bar_height(th), cur, curlen, snap, snaplen, snapshot);
}
