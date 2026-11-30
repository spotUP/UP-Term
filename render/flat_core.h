/* patina-flat, the portable core (plan 2026-10-29-patina-flat-ui-patch.md FLAT-C0; OD-F8 separate resident
 * program). The state block that the resident program and Patina share through the public semaphore
 * "Patina.Flat": a versioned MEMF_PUBLIC record. Patina writes the switch and the glyph pens, the program
 * counts every hook call (the sentinel that proves the hook ran) and reports whether it is still chained.
 * No OS calls: tests/test_flat_core.c pins every offset and the refusal of a block of another layout.
 *
 * Every field is a fixed-width integer at its natural alignment, so the layout is the same on the Amiga (vbcc)
 * and on the host, and a reader built from an older header can read version and size first and refuse. */
#ifndef PATINA_FLAT_CORE_H
#define PATINA_FLAT_CORE_H

#include <stddef.h>
#include <stdint.h>

#define FLAT_SEM_NAME "Patina.Flat"
#define FLAT_VERSION 5

typedef struct flat_state {
    uint16_t version;           /*  0 FLAT_VERSION; first, so a reader of another layout can refuse before the rest */
    uint16_t size;              /*  2 sizeof(flat_state) of the writer */
    uint16_t enabled;           /*  4 1 = glyph hook draws flat (written by Patina) */
    uint16_t style;             /*  6 reserved, ignored: glyphs are always solid blocks (FLAT-SOLID-FILL); the slot keeps the offsets */
    uint16_t held;              /*  8 0 = running; else the FLAT_HELD_* reason a kill switch kept it inert (FLAT-C4) */
    uint16_t still_chained;     /* 10 1 = a foreign hook sits on top of ours, so we cannot unload (FLAT-C1) */
    uint32_t calls;             /* 12 hook calls so far: the sentinel */
    uint8_t pen_text;           /* 16 glyph line pen */
    uint8_t pen_line;           /* 17 thin outline pen */
    uint8_t pen_back;           /* 18 background pen */
    uint8_t pen_outline;        /* 19 theme accent pen of the 1 px window outer edge (FLAT-OUTER-EDGE); 0 = none (pen 0 is the background, never an edge) */
    uint8_t pen_button;         /* 20 raised fill of a GadTools button, cycle and scroller arrow (FLAT-BUTTON-FILL): the theme lighter_background (DK_SELECTION); 0 or a pen the screen lacks = pen_back */
    uint8_t pen_ptext;          /* 21 label pen of a pressed button, dark on the accent fill (DK_BG) */
    uint8_t pen_dim;            /* 22 FLAT-BUTTON-DISABLED-DIM: solid fill of a disabled button, a dim tone of pen_button; obtained by patina-flat itself (ObtainBestPen), 0 = none */
    uint8_t pen_dimtext;        /* 23 label pen of a disabled button (DK_MUTED) */
    uint8_t pen_knob;           /* 24 KNOB-PEN: scroller knob fill, the surface moved FLAT_KNOB_PCT (60) percent toward the muted text colour; obtained by patina-flat itself (ObtainBestPen), 0 = none */
    uint8_t pen_inbar;          /* 25 S32-INACTIVE-BAR: bar, gadget boxes, ring, arrows and knob of an inactive window; obtained by patina-flat itself (ObtainBestPen) from inbar_rgb, 0 = none (the muted pen takes over) */
    uint8_t inbar_rgb[3];       /* 26 the colour of pen_inbar (R, G, B) written by Patina from the theme role GR_INACTIVE; all zero = derive it from the screen */
    uint8_t pen_sel;            /* 29 S33-PREFS-SKIN-FAIL: the pen holding the button fill; obtained by patina-flat itself (ObtainBestPen) from sel_rgb, 0 = none (pen_back takes over). pen_button is only the theme role number and is never drawn with */
    uint8_t sel_rgb[3];         /* 30 the colour of pen_sel (R, G, B) written by Patina from the theme role GR_SELECTION; all zero = no held pen */
    uint8_t side;               /* 33 S57-BUTTON-ASPECT-BORDERS: columns of a button's left and right outline lines (flat_side_px of the screen); 0 or 1 = 1 px. Set by patina-flat on its draw copy, never written by Patina */
    uint8_t pad[2];             /* 34 reserved, zero */
    /* TE-6.1 (version 5): the theme look and the colours the editor previews live. All written by Patina from the theme model
     * (desk_flat_look); 0 = the theme does not say, so patina-flat keeps its built-in value. A reader of version 4 refuses this
     * block by its version word (flat_check) before it reads anything else. */
    uint8_t corner_radius;      /* 36 gt_look corner_radius, px */
    uint8_t border_width;       /* 37 gt_look border_width, px */
    uint8_t knob_shape;         /* 38 gt_look knob_shape */
    uint8_t knob_min;           /* 39 gt_look knob_min, px */
    uint8_t glyph_set;          /* 40 gt_look glyph_set */
    uint8_t ghost_style;        /* 41 gt_look ghost_style */
    uint8_t hover;              /* 42 gt_look hover_on */
    uint8_t aa;                 /* 43 ui-antialias: 1 = UI text is drawn smoothed (written by Patina from the prefs key, default on); 0 = hard edges */
    uint8_t knob_rgb[3];        /* 44 the Scroll Knob colour (R, G, B) from the theme element GTE_SCROLL_KNOB; all zero = derive it */
    uint8_t pad6;               /* 47 reserved, zero (keeps the block a multiple of 4 bytes) */
} flat_state;                   /* 48 bytes */

#define FLAT_STATE_SIZE 48

/* flat_check results */
enum { FLAT_OK = 0, FLAT_ERR_VERSION = -1, FLAT_ERR_SIZE = -2 };

/* A fresh block: current version and size, everything else zero (off, not held, not chained). */
void flat_init(flat_state *s);

/* Is the block at p (avail bytes readable) a block of this layout? Reads only version and size, in that order,
 * so a block of another layout is refused before any other field is trusted. Another version is
 * FLAT_ERR_VERSION (checked first); a size field other than FLAT_STATE_SIZE, or fewer than FLAT_STATE_SIZE
 * readable bytes, is FLAT_ERR_SIZE. */
int flat_check(const void *p, size_t avail);

/* The STATUS word: "absent" (no block), "held", "on", "off". */
const char *flat_status_word(const flat_state *s, int found);

/* The whole STATUS line, "flat=<word>" plus " calls=N chained=0|1" for a valid block; a block of another
 * layout reads "flat=absent bad=version|size". Returns the length, 0 when cap < 48. */
int flat_status_line(const void *p, size_t avail, int found, char *out, size_t cap);

/* FLAT-LOOP-BEAT: the main loop's trace, kept in the shared record so a second copy (STATUS) can read it while the running copy's
 * stdout is buffered. beat counts loop passes after Wait; stage is the step the loop is in (a stuck loop names the call that blocks);
 * refuse is the last Ctrl-C refusal and nrefuse how many refusals so far. */
enum {
    FLAT_STG_NONE, FLAT_STG_WAIT, FLAT_STG_PENS_SYNC, FLAT_STG_INSTALL, FLAT_STG_LOCK_WB, FLAT_STG_PENS, FLAT_STG_DRAW_SYNC,
    FLAT_STG_REAP_LIST, FLAT_STG_REAP_ICL, FLAT_STG_MARKER, FLAT_STG_SCAN, FLAT_STG_STATUS, FLAT_STG_UNPATCH, FLAT_STG_TX_REMOVE,
    FLAT_STG_RF_REMOVE, FLAT_STG_HOOK_REMOVE, FLAT_STG_FREE, FLAT_STG_CG_REMOVE, FLAT_STG_COUNT
};
enum { FLAT_REF_NONE, FLAT_REF_DOPUS, FLAT_REF_TEXT, FLAT_REF_RECTFILL, FLAT_REF_HOOK, FLAT_REF_RECORD, FLAT_REF_GADTOOLS, FLAT_REF_COUNT };

/* "loop beat=N stage=<name> refused=<name> refusals=N"; returns the length, 0 when cap < 64. */
int flat_loop_line(unsigned long beat, unsigned stage, unsigned refuse, unsigned long nrefuse, char *out, size_t cap);

/* Can the program unload on Ctrl-C? 1 when nothing is chained on top of it. */
int flat_can_exit(const flat_state *s);

/* ---- FLAT-C1: the sysiclass hook swap, as a pure model -------------------------------------------------------
 * The OS part (flat.c) swaps the h_SubEntry slot of sysiclass's cl_Dispatcher (never h_Entry: one routine serves
 * five classes, research section 10). The model sees only the slot's value (an address as uintptr_t), so a fake
 * Hook in a test drives the same code the program runs. */
typedef struct flat_swap {
    uintptr_t saved;            /* the h_SubEntry we found and must hand back */
    uintptr_t ours;             /* the trampoline we put there */
    int installed;
    int inert;                  /* 1 after a refused remove: the program does nothing more to the hook */
} flat_swap;

/* flat_swap_remove results */
enum { FLAT_REMOVED = 0, FLAT_STILL_CHAINED = 1, FLAT_NOT_INSTALLED = -1 };
/* flat_swap_install results besides FLAT_OK */
enum { FLAT_ERR_DOUBLE = -3, FLAT_ERR_ARG = -4 };

void flat_swap_init(flat_swap *w);

/* Save *slot and put ours there. A second install (while installed, or a slot that already holds ours, or ours == 0
 * or ours == the saved value) is refused and changes nothing. The caller holds Forbid() around it. */
int flat_swap_install(flat_swap *w, uintptr_t *slot, uintptr_t ours);

/* Put the saved value back ONLY when *slot is still ours. Anything else on top (a foreign patcher chained on our
 * trampoline) is FLAT_STILL_CHAINED: *slot is left untouched (our saved value is never written over a foreign one),
 * st->still_chained = 1 and the swap goes inert. FLAT_REMOVED clears still_chained. st may be NULL. */
int flat_swap_remove(flat_swap *w, uintptr_t *slot, flat_state *st);

/* The trampoline: 24 bytes of 68000 code + two longs, position independent.
 *   move.l a0,-(sp) / movea.l cnt(pc),a0 / addq.l #1,(a0) / movea.l (sp)+,a0 / move.l saved(pc),-(sp) / rts
 * It bumps the call counter and tail-jumps to the saved routine with every register and the whole stack as the
 * caller left them (a0..a2 and a6 on 3.2, C stack arguments on 3.1: the same code serves both conventions, so a
 * pass-through needs no per-OS case). Big-endian bytes, as the Amiga reads them. out must hold FLAT_TRAMP_SIZE. */
#define FLAT_TRAMP_SIZE 24
void flat_tramp_build(unsigned char *out, uint32_t counter_addr, uint32_t saved_addr);

/* The calling convention of the saved routine by intuition.library version: 3.1 (40) passes hook / object / message
 * on the C stack, 3.2 (47) in a0 / a2 / a1. FLAT_CONV_STACK below 44, else FLAT_CONV_REG. C2's glyph code picks its
 * entry by this; the C1 trampoline is valid for both. */
enum { FLAT_CONV_STACK = 0, FLAT_CONV_REG = 1 };
int flat_conv(unsigned intuition_version);

/* ---- FLAT-D4: the runtime DOpus flat patch, as a pure model ---------------------------------------------------
 * Plan 2026-10-29-patina-flat-ui-patch.md FLAT-D4 (OD-F9 / OD-F10), research section 14. Only the dopus5.library
 * entries that DOpus calls through the jump table can be patched this way: DrawBox (LVO -696, Library/gui.c:27: toolbar
 * buttons, column header boxes, file-list border) and DrawFieldBox (LVO -702, gui.c:60). The patched slot is the long
 * operand of the entry's JMP abs.l, swapped with the C1 model (flat_swap): same restore-if-ours, same still_chained.
 * A build is patched only when its version, revision and the checksum of the first FLAT_FUNC_BYTES bytes of each
 * routine match the table; any other build is inert and STATUS says why. */
/* FLAT_EL_BEVEL (s66): dopus5's internal static bevel routine (5.104: 0x166d8), no LVO. dopusbuttongclass (Use / Save /
 * Cancel), dopusiclass frame images (types 0 and 1, which checkbox imagery draws through) and the palette class call it
 * with an absolute jsr; it is found at a fixed distance before the DrawBox body (flat_bevel_body) and only body-hooked. */
/* FLAT_EL_RENDERIMAGE (DT-11): RenderImage (LVO -654), LVO swap only. Only the lister toolbar "<<" arrow
 * (flat_dopus_arrow_name) is drawn flat; every other image goes to the saved routine. */
enum { FLAT_EL_DRAWBOX = 0, FLAT_EL_FIELDBOX = 1, FLAT_EL_BEVEL = 2, FLAT_EL_RENDERIMAGE = 3, FLAT_EL_COUNT = 4 };
#define FLAT_LVO_TEXT (-60)         /* graphics.library Text (the pressed-button label patch, FLAT-BUTTON-FILL) */
#define FLAT_LVO_SETRAST (-234)     /* graphics.library SetRast (FLAT-MENU-PANEL: the pull-down panel ground) */
#define FLAT_LVO_DRAW (-246)        /* graphics.library Draw (FLAT-MENU-PANEL: the pull-down panel outline) */
#define FLAT_LVO_BLTBITMAPRASTPORT (-606) /* graphics.library BltBitMapRastPort (FLAT-MENU-PANEL: item images in the panel) */
#define FLAT_LVO_RECTFILL (-306)    /* graphics.library RectFill (the outer-edge patch) */
#define FLAT_LVO_CREATEGADGETA (-30) /* gadtools.library CreateGadgetA (S74-TIME-ROW: the Time preferences top row) */
#define FLAT_LVO_DRAWBOX (-696)
#define FLAT_LVO_FIELDBOX (-702)
#define FLAT_LVO_RENDERIMAGE (-654) /* dopus5.library RenderImage(rp a0, image a1, left d0, top d1, tags a2) */
#define FLAT_FUNC_BYTES 64

typedef struct flat_dopus_build {
    uint16_t version, revision;             /* lib_Version / lib_Revision of dopus5.library */
    uint32_t sum[FLAT_EL_COUNT];            /* flat_sum of the routine's first FLAT_FUNC_BYTES; 0 = not measured yet: never matches */
    uint32_t bevel_off;                     /* DrawBox body - bevel body in this build; 0 = not located: the bevel is never hooked */
} flat_dopus_build;

/* gate reasons */
enum { FLAT_GATE_OK = 0, FLAT_GATE_UNKNOWN = 1, FLAT_GATE_UNMEASURED = 2, FLAT_GATE_SUM = 3 };

/* The built-in table (DOpus 5.104 = library 73.8, sums still to be measured on the rig) and its length. */
const flat_dopus_build *flat_dopus_table(int *n);

/* Sum of the big-endian 32-bit words of len bytes (len a multiple of 4; a trailing remainder is ignored). Never 0:
 * a computed 0 reads as 1, so 0 stays free for "not measured". */
uint32_t flat_sum(const void *p, size_t len);

/* The address a JMP abs.l entry (4E F9 + long) jumps to; 0 when the entry is anything else (already a foreign patch,
 * an unexpected build). */
/* flat_sum over opcode words only: absolute-long operands (relocations) are skipped, so the value is the same at every load address. */
uint32_t flat_sum_reloc(const void *p, size_t len);
uint32_t flat_jmp_target(const unsigned char *entry);

/* ---- 0c FLAT-D4 body hook (thoughts/shared/s66-evidence/0c-dopus-gadget-outline.md) --------------------------------
 * dopus5's own gadget classes call the DrawBox / DrawFieldBox BODIES with an absolute jsr, never through the jump table,
 * so the LVO swap above misses every Environment gadget. The body hook writes JMP abs.l (FLAT_JMP_BYTES) over the
 * body's first instructions; the saved path is a trampoline of the relocated prologue + JMP to body + its length.
 * Only a body whose prologue bytes are exactly the known position-independent ones is hooked; anything else keeps the
 * LVO swap. */
#define FLAT_JMP_BYTES 6
#define FLAT_PRO_MAX 8
#define FLAT_BODY_TRAMP_MAX (FLAT_PRO_MAX + FLAT_JMP_BYTES)

/* The FieldBox body the LVO -702 stub calls. The stub (5.104: 2f0a 2f39 <GfxBase.l> 2f0a 2f09 2f08 4eba <d16>) pushes
 * a2, GfxBase, info, rect, rp and bsr's the stack-convention body at stub + 16 + d16. stub_addr is where stub sits in
 * the Amiga's memory. 0 when the bytes are anything else. */
uint32_t flat_fieldbox_body(const unsigned char *stub, uint32_t stub_addr);

/* Bytes to relocate from the body of element el: 6 for DrawBox (48e7 3012 2408: movem.l, move.l a0,d2), 8 for FieldBox
 * (48e7 2032 41ef 0014: movem.l, lea 20(sp),a0; the trampoline is jumped to, so sp is the same); 0 = unknown body. */
int flat_body_prologue(int el, const unsigned char *body);

/* DT-11: 1 when an Image_Data path (node.ln_Name) names the lister toolbar arrow: its basename (after the last ':' or '/')
 * is "ToolbarArrow.image", any case. NULL or any other name: 0 (the image draws stock). */
int flat_dopus_arrow_name(const char *name);

/* s66: the address of the internal bevel body (FLAT_EL_BEVEL) for this build: drawbox_body - the table's bevel_off.
 * 0 for a build without a measured offset or no DrawBox body. The caller still gates the result by sum and prologue
 * (48e7 3832 41ef 0020: movem.l, lea 32(sp),a0; 8 bytes, relocatable because the trampoline is jumped to). */
uint32_t flat_bevel_body(const flat_dopus_build *tab, int n, unsigned version, unsigned revision, uint32_t drawbox_body);

/* JMP abs.l target into out[0..5]. */
void flat_jmp_build(unsigned char *out, uint32_t target);

/* The trampoline: len prologue bytes + JMP abs.l resume (body + len). Returns its size, 0 for a bad len. out must hold
 * FLAT_BODY_TRAMP_MAX. */
int flat_body_tramp_build(unsigned char *out, const unsigned char *prologue, int len, uint32_t resume);

/* Install the body hook: save the first len bytes into orig, build the trampoline (relocated prologue + JMP body+len) in
 * tramp, then write JMP ours over the body entry. w->saved = tramp (what the replacement calls when it draws nothing).
 * The caller verified the prologue (flat_body_prologue) and holds Forbid; it flushes the instruction cache. */
int flat_body_install(flat_swap *w, unsigned char *body, int len, unsigned char *tramp, unsigned char *orig, uintptr_t ours);

/* Restore orig over the body entry ONLY while it is still our JMP; anything else there (a foreign patch on top) is
 * FLAT_STILL_CHAINED: the body is left alone, st->still_chained = 1, the swap goes inert (as flat_swap_remove). */
int flat_body_remove(flat_swap *w, unsigned char *body, const unsigned char *orig, int len, flat_state *st);

/* Which elements may be patched for this library. Bit (1 << FLAT_EL_*) per element; *reason says why a bit is missing. */
int flat_dopus_gate(const flat_dopus_build *tab, int n, unsigned version, unsigned revision,
                    const uint32_t sums[FLAT_EL_COUNT], int *reason);

/* The flat-draw decision for one call of a patched element. FLAT_DRAW_SKIP: draw nothing (under flat pens the shine
 * half equals the background and the shadow half would remain as a right/bottom L; owner 2026-10-30: draw flat, no
 * shadow L). FLAT_DRAW_STOCK: call the saved routine. Skip only when the switch is on, not held, and the screen pens
 * really are flat; otherwise stock pens keep stock bevels. Flat means SHINEPEN == BACKGROUNDPEN (the flat signal of
 * OD-F4) or, B10 (a) owner 2026-11-07, two different pens that carry the same colour: DOpus clones a screen whose
 * pen numbers differ while the theme gives both one colour. rgb_shine/rgb_back are 0xRRGGBB, or -1 when the colour
 * map is unknown; then only the pen numbers decide. */
enum { FLAT_DRAW_STOCK = 0, FLAT_DRAW_SKIP = 1 };
int flat_dopus_decide(const flat_state *s, int element, int recessed, int pen_shine, int pen_back,
                      long rgb_shine, long rgb_back);

/* DOPUS-BUTTON-NO-RING (owner s70, O5-O7): when flat_dopus_decide said SKIP, does the box keep a pen_line outline (1)
 * or is it a flat button face (0)? A raised Program DrawBox (lister status row, toolbar buttons, header boxes, dual
 * close buttons) is a push button: no ring, as FLAT-BUTTON-NO-RING for flat's own buttons. String fields (FieldBox: lister
 * path field, Environment, requesters) get no ring either (owner reversed the earlier keep-the-border decision for
 * fields on 2026-11-10, s71). Bevel bodies (the Environment's class-drawn buttons, DOPUS-ENV-UNSTYLED, rig 63) and a
 * recessed (pressed) DrawBox keep the ring. */
int flat_dopus_ring(int element, int recessed);
/* DOPUS-DIALOG-BUTTON-FILL (owner s70/s71): is the gadget under a DOpus bevel box a push button? Measured on dopus5 5.104 (rig 68): the
 * dialog buttons are custom gadgets (type & 7 == 5) with Activation RELVERIFY (0001, one build 4001); the check boxes of the List Format
 * window have TOGGLESELECT too (0101); the scroller arrows have Activation 0000. 1 = push button: custom, RELVERIFY set, TOGGLESELECT
 * and IMMEDIATE clear. */
int flat_dopus_push_gadget(unsigned gadget_type, unsigned activation);
/* DOPUS-DIALOG-BUTTON-FILL: is the RectFill x0,y0..x1,y1 the interior fill of the pending push button box bx,by,bw,bh? DOpus fills the
 * box inset by one pixel per side (measured: box 160,71 47x17 -> fill 161,72..205,86); accepted: inside the box, each side inset 0 to 2 px,
 * so a fill narrower than bw - 4 or shorter than bh - 4 (a label strip, a one-line erase) is not the interior. */
int flat_dopus_fill_match(int bx, int by, int bw, int bh, int x0, int y0, int x1, int y1);
/* DOPUS-DIALOG-BUTTON-FILL pending table (s71, agent 43): the push-button boxes a bevel call recorded and the interior fill has not
 * yet claimed, one entry per owner (a task, opaque here). The table never refuses a put and an entry never blocks another owner:
 * a put reuses the owner's entry, else a free one, else replaces the oldest. An owner that never sends the fill (exited, clipped
 * away, window closed) only loses its own entry, to its next put or drop, or to the oldest-first replacement. */
#define FLAT_DPEND_N 4
typedef struct flat_dpend {
    const void *owner;              /* NULL = free */
    const void *surf;
    int x, y, w, h, val;
    unsigned age;                   /* put order, larger = newer */
} flat_dpend;
typedef struct flat_dpend_tab {
    flat_dpend e[FLAT_DPEND_N];
    int n;                          /* live entries: 0 lets the hot path skip the table */
    unsigned clock;
} flat_dpend_tab;
void flat_dpend_put(flat_dpend_tab *t, const void *owner, const void *surf, int x, int y, int w, int h, int val);
/* the owner's entry on surf whose box the RectFill x0,y0..x1,y1 is the interior of (flat_dopus_fill_match): copied to *out, cleared; 1, else 0 */
int flat_dpend_take(flat_dpend_tab *t, const void *owner, const void *surf, int x0, int y0, int x1, int y1, flat_dpend *out);
void flat_dpend_drop(flat_dpend_tab *t, const void *owner);

/* A BOOL register argument of a hooked dopus5.library function (AmigaOS BOOL is a 16-bit WORD): only the low word of the
 * register is defined, the high word is whatever the caller left (DOpus leaves 0x2200 there). Returns the BOOL's value. */
int flat_dopus_recessed(long d0);

/* The pen for a no-ring border: the pen read from the box interior (ReadPixel result, >= 0), or when the read failed
 * (-1: no pixel) the DrawInfo BACKGROUNDPEN, the colour stock draws the frame in when shine == back. Never the accent. */
int flat_dopus_face_pen(long read, int pen_back);

/* OWNER-2026-11-10 INPUT-GROUND: every text input draws no outline and the ground of the held selection pen (GR_SELECTION, the grey
 * of the flat cycle gadget). flat_input_pen: that pen for a screen of this depth, -1 when the screen holds none (depth < 3 or no pen:
 * the input keeps its ground). flat_string_ext: 1 when a gadget is a string gadget whose StringExtend (GFLG_STRINGEXTEND 0x0400 in Flags or GACT_STRINGEXTEND 0x2000 in Activation, see flat_string_has_extend; pens a
 * plain byte pair) may be written. flat_string_frame: 1 when the frame box f (x, y, w, h) is the border of the string gadget box g:
 * every left/right edge within 6 px and every top/bottom edge within 4 (the GadTools bevel is 6 out horizontally, 3 vertically; a group box
 * 10 px out around several inputs is not). */
int flat_input_pen(const flat_state *s, int depth);
/* INPUT-TEXT: the text pen of an input is the screen's DrawInfo TEXTPEN (what GadTools inputs get), not the pen number the app chose:
 * Directory Opus gives its path field StringExtend Pens[0] = 1, the BLOCKPEN slot, which the flat palette holds as 414868, nearly the
 * ground. dri_text_pen for a screen of this depth, -1 when it lies outside the depth (depth < 3 or pen past the colours: keep the app's). */
int flat_input_text_pen(int dri_text_pen, int depth);
int flat_string_has_extend(unsigned flags, unsigned activation);   /* 1 when the StringInfo.Extension is valid */
int flat_string_ext(unsigned gadget_type, unsigned flags, unsigned activation, int has_info, int has_ext, int strg_chain);   /* strg_chain: boopsi gadget (type 5) whose class chain holds strgclass; also accepted */
/* INSTALLER-STRING-FILL: 1 when a fill rect x0,y0..x1,y1 lies inside the box gx,gy,gw,gh of a plain GTYP_STRGADGET with StringInfo
 * (Installer 43.3 builds it by hand: no gadtools, no frameiclass frame). StringExtend is not asked: present or absent, Intuition
 * erases the box in pen 0 and flat_rf_c records it as an input ground box. Boopsi string gadgets keep the strgclass path. */
int flat_plain_string_fill(unsigned gadget_type, int has_info, int gx, int gy, int gw, int gh, int x0, int y0, int x1, int y1);
/* INPUT-GROUND (strgclass dispatcher): 1 when a dispatch of method (FLAT_GM_RENDER only) on a gadget with SpecialInfo, GFLG/GACT_STRINGEXTEND
 * and an Extension may get its ground pens written: pen >= 0 (flat_input_pen said so). The text pens stay untouched. */
#define FLAT_GM_RENDER 1UL
int flat_string_render_write(unsigned long method, int has_info, unsigned flags, unsigned activation, int has_ext, int pen);
int flat_string_frame(int fx, int fy, int fw, int fh, int gx, int gy, int gw, int gh);

/* DOPUS-LOCK-ICONIFY (S2b.3): dopusiclass DIA_Type -> flat glyph id. IM_ICONIFY (6) -> FLAT_W_ICONIFY, IM_LOCK (8) ->
 * FLAT_W_LOCK; every other type (arrows, BBOX, gauge ...) -1 = the class draws it stock. */
int flat_dopus_image_which(int type);

/* FLAT-C8: frameiclass (every GadTools bevel and ridge: buttons, strings, checkboxes, cycles, listviews, DrawBevelBox).
 * The same decision for one method call of the class: SKIP only for IM_DRAW (0x202) and IM_DRAWFRAME (0x206), when the
 * switch is on, not held, and either the screen pens are flat (shine == background) or the screen is one Patina themes
 * (themed: the Workbench or a listed screen; FONT-PREFS-NOT-FLAT, on KS 3.1 the Workbench pen map stays stock because
 * palette.prefs cannot carry it, yet the frame draws from Patina's own screen pens). Any other method (OM_GET, IM_ERASE,
 * IM_HITFRAME, ...) is STOCK. A missing state is STOCK. */
#define FLAT_IM_DRAWFRAME 0x206UL
int flat_frame_decide(const flat_state *s, unsigned long method, int pen_shine, int pen_back, int themed);
/* PALETTE-BUTTONS-BEVELED: the themed argument of flat_frame_decide for a window's screen. listed = the Workbench or a public screen
 * with a slot; private_on = flat-private-screens (every other screen, a private one such as 3.2 Palette Prefs on a 24-bit Workbench,
 * or a new public screen before its first sync, counts too); excluded = a screen-themes exclude rule matches the screen title, which
 * wins over both. 1 = themed. */
int flat_screen_themed(int listed, int private_on, int excluded);
/* STATUS line of the frameiclass hook: "frame=absent" or "frame=hooked calls=N flat=N busy=N nostk=N" (flat = draws skipped; busy / nostk =
 * stock-draw fallbacks of c8_draw_on: semaphore busy / no private stack). */
int flat_frame_status_line(int installed, unsigned long calls, unsigned long flat, unsigned long busy, unsigned long nostk,
                           char *out, size_t cap);

/* STATUS extra line for the DOpus patch: "dopus=absent", "dopus=73.8 inert unknown|unmeasured|sum" or
 * "dopus=73.8 patched=<mask> calls=N flat=N". Appends " sums=<hex>,<hex>" (the measured routine sums, NULL = none) when found. Returns the length, 0 when cap < 96. */
int flat_dopus_status_line(int found, unsigned version, unsigned revision, int reason, int mask, int installed,
                           unsigned long calls, unsigned long flat, const uint32_t sums[FLAT_EL_COUNT], char *out, size_t cap);

/* SYSIA_Which of a system gadget from its GadgetType & GTYP_SYSTYPEMASK (0xF0): WDEPTH 0x40 -> 0, WZOOM 0x60 -> 1,
 * SIZING 0x10 -> 2, CLOSE 0x80 -> 3. -1 for every other type. Used where GetAttr(SYSIA_Which) fails (Kickstart 3.1). */
int flat_which_from_gtype(unsigned gadget_type);

/* FLAT-C7: the SYSIA_Which of a system gadget (window or screen: GTYP_SYSGADGET set) when one of its two render
 * pointers is `image`, else -1. Screen gadgets (Screen->FirstGadget, type 0xc055 for the depth gadget) have no window,
 * so flat.c walks the screen's list with this too. */
int flat_gadget_which(unsigned gadget_type, const void *gadget_render, const void *select_render, const void *image);

/* DOPUS-ARROW-INACTIVE: the border a scroller-arrow gadget sits in, read from the gadget alone (no OM_NEW record needed): 1 right
 * border (a vertical pair), 2 bottom border (a horizontal pair), 0 when it is not one. The gadget must be an app gadget (not
 * GTYP_SYSGADGET) of type GTYP_CUSTOMGADGET (a buttongclass gadget; prop and string gadgets are 3 / 4) whose GadgetRender or
 * SelectRender is `image`, with GACT_RIGHTBORDER (0x10) or GACT_BOTTOMBORDER (0x80) set in Activation. */
int flat_arrow_border(unsigned gadget_type, unsigned activation, const void *gadget_render, const void *select_render, const void *image);
/* The arrow of the gadget in `border` (flat_arrow_border's result): has_other = another such gadget sits in the same border,
 * other_greater = one of them has a greater (effective, RELBOTTOM / RELRIGHT resolved) TopEdge / LeftEdge. Vertical: greater
 * other -> UP else DOWN; horizontal: LEFT else RIGHT. -1 (stock draws) when it has no partner or border is 0. */
int flat_arrow_which(int border, int has_other, int other_greater);

/* DOPUS-ZOOM-HIJACK: DOpus clears GTYP_SYSGADGET and the system type of a lister's zoom gadget (lister_window.c) but leaves its image
 * (sysiclass ZOOMIMAGE). Measured on rig 92: the hijacked gadget keeps no GACT_TOPBORDER (Activation 0x8001), so the title border is
 * read from geometry. Such a gadget is the zoom when: it is no system gadget, `image` is its GadgetRender or SelectRender, its box
 * lies inside the window's top border (top = TopEdge with RELBOTTOM resolved, >= 0, top + height <= border_top), the window has no
 * system GTYP_WZOOM gadget left (has_sys_zoom 0) and has a system GTYP_WDEPTH gadget (has_sys_depth 1). Returns 1 then, else 0. */
int flat_zoom_hijacked(unsigned gadget_type, const void *gadget_render, const void *select_render, const void *image, int top, int height, int border_top, int has_sys_zoom, int has_sys_depth);

/* DOPUS-ARROW-WHICH: Kickstart 3.1 sysiclass has no OM_GET, and an app-made scroller arrow (sysiclass image inside a buttongclass
 * gadget: DOpus listers, MultiView) is no Intuition system gadget, so flat_gadget_which never finds it. flat.c records the
 * SYSIA_Which / SYSIA_Size of every arrow image (LEFT 0x0A .. DOWN 0x0D) at OM_NEW in this fixed table, keyed by the object pointer,
 * and removes the entry at OM_DISPOSE. Any other Which is not recorded. The caller serialises access (Forbid). */
#define FLAT_IMG_RECS 256
typedef struct { const void *obj; unsigned char which; unsigned char size; } flat_img_rec;
/* DOPUS-ZOOM-WHICH: a ZOOMIMAGE (Which 0x01) is recorded too, so an app title-bar zoom gadget resolves to the zoom glyph.
 * 1 recorded (an existing entry for obj is replaced), 0 not an arrow/zoom Which or table full (the image stays ROM-drawn). */
int flat_img_record(flat_img_rec *t, int n, const void *obj, unsigned long which, unsigned long size);
/* PALETTE-SAMPLE-GLYPHS: flat_img_record plus the images Palette 40.2 draws in its example windows with DrawImageState and no
 * gadget behind them (depth, size, close, screen depth, menu check, Amiga key), so the 3.1 sysiclass hook (no OM_GET) knows
 * their Which. Called only for an OM_NEW from the identified Palette hunk: any other program keeps the narrow set. */
int flat_img_record_pal(flat_img_rec *t, int n, const void *obj, unsigned long which, unsigned long size);
/* PALETTE-AMIGAKEY-FLAT: the box and glyph pens of a Palette sample image. 1 when which is one (pens set), else 0 (unchanged). */
int flat_pal_glyph_pens(const flat_state *st, unsigned long which, int *frame, int *text);
/* RESTAURANT-GLYPH-THEME-PENS: Palette highlights a sample menu row like Intuition (COMPLEMENT RectFill, rp->Mask =
 * BARDETAILPEN ^ BARBLOCKPEN). The flat Amiga key is drawn in theme pens, not bar pens, so the XOR leaves non-theme pens.
 * The theme pen for a pixel read back after that fill: box -> pen_text, key -> pen_back (the selected roles of
 * flat_glyph_roles). -1 = not a glyph pixel, leave it. */
int flat_pal_hilite_pen(const flat_state *st, int mask, int read);
void flat_img_forget(flat_img_rec *t, int n, const void *obj);
/* The recorded Which of obj, -1 when none; *size (if non-NULL) gets its SYSIA_Size. */
int flat_img_which(const flat_img_rec *t, int n, const void *obj, unsigned long *size);

/* SYSIA_Which values that draw the glyph of another one (SDEPTHIMAGE 5 -> DEPTHIMAGE 0). */
unsigned long flat_which_alias(unsigned long which);

/* ---- FLAT-C4: kill switches ------------------------------------------------------------------------------------
 * Plan 2026-10-29-patina-flat-ui-patch.md FLAT-C4 (OD-F5, OD-F7). The program starts INERT (no hook swapped, held
 * = the reason, STATUS flat=held why=...) when any switch is set. Priority, first match wins:
 *   1 crash marker ENVARC:Patina/flat-starting present (written before the swap, deleted FLAT_MARKER_SECS later:
 *     a start that crashed the machine leaves it, so the next boot starts inert),
 *   2 both mouse buttons held at boot (OD-F7),
 *   3 VisualPrefs or Birdie running, by task name, or a foreign hook already on the sysiclass slot (OD-F5; P1 pens
 *     still apply because they are not part of this program). */
#define FLAT_MARKER_PATH "ENVARC:Patina/flat-starting"
#define FLAT_MARKER_HEAD "flat-starting "       /* + the start count and a newline: "flat-starting 1\n" */
#define FLAT_MARKER_STRIKES 2                   /* this many early deaths in a row hold the next start inert */
#define FLAT_MARKER_SECS 60

enum { FLAT_HELD_NONE = 0, FLAT_HELD_MARKER = 1, FLAT_HELD_GESTURE = 2, FLAT_HELD_VISUALPREFS = 3,
       FLAT_HELD_BIRDIE = 4, FLAT_HELD_HOOK = 5 };

/* Which foreign patcher a task name belongs to: FLAT_HELD_VISUALPREFS, FLAT_HELD_BIRDIE or FLAT_HELD_NONE.
 * Case-insensitive prefix match ("VisualPrefs", "VisualPrefs Handler", "Birdie", "BirdieD"). */
int flat_other_task(const char *name);

/* A hook entry address already on the sysiclass slot: outside the intuition.library ROM span [lo, hi) is
 * FLAT_HELD_HOOK, inside is FLAT_HELD_NONE. */
int flat_other_hook(unsigned long entry, unsigned long lo, unsigned long hi);

/* The marker's start count from its file text (buf, len bytes, not NUL terminated): "flat-starting N\n" -> N, capped at
 * FLAT_MARKER_STRIKES. Anything else (empty, garbled, N < 1) counts 1: a damaged marker is one strike, not two. */
int flat_marker_parse(const char *buf, unsigned len);

/* The marker text for count (1..FLAT_MARKER_STRIKES) into out (>= 24 bytes); returns its length. */
unsigned flat_marker_format(int count, char *out);

/* The start decision. marker: the start count in the marker file (0 = no file, 1 = one earlier start died before
 * FLAT_MARKER_SECS, FLAT_MARKER_STRIKES = two in a row: held). lmb / rmb: that button is down. other: a FLAT_HELD_* from
 * flat_other_task / flat_other_hook (a task name wins over the hook; the caller passes the first nonzero).
 * Returns FLAT_HELD_NONE (start) or the reason held. */
int flat_start_decide(int marker, int lmb, int rmb, int other);

/* hook_install found no sysiclass: the Workbench screen is not open yet (ipd_lock_wb_screen never opens it). */
enum { FLAT_ERR_NOCLASS = -100 };

/* S32-START-LOOK: patina-flat BOOT runs from S:User-Startup, before LoadWB opens the Workbench screen, so the first
 * hook_install finds no class. 1: retry the install now (not held, not installed, the last try failed only for want
 * of the class); 0: an installed hook, a kill switch or any other failure (a foreign swap, memory) is final. */
int flat_install_due(int held, int installed, int last_rc);

/* DOPUS-LATE-START: patina-flat BOOT runs before Directory Opus opens dopus5.library, and the one scan at start found it
 * absent. 1: scan again now (not held, the last scan found no library, no D4 hook installed); 0: a library that was found
 * (hooked, or refused by the gate: final) or a kill switch. */
int flat_dopus_rescan_due(int held, int dfound, int d4_on);

/* Seconds the marker still has to live: FLAT_MARKER_SECS minus the age (now and written are seconds on any clock,
 * unsigned arithmetic so a wrapped clock still works), 0 when expired. */
unsigned flat_marker_remaining(unsigned long written, unsigned long now);

/* The held reason as one word ("marker", "gesture", "VisualPrefs", "Birdie", "hook"; "" for NONE). */
const char *flat_held_name(unsigned reason);

/* The prefs status text (shows in Patina's settings page): flat_status_word, plus for a held block the cause
 * by name, "held by VisualPrefs" / "held by crash marker" / "held by both mouse buttons" / "held by another
 * hook on the gadget class". Returns the length, 0 when cap is too small (cap >= 40 needed). */
int flat_status_text(const flat_state *s, int found, char *out, size_t cap);

/* ---- FLAT-BUTTON-FILL: the pressed-label arm, as a pure model ------------------------------------------------
 * A pressed filled frame arms {rastport, task, box}; the graphics Text patch recolours the label pen only for a Text
 * call on that rastport, from that task, whose current pen position lies inside the box. Any other frame draw on the
 * rastport, and any Text call on it outside the box, disarms. */
typedef struct flat_tx {
    const void *surf, *task;    /* surf: flat_tx_surface of the frame's rastport */
    int armed, x0, y0, x1, y1;
} flat_tx;

/* The drawing surface a rastport draws on: its layer, else its bitmap. Not the RastPort pointer: on 3.2 intuition draws
 * the pressed frame through one RastPort and the label Text through another RastPort of the same window layer
 * (rig 8 diag 2026-10-31: arms=1, Text on another rastport of the same layer=1, hits=0). */
const void *flat_tx_surface(const void *layer, const void *bitmap);

/* A frame was drawn on surface surf by task: disarm when surf is the armed one; with pressed && fill, arm for box
 * (x0,y0)-(x1,y1). */
/* S56-PRIMARY-ACCENT-FILL: does a frame draw arm the Text patch for its label (pen_ptext, the background colour)? Every filled push button does
 * (primary accent, secondary pen_button, pressed); only the PLAIN role (scroller knob, cycle gadget) keeps its stock label. Pass the result as flat_tx_frame's "pressed". */
int flat_tx_arm(int pressed, int fill, int role);
void flat_tx_frame(flat_tx *t, const void *surf, const void *task, int pressed, int fill, int x0, int y0, int x1, int y1);

/* Does a Text call at pen position (cx, cy) on surface surf from task get the pressed-label pen? 1 yes; a call on the
 * armed surface outside the box disarms (0). Another surface or task: 0, state untouched. */
int flat_tx_text(flat_tx *t, const void *surf, const void *task, int cx, int cy);

/* The pen a patched Text call draws with: pen_ptext when flat is on and not held and flat_tx_text matches, else -1 (stock
 * pen). pen_ptext is DK_BG = pen 0, a real pen: 0 never means "unset" here. */
int flat_tx_pen(const flat_state *s, flat_tx *t, const void *surf, const void *task, int cx, int cy);

/* ---- FLAT-TITLE-ACCENT: a window title drawn by Intuition (one Text call on the border rastport) ---------------------
 * flat_title_decide: 1 and *t filled when the call is a window title under flat (enabled, not held, title string prefix
 * match of str/count against the Window title, pen y inside bar_h = BorderTop). Active: band (0,0)-(w-1,bar_h-1) in
 * pen_outline (band_pen -1 = none: pen_outline unset or not a pen of the depth) and the title text in pen_ptext. Inactive (S32-INACTIVE-BAR): the same
 * with flat_inactive_pen as the band, text pen_ptext on it, flat_dimtext_pen when no inactive pen exists.
 * bg_pen = band_pen when a band is drawn (the title Text call is JAM2: its cell box repaints BgPen, so BgPen must be the band pen
 * for that call or the band is erased behind the glyphs), else -1 (BgPen untouched). Inactive: no band, title text in flat_dimtext_pen (dark_foreground). 0: not a title, stock Text untouched. */
typedef struct flat_title { int band_pen, bx0, by0, bx1, by1, text_pen, bg_pen; } flat_title;
/* flat_frame_pen: the pen of an active window's title band (pen_outline) when flat is on, not held, and pen_outline is a pen of the
 * depth; else -1 (caller uses its stock frame pen). flat_title_decide and the window gadget boxes both take the band from here. */
int flat_frame_pen(const flat_state *s, int depth, int active);
/* S32-INACTIVE-BAR: the pen of everything an inactive window shows in the bar tone: pen_inbar when it is a pen of the depth (16+ colours, 4..8 planes),
 * else the muted text pen (flat_dimtext_ok), else -1 (no inactive look). flat_frame_pen(inactive), the ring, the arrows and the knob take it. */
int flat_inactive_pen(const flat_state *s, int depth);
/* The colour of pen_inbar from the screen's surface and text colours (0xRRGGBB): gt_mix(surface, text, GT_INACTIVE_PCT), the default of GR_INACTIVE. */
unsigned long flat_inbar_colour(unsigned long surface, unsigned long text);
/* FLAT-OUTER-EDGE: the pen of the window's 1 px ring: pen_outline when active (or when there is no inactive pen), else flat_inactive_pen. */
int flat_edge_pen(const flat_state *s, int depth, int active);
/* flat_side_fill_pen: S57-LOCALE-LIST-NO-SELECT. The flat DrawInfo map now keeps FILLPEN = the accent so ListBrowser and GadTools
 * listviews show a selected row. Intuition also fills an active window's left, right and bottom border strips with FILLPEN, and the
 * owner rule FLAT-TITLE-ACCENT keeps those sides dark. For a fill in pen fg == pen_outline that lies wholly in the left, right or
 * bottom border strip (window ww x wh, borders bl/bt/br/bb) and reaches below the title bar, returns pen_back and sets out to the
 * rows of it below the title bar (a full-height strip keeps its title rows in the accent); else -1 (draw as asked). */
int flat_side_fill_pen(const flat_state *s, int fg, int ww, int wh, int bl, int bt, int br, int bb, int x0, int y0, int x1, int y1,
                       int out[4]);
/* flat_inner_edge_fill: FLAT-INNER-BEVEL. Pen for a RectFill on the 1 px inner box Intuition 3.1 bevels inside a bordered window
 * (top row bt-1, left col bl-1, right col ww-br, bottom row wh-bb, longer than half the side): pen_back; -1 for any other fill. */
int flat_inner_edge_fill(const flat_state *s, int ww, int wh, int bl, int bt, int br, int bb, int x0, int y0, int x1, int y1);
/* FLAT-GADGETS-RIG8: the band spans only the title area between the system gadgets (bx0..bx1, from flat_title_span), so it never
 * wipes the close / depth / zoom gadgets Intuition draws once and does not redraw. */
typedef struct flat_gadrect { int x, y, w, h, relright, relwidth, drag; } flat_gadrect;
/* flat_title_span: *x0 / *x1 = the title area of a bar_h high, win_w wide title bar. Gadgets in the title rows (y < bar_h,
 * y + h > 0) other than the drag bar are resolved against win_w (relright adds win_w to x, relwidth to w); one centred in the
 * left half pushes x0 past its right edge, one in the right half pulls x1 before its left edge. No gadgets: 0 .. win_w-1. */
void flat_title_span(const flat_gadrect *g, int n, int win_w, int bar_h, int *x0, int *x1);
/* One gadget of flat_title_span (S62-FLAT-RF-TX-BUDGET: the Text hook keeps no gadget array): *x0 = 0, *x1 = win_w - 1, then this
 * for each gadget in turn gives the same span. */
void flat_title_span_add(const flat_gadrect *g, int win_w, int bar_h, int *x0, int *x1);
/* FLAT-TITLE-GADGETS: 1 when a gadget belongs to the title bar for flat_title_span: a system gadget (gadget_type & 0x8000
 * GTYP_SYSGADGET), a GACT_TOPBORDER (0x0040) gadget (app iconify / lock / snapshot: DOpus, MUI, ReAction), or, with no border
 * flag at all (DOpus's hijacked zoom if Intuition left GACT_TOPBORDER clear), a gadget wholly inside rows 0..bar_h-1 of a window
 * that is not GIMMEZEROZERO (there an inner gadget's TopEdge is inner-relative and would look like a title gadget). */
int flat_title_gadget(unsigned gadget_type, unsigned activation, int gzz, const flat_gadrect *g, int bar_h);
int flat_title_decide(const flat_state *s, int depth, int active, const char *title, int win_w, int bar_h,
                      const char *str, int count, int cp_y, int bx0, int bx1, flat_title *t);

/* ---- FLAT-BUTTON-DISABLED-DIM: the ghost fill of a disabled gadget, as a pure model ---------------------------------
 * Intuition draws a disabled gadget (frame, label), then ghosts it with one pattern RectFill (rp->AreaPtrn set, AreaPtSz != 0)
 * over the gadget box, called from Intuition's ROM. The frame hook records every filled primary button box per surface and task, the Text
 * patch records the label drawn inside it. A pattern fill that lands inside a recorded box is replaced by a solid fill in the
 * dim pen and the label is redrawn in the dim label pen; any other fill is untouched. */
#define FLAT_GH_N 8
typedef struct flat_gbox {
    const void *surf, *task;
    int x0, y0, x1, y1;
    const char *str;            /* the label: pointer, length and pen position of its Text call; str 0 = none seen */
    int count, lx, ly;
} flat_gbox;
typedef struct flat_gh {
    flat_gbox box[FLAT_GH_N];
    int next;
} flat_gh;
/* A filled frame was drawn: pressed or unfilled frames drop a record for the box, a filled
 * primary non-pressed frame records it (a ring of FLAT_GH_N, the same box replaces its record). */
void flat_gh_frame(flat_gh *g, const void *surf, const void *task, int pressed, int fill, int x0, int y0, int x1, int y1);
/* A Text call at pen position (cx, cy): stored as the label of the record whose box holds the position. */
void flat_gh_text(flat_gh *g, const void *surf, const void *task, int cx, int cy, const char *str, int count);
/* The dim fill pen of a button on a screen of this depth: pen_dim when it is a pen of the depth (depth >= 3 and 0 < pen_dim < 1 << depth),
 * else (a screen under 8 colours cannot hold a third tone, or no dim pen) the plain button pen flat_button_pen. */
int flat_dim_pen(const flat_state *s, int depth);
int flat_dimtext_pen(const flat_state *s, int depth);
/* RAA-CORNER-EYE: the disabled button label pen on its dim fill. flat_dimtext_pen, unless that is the muted pen and its colour (muted,
 * 0xRRGGBB) falls below GT_FLOOR_MUTED against the dim fill colour (fill): then pen_text, so the label stays readable (16-colour
 * screens, where the muted pen sits close to the dim fill). */
int flat_dimlabel_pen(const flat_state *s, int depth, unsigned long fill, unsigned long muted);
/* KNOB-PEN: the scroller knob mix. The surface colour moved FLAT_KNOB_PCT percent toward the muted text colour (0xRRGGBB, per channel):
 * vantablack (000000, 7A7A7A) gives 494949 (about 4A4A4A: gt_scale truncates). Shared by patina-flat (screen colours) and the host tests (theme colours). */
#define FLAT_KNOB_PCT 60
unsigned long flat_knob_colour(unsigned long surface, unsigned long muted);
/* The scroller knob pen: pen_knob when it is a pen of the depth and the screen has 16+ colours (depth 4..8: a free pen exists),
 * else pen_dimtext (DK_MUTED; flat_button_pen under 8 colours or when pen_dimtext is 0 or not a pen of the depth). */
int flat_knob_pen(const flat_state *s, int depth);
/* A fill (x0,y0)-(x1,y1) on surface surf by task with area pattern size ptsz: the record it ghosts, or 0 (not enabled, held,
 * no pattern, no record of that surface and task containing the rect). */
/* PALETTE-G17-GHOST (owner 2026-11-25): 1 when a patterned fill x0,y0..x1,y1 (ptsz = rp->AreaPtSz) is the ghost dither over a
 * disabled custom gadget's box gx,gy gw x gh: every edge within 2 px of the box edge, in or out. Any caller (GadTools ghosts its own). */
/* PATINA-REQ-DITHER-16COL (owner 2026-11-30, KS 3.1, 16 colours, no palette.prefs): 1 when a patterned fill is a two-row
 * checker (ptsz = rp->AreaPtSz 1, words p0/p1 complementary 0xAAAA/0x5555), the stock SHINE/BACKGROUND dither the 3.1 system
 * requester lays over its ground. A ghost (0x8888/0x2222) or a dotted line is no checker. */
int flat_checker_fill(int ptsz, unsigned p0, unsigned p1);
int flat_ghost_custom(int ptsz, int custom_disabled, int gx, int gy, int gw, int gh, int x0, int y0, int x1, int y1);
const flat_gbox *flat_gh_match(const flat_state *s, const flat_gh *g, const void *surf, const void *task, int ptsz, int x0, int y0, int x1, int y1);

/* PREFS-NO-OUTLINES (owner 2026-11-11): a frameiclass frame on a flat screen never draws a line in pen_line. An edges-only frame
 * carries no answer for IA_Recessed / IA_FrameType, so only its box and the window's gadget list classify it. flat_gadbox is one
 * gadget of the window (resolved box, kind). flat_frame_class returns the first match of: STRING (borders a string gadget,
 * flat_string_frame: the input ground path), TRACK (borders a prop gadget), CELL (wholly inside, and smaller than, one other
 * gadget and not bordering it), BORDERED (borders exactly one other gadget: unchanged, the stock draw), GROUP (wholly contains
 * one or more gadgets), DISPLAY (no gadget relation). */
#define FLAT_GK_STRING 1
#define FLAT_GK_PROP   2
#define FLAT_GK_OTHER  3
#define FLAT_GK_DISPLAY 4   /* S74-TEXT-BOX: a read-only display gadget (GadTools TEXT_KIND / NUMBER_KIND carrying its own bevel):
                             * a frame bordering only that gadget and holding no other is DISPLAY (input ground), not BORDERED */
#define FLAT_GK_CUSTOM 5    /* PALETTE-SWATCH-FRAME: any other boopsi custom gadget (GTYP_CUSTOMGADGET: GadTools 3.1 PALETTE_KIND,
                             * gradientslider); counts as OTHER, but a frame bordering only it is SELFDRAWN */
/* S74-TEXT-BOX: a gadget that takes no input: no highlight (GFLG_GADGHNONE) and no activation that reacts to a click
 * (GACT_RELVERIFY, GACT_IMMEDIATE, GACT_TOGGLESELECT, GACT_FOLLOWMOUSE). flags / activation as in struct Gadget. */
int flat_display_gadget(unsigned flags, unsigned activation);
/* S74-CHECKBOX-GROUND: GadTools CHECKBOX_KIND renders a sysiclass CHECKIMAGE (SYSIA_Which 0x0E, NDK imageclass.h). Flat draws it as an input ground box
 * (the string input's look) plus, when ticked, the menu check mark; flat_check_image says which, flat_check_ticked says whether ids
 * (impDraw imp_State) is a selected state (IDS_SELECTED, IDS_INACTIVESELECTED, IDS_SELECTEDDISABLED). */
#define FLAT_W_CHECKIMAGE 0x0E
/* DOPUS-PROPKNOB: flat's own id (no SYSIA_Which of that value) for a frameiclass FRAME_PROPKNOB image an app passes as a propgclass
 * PGA_KnobImage (DOpus 5 lister, Intuition 47.44+). Recorded in the same table at its OM_NEW so the knob frame draw finds it. */
#define FLAT_W_PROPKNOB 0x3D
/* S93-MX-GROUND: GadTools MX_KIND renders a sysiclass MXIMAGE (SYSIA_Which 0x0F); same ground as the check box, a centred dot when selected. */
#define FLAT_W_MXIMAGE 0x0F
int flat_mx_image(unsigned long which);
int flat_check_image(unsigned long which);
int flat_check_ticked(unsigned long ids);
/* PALETTE-LEFTOVERS2 (radio / check box still beveled): how a CHECKIMAGE / MXIMAGE draws on the screen with state s. GROUND: the screen
 * holds the input pen, *fill = that pen, *edge = -1 (S74 look, mark in the image's text pen). OUTLINE: no input pen (a private screen
 * themed by flat-private-screens, or under 8 colours) but themed: *fill = pen_back, *edge = pen_outline, a 1 px outline and the mark
 * in *edge (a pen_back box alone would be invisible). STOCK: not themed or no distinct outline pen; fill / edge untouched. */
#define FLAT_CHECK_STOCK   0
#define FLAT_CHECK_GROUND  1
#define FLAT_CHECK_OUTLINE 2
int flat_check_look(const flat_state *s, int depth, int themed, int *fill, int *edge);
/* S74-CHECKBOX-SQUARE (owner 2026-11-11): the stock image is 26x11; the flat box is visually square: h rows by h * side columns
 * (side = flat_side_px of the screen), never wider than the image, at the image's left edge. */
int flat_check_width(int w, int h, int side);
typedef struct flat_gadbox {
    int x, y, w, h, kind;
} flat_gadbox;
#define FLAT_FC_STRING   0
#define FLAT_FC_TRACK    1
/* SLIDER-SCROLLER-NO-FRAME, C8-SCROLL-TRANSPARENT: 1 when a frame around a prop draws nothing (no box, no ground: only the knob shows), else 0 */
int flat_track_frame(int cls);
#define FLAT_FC_CELL     2
#define FLAT_FC_BORDERED 3
#define FLAT_FC_GROUP    4
#define FLAT_FC_DISPLAY  5
#define FLAT_FC_SELFDRAWN 6 /* PALETTE-SWATCH-FRAME: borders exactly one custom gadget, which draws its own content: no box, never the ring */
int flat_frame_class(int fx, int fy, int fw, int fh, const flat_gadbox *g, int n);
/* The same decision one gadget at a time (the drawing task's stack holds no gadget array): zero a flat_fc, flat_fc_add every gadget of
 * the window for the frame box, flat_fc_class gives the class. */
typedef struct flat_fc {
    int string, track, others, inside, holds, display, custom;
} flat_fc;
void flat_fc_add(flat_fc *a, int fx, int fy, int fw, int fh, const flat_gadbox *g);
int flat_fc_class(const flat_fc *a);
/* The fill pen of a class at depth: TRACK, DISPLAY and BORDERED (C8-LOOK, owner 2026-11-26: the listview box, was a pen_line outline) the input ground pen (flat_input_pen), CELL the push button face (flat_button_pen:
 * the held pen, else pen_back) or, when centre_pen (the pixel at the box centre, the app's selected fill drawn before the frame) is pen_line, the
 * accent; -1 for any other class (nothing to fill) and when the screen holds no such pen. */
int flat_noline_pen(const flat_state *s, int cls, int depth, int centre_pen);
/* Ground box records: the boxes a frame filled and whose content (drawn after the frame) must stay on that ground. Keyed on surface
 * and box only, never the drawing task: Intuition draws prop gadget knobs from input.device, so a knob erase must match the record the
 * Prefs task added. A ring of
 * FLAT_GR_N (a month holds up to 31 cell frames before their content arrives), same shape as flat_gh. */
#define FLAT_GR_N 48
typedef struct flat_grbox {
    const void *surf;
    int x0, y0, x1, y1, pen;                                    /* program box: the match key */
    int ix0, iy0, ix1, iy1;                                     /* FLAT-SPACING inset box (flat_inset): the part painted in pen */
} flat_grbox;
typedef struct flat_gr {
    flat_grbox box[FLAT_GR_N];
    int next;
} flat_gr;
/* A frame draw of box x0,y0..x1,y1: every record that overlaps it is dropped (the same box included). */
void flat_gr_drop(flat_gr *g, const void *surf, int x0, int y0, int x1, int y1);
/* Record a box and its ground pen (call flat_gr_drop first). side (flat_side_px) gives the inset box the frame filled (flat_inset). */
void flat_gr_add(flat_gr *g, const void *surf, int side, int x0, int y0, int x1, int y1, int pen);
/* The record of this surface whose box holds the rect, or 0 (not enabled, held, no record). */
const flat_grbox *flat_gr_match(const flat_state *s, const flat_gr *g, const void *surf, int x0, int y0, int x1, int y1);
/* Band k (0 top corner rows, 1 middle rows, 2 bottom corner rows) of the rect inside record b's inset box minus its four rounded
 * corner squares (rad x rad, drawn by the frame and kept): 1 and the band in out (x0,y0,x1,y1), 0 when the band is empty. The part of
 * the rect between program box and inset box is window ground (flat_inset_band). */
int flat_gr_clip(const flat_grbox *b, int rad, int x0, int y0, int x1, int y1, int k, int out[4]);

/* S32-GHOST-MENU: Intuition's menu ghost on 3.2 (ROM RectFill, AreaPtrn {0x4444, 0x1111}, AreaPtSz 1, JAM1, FgPen = the menu fill pen)
 * is drawn OVER the finished item text, into the off-screen menu bitmap (rp->Layer NULL) for items and the separator bar, and into
 * the screen bar layer (Layer->Window NULL) for a disabled title. Instead of the dither every non-background pixel of the rect
 * (label, shortcut, checkmark, separator line) takes the dim label pen and background pixels stay: no item lookup is needed.
 * flat_gm_pen: the pen to recolour with, or -1 for the stock dither (not enabled, held, not a ROM caller, a Window layer, another
 * pattern or size, the dim pen unusable on this depth (flat_dimtext_ok: 8..256 colours) or equal to the fill pen bg). */
#define FLAT_GM_PAT0 0x4444u
#define FLAT_GM_PAT1 0x1111u
int flat_gm_pen(const flat_state *s, int depth, int rom, int window, int ptsz, unsigned pat0, unsigned pat1, int bg);
/* The recolour core over planar data (standard or interleaved: plane p row y at planes[p] + y * bpr): in (x0,y0)-(x1,y1), clipped
 * to width by rows (bpr is the row modulo, which spans every plane in an interleaved bitmap), every pixel whose pen is not bg becomes pen dim. Refused (-1, nothing written) when the rect is empty or
 * fewer than half its pixels are bg (not a menu fill: leave it to the stock call); else the count of pixels recoloured. */
long flat_gm_recolour(uint8_t *const *planes, int depth, int bpr, int width, int rows, int x0, int y0, int x1, int y1, int bg, int dim);
/* FLAT-MENU-PANEL (owner 2026-11-19: "flat no outline and a shade lighter than the lister bg"): the pen for a ROM RectFill into a
 * pull-down menu layer (no Window, not the screen bar) of lw x lh, rect x0,y0..x1,y1 in layer coordinates. The panel fill and the
 * text erases (fg == back, the BARBLOCKPEN of the flat pens) and the outline strips along the layer edge (any other pen, at most
 * 2 px thick, at least half the edge long) take the menu pen (the held selection pen, flat_input_pen); anything else -1: stock. */
int flat_menu_fill_pen(int menu, int fg, int back, int x0, int y0, int x1, int y1, int lw, int lh);

/* FLAT-BUTTON-FILL: the size of a frame draw. Only IM_DRAWFRAME carries Dimensions (a 0 side falls back to the image's);
 * IM_DRAW has no such field, its message words past the state are junk (3.1: 4096 x -17232). */
void flat_frame_size(int draw_frame, int dim_w, int dim_h, int img_w, int img_h, int *w, int *h);

/* FLAT-BUTTON-FILL, 3.1 (frameiclass does not answer OM_GET): is this window gadget a button or cycle drawn by image? GadTools
 * BUTTON and CYCLE have GadgetRender == SelectRender == the frame; STRING, LISTVIEW, SLIDER have no select image. */
int flat_button_gadget(const void *gadget_render, const void *select_render, const void *image, int plain_button);
/* PATINA-REQ-DITHER-16COL: plain_button = the gadget is a bool or buttongclass gadget. The 3.1 EasyRequest button renders the
 * frame with no select image (select_render 0); such a gadget is a button too. A STRING or SLIDER is never plain_button. */
/* PALETTE-CYCLE-FLAT: 3.1 GadTools CYCLE_KIND draws its frameiclass bevel from inside its own image (the frame is not the gadget's
 * render == select image, so flat_button_gadget misses it and the frame drew edges only: no ground, square ring). 1 when the
 * unanswered frame box is exactly the box of a GTYP_BOOLGADGET without GACT_IMMEDIATE (not a scroller arrow): fill it, role PLAIN. */
int flat_cycle_frame(unsigned gadget_type, unsigned activation, int gx, int gy, int gw, int gh, int fx, int fy, int fw, int fh);
/* C8-RING: is an unanswered frame a 3.1 cycle's? box_match = flat_cycle_frame on some window gadget. On 3.1 the cycle's frame is
 * its gadget's render == select image (button_image), as a push button's; push (flat_push_button) keeps the push button out. */
int flat_cycle_of(int button_image, int push, int box_match);
/* PREFSFLAT2-DRAWBORDER: 3.1 GadTools CYCLE_KIND draws its glyph and the separator beside it with DrawBorder from its own image
 * class (ROM 40.068 fe96fa, after DrawImage); before the call it sets each Border's FrontPen from the role it keeps in BackPen:
 * 1 shine, 2 shadow, 3 text (swapped shine/shadow when selected). The separator is a role-1 / role-2 one pixel bevel pair. The pen
 * one Border segment draws in: in_cycle = the border lies in a 3.1 cycle gadget box on a flat screen; -1 = skip the segment (the
 * shadow half), the flat edge pen for the shine half, else front (the glyph, any other caller) */
int flat_cycle_border_pen(int in_cycle, int role, int front, int edge_pen);
/* CYCLE-FILL (owner 2026-11-27): the fill of a secondary push button, and so of every flat control that must read as a button. The
 * raised tone st->pen_button (0: pen_back) when it differs from both the window ground pen_back and the label pen pen_ptext; else the
 * accent pen_line. flat_frame_state sets pen_button to the held select pen, or pen_back when the screen holds none (Workbench rig
 * status: back=0 ptext=0), where the bare tone would vanish into the window. -1 without a state. */
int flat_secondary_face(const flat_state *st);
/* LV-ROW-PENS (owner 2026-11-27: "the content in the dropdown should have the same text colors like the buttons"): a listview
 * draws its selected row in FILLPEN (the accent, pen_line) with FILLTEXTPEN text. Inside a recorded ground box that fill and the
 * row text's background take the secondary push button face (flat_secondary_face), the text pen_ptext, like a button label.
 * The face for a fill / text background in pen, or -1 (pen is not the accent: stock). */
int flat_gr_row_face(const flat_state *st, int pen);
/* EYECHECK-SELECT-FAIL (owner 2026-11-27, FLAT-BUTTON-NO-RING): the ground pen of a 3.1 cycle gadget on a flat screen: the face a
 * secondary push button shows (flat_secondary_face), at every depth and whether or not the screen holds an input ground pen. No
 * accent outline, no surface paper inside (the old PALETTE-CYCLE-PAPER ring), no selection pen. Never pen_back. -1 without a state. */
int flat_cycle_pen(const flat_state *st);

/* The PRIMARY button fill pen for a screen of the given depth: under 8 colours (depth < 3) the accent pen_line; from 8 colours the
 * theme lighter background pen_button, or pen_back when it is 0 or not a pen of that depth. */
int flat_button_pen(const flat_state *s, int depth);

/* FLAT-GREEN-FACES: the state a frame draw (flat_frame_draw, raa_frame_draw, raa_frame_box) takes for one screen: the look, the
 * outline columns "side" (clamped to 1..255), the four own pens of the screen's state "scr" (pen_dim, pen_knob, pen_inbar,
 * pen_sel), and pen_button resolved to the face pen flat_button_pen at "depth". The role number in look->pen_button is never a
 * fill pen: its colour register is written only when the pen holder owns it, so a face filled with it shows the stock palette. */
void flat_frame_state(flat_state *st, const flat_state *look, const flat_state *scr, int side, int depth);

/* BUTTON-ROLES: a button box in gadget coordinates. */
typedef struct { int x, y, w, h; } flat_box;
/* INSTALLER-BORDER-BUTTON (owner 2026-11-08): is this window gadget a push button drawn from two Border renders? The 3.2 Installer
 * (43.3) builds its buttons as GTYP_CUSTOMGADGET (type & 7 == 5) with Flags GFLG_GADGHIMAGE only (no GFLG_GADGIMAGE: the renders are
 * struct Border, no relative flags), GadgetRender != SelectRender, GadgetText NULL; its draw is a body RectFill of the whole box,
 * the label Text, then a temporary frameiclass IM_DRAWFRAME over the same box (s61-evidence/installer-button-class-trace.md).
 * System gadgets, image buttons, labelled or relative gadgets and boxes under 3 x 3 are not. */
int flat_border_button(unsigned gadget_type, unsigned flags, const void *gadget_render, const void *select_render, int has_text, int w, int h);
/* Is (x0,y0)-(x1,y1) exactly box b (both corners inclusive)? */
int flat_box_exact(const flat_box *b, int x0, int y0, int x1, int y1);
/* The image state a Border-button body fill draws with: IDS_SELECTED (1) while the gadget is GFLG_SELECTED, else IDS_NORMAL (0). */
int flat_border_button_ids(unsigned flags);
enum { FLAT_ROLE_PRIMARY = 0, FLAT_ROLE_SECONDARY = 1, FLAT_ROLE_PLAIN = 2 };   /* PLAIN: a filled frame that is no push button (scroller knob, cycle gadget): filled with pen_button, stock label, never the accent */
/* S56-CYCLE-PLAIN / S56-PUSH-ROLE: is this boolean frame gadget (render == select) a push button? 1 = push button.
 * Measured on 3.2 GadTools (rig 88, s56-evidence/push-role-fix.md): a BUTTON_KIND gadget has GadgetText NULL (GadTools draws
 * the PLACETEXT_IN label itself) and Activation RELVERIFY (0001); a labelled CYCLE_KIND has its label IntuiText outside the box
 * (Sound Type: le=-96 on a 180x14 box); a scroller arrow has no text and Activation RELVERIFY|IMMEDIATE (0003). So: IMMEDIATE =
 * not a push button; no text or a label inside the box = push button; a label outside = cycle. An unlabelled cycle is not told
 * apart (no field differs) and stays a push button. lx, ly: IntuiText offsets; activation: Gadget.Activation. */
/* OWNER-2026-11-08 FLAT-BUTTON-NO-RING: does a flat frame draw fill its box? answered: frameiclass answered OM_GET IA_EdgesOnly with edges_only;
 * push: the frame is the render+select image of a push button gadget of the window. A frame that is not edges-only fills. An edges-only frame
 * fills only for a push button (the Installer draws its buttons edges-only: the ring was all they got); string fields, listviews and bevel
 * boxes stay outlines. Not answered (3.1): fill when it is a gadget image of the window (push = that test). */
int flat_frame_fill(int answered, int edges_only, int push);
int flat_push_button(int has_text, int lx, int ly, int w, int h, int activation);
/* Amiga style guide: in a row of buttons the rightmost is secondary (Cancel, a solid pen_button fill: no ring, OWNER-2026-11-08), every other button
 * primary (filled); a lone button is primary. A row = siblings whose vertical span overlaps this box. sib lists every button of
 * the window, the box itself included (skipped by equal box). */
int flat_button_role(const flat_box *self, const flat_box *sib, int n);
/* The same rule one sibling at a time (S62-FLAT-RF-TX-BUDGET: the RectFill hook keeps no sibling array): start seen at 0, fold
 * seen = flat_button_role_add(seen, self, o) over every o of sib, then flat_button_role_of(seen) == flat_button_role(self, sib, n). */
int flat_button_role_add(int seen, const flat_box *self, const flat_box *o);
int flat_button_role_of(int seen);

/* FLAT-SCROLLER: a window scroller (prop gadget). The pen for one fill inside the gadget's container (cx,cy,cw,ch in the
 * rastport's coordinates): a fill inside the knob rectangle takes flat_knob_pen (its own pen_knob from 16 colours, else the theme muted text pen); the
 * rest of the container is track and takes the frame pen (pen_back: the flat map sets FILLPEN and BACKGROUNDPEN to it). The knob
 * is laid out as Intuition does: size = body * container / 0xFFFF (at least 1 px), position = pot * (container - size) / 0xFFFF.
 * Returns -1 when flat is off or held, or the fill is not inside the container (the caller leaves the call alone).
 * horiz / vert: the PropInfo FREEHORIZ / FREEVERT flags; depth: the screen depth. */
int flat_scroller_pen(const flat_state *s, int depth, int active, int cx, int cy, int cw, int ch, int horiz, int vert,
                      unsigned hpot, unsigned vpot, unsigned hbody, unsigned vbody, int x0, int y0, int x1, int y1);
/* S32-KNOB-STATE: the scroller knob pen by window state: active = pen_outline (accent) when it is a pen of the depth, inactive = flat_inactive_pen (pen_inbar);
 * either one missing falls back to flat_knob_pen (pen_knob, else the muted text pen). Never -1. */
int flat_knob_state_pen(const flat_state *s, int depth, int active);
/* S32-KNOB-NONE-FRESH: is this window gadget a prop gadget whose SpecialInfo is a PropInfo? gadgettype = Gadget.GadgetType & GTYP_GTYPEMASK.
 * Plain GTYP_PROPGADGET (0x0003) with SpecialInfo: yes. GTYP_CUSTOMGADGET (0x0005, a boopsi object such as XCON's propgclass gadget) with
 * SpecialInfo: yes only when is_propgclass (the object's class is propgclass or a subclass); a strgclass SpecialInfo is a StringInfo. */
int flat_gadget_is_prop(unsigned gadgettype, int is_propgclass, int has_specialinfo);
/* MODERN-SLIDER (owner 2026-11-25: "make them look modern a grey line with a blue circle knob"): a prop gadget draws as a slider
 * (thin grey track line, round accent knob, no outline box) when it is not a window border gadget (activation & 0xF0: GACT_*BORDER),
 * moves on one axis (propflags FREEHORIZ 2 xor FREEVERT 4) and its knob (kw x kh, Intuition's box) is no longer than it is thick in
 * visual units (side = flat_side_px). Returns 1 horizontal, 2 vertical, 0 not a slider.
 * C8-SCROLLER (owner 2026-11-26, ScreenMode Display Mode list "looks like a slider"): a prop with scroller arrows (arrows != 0, see
 * flat_prop_arrow) is a scroller whatever its knob size: a long list makes its knob as short as it is thick. */
int flat_prop_slider(unsigned activation, unsigned propflags, int kw, int kh, int side, int arrows);
/* C8-SCROLLER: is gadget g (type, activation, box gx,gy,gw,gh) a scroller arrow of the prop container px,py,pw,ph moving on dir
 * (1 horizontal, 2 vertical)? GadTools 3.1 LISTVIEW_KIND / SCROLLER_KIND place two GTYP_BOOLGADGET arrows with GACT_IMMEDIATE
 * just past the prop along its axis (measured rig 6 ScreenMode: prop 294,48 10x54, arrows 290,104 and 290,113 18x9). 1 when g is
 * such a boolean gadget, overlaps the prop's cross span, starts within 6 px past the prop's far end or ends within 6 px before its
 * near end, and is shorter along the axis than the prop. A GadTools slider has no such gadget. */
int flat_prop_arrow(int dir, int px, int py, int pw, int ph, unsigned gadget_type, unsigned activation, int gx, int gy, int gw, int gh);
/* MODERN-SLIDER: the track line of a dir (1 horizontal, 2 vertical) slider with container cx,cy,cw,ch clipped to the fill x0..y1 into
 * out (x0, y0, x1, y1): one row thick across a horizontal container, side columns wide down a vertical one, centred. 0 = outside. */
int flat_slider_track(int dir, int side, int cx, int cy, int cw, int ch, int x0, int y0, int x1, int y1, int out[4]);
/* MODERN-SLIDER: the knob disc's columns *x0..*x1 on row y: a circle of min(kw / side, kh) rows (side columns per row, so it is round
 * on non-square pixels) centred in the knob box kx,ky,kw,kh. 0 = the row misses the disc. */
int flat_slider_disc_row(int side, int kx, int ky, int kw, int kh, int y, int *x0, int *x1);
/* GSLIDER-FLAT (owner 2026-11-25: the Palette brightness bar must lose its bevel): gradientslider.gadget draws a 2 px shine /
 * shadow bevel itself (no frameiclass). After its GM_RENDER patina repaints that ring flat: 1 when method is FLAT_GM_RENDER, flat
 * on and not held, the screen themed (flat_screen_themed), the box w x h larger than the ring (w, h > 4) and the gadget placed
 * absolute (gflags without GFLG_RELBOTTOM / RELRIGHT / RELWIDTH / RELHEIGHT / RELSPECIAL, 0x4078).
 * shortcut: a relative gadget keeps its bevel; resolve the box against the window when one shows up. */
int flat_gslider_ring(const flat_state *s, unsigned long method, int themed, unsigned gflags, int w, int h);
/* S56-XCON-KNOB-BOX: flat_scroller_pen with the knob rectangle given (kx,ky,kw,kh, absolute) instead of computed from pots and bodies. */
int flat_scroller_pen_box(const flat_state *s, int depth, int active, int cx, int cy, int cw, int ch, int kx, int ky, int kw, int kh,
                          int x0, int y0, int x1, int y1);
/* S56-XCON-KNOB-BOX: the knob rectangle Intuition itself draws. An AUTOKNOB prop gadget's GadgetRender Image holds the knob box
 * Intuition laid out (ile,ite relative to the container, iw x ih). 3.2 sizes it differently from body * container / 0xFFFF
 * (XCON scrollback: body 0x5af2 of 195 rows is a 70 row knob at row 125, the formula says 69 at row 126), so every knob fill
 * straddled the computed rectangle and took the track pen. img_ok = the gadget has an AUTOKNOB Image; a box that is empty or
 * leaves the container falls back to flat_scroller_knob. 0 when the container is empty. */
int flat_scroller_knob_img(int cx, int cy, int cw, int ch, int img_ok, int ile, int ite, int iw, int ih, int horiz, int vert,
                           unsigned hpot, unsigned vpot, unsigned hbody, unsigned vbody, int *kx, int *ky, int *kw, int *kh);
/* The knob rectangle (the layout flat_scroller_pen uses) inside container (cx,cy,cw,ch); 0 when the container is empty. */
int flat_scroller_knob(int cx, int cy, int cw, int ch, int horiz, int vert, unsigned hpot, unsigned vpot, unsigned hbody, unsigned vbody,
                       int *kx, int *ky, int *kw, int *kh);


/* ---- S32-STALE-HELD-PENS: the three shared pens patina-flat obtains itself (dim, knob, inbar) ----
 * A pen number belongs to the ColorMap it was obtained on. After a Workbench reopen the held numbers name pens of the OLD screen:
 * on the new one other clients own them (wrong colours in the hook), and ReleasePen on one never obtained there corrupts the
 * PalExtra free list (iconpen_core.h ip_holder_verify). So the pens remember the screen AND its epoch (ipd_epoch, which also
 * changes when a reopen lands at the same address) and are released only on that identity; on any other screen they are
 * forgotten without ReleasePen. */
#define FLAT_DIM_PCT 60
typedef struct flat_pens {
    const void *screen;             /* the screen the pens were obtained on, 0 = none held */
    unsigned epoch;                 /* its ipd_epoch */
    int dim, knob, inbar, sel;      /* pen numbers, -1 = none */
    unsigned long palsig;           /* FLAT-PENS-FOLLOW-PALETTE: flat_pens_palsig of the screen right after the obtain */
} flat_pens;
typedef struct flat_pen_ops {
    void *ctx;
    int (*obtain)(void *ctx, unsigned long rgb);        /* ObtainBestPen on the screen being synced; -1 = none */
    void (*release)(void *ctx, int pen);                /* ReleasePen on that screen */
    unsigned long (*rgb)(void *ctx, int pen);           /* GetRGB32 of a pen, 0xRRGGBB */
} flat_pen_ops;
void flat_pens_init(flat_pens *p);
/* FLAT-PENS-FOLLOW-PALETTE: the held pens are shared ObtainBestPen pens, the nearest colour of the palette AT THAT MOMENT. A start
 * before the theme palette is loaded picks the nearest stock colour and, with the screen and epoch unchanged, kept it for good (rig
 * 68: sel pen 10 = 7f007f while pen 12 held the wanted 3e4254). The signature is a hash of the first 1 << depth colours (depth
 * capped at 8), taken after the obtain so pens the obtain itself wrote are part of it; flat_pens_follow obtains again when it moves. */
unsigned long flat_pens_palsig(const flat_pen_ops *o, int depth);
/* Release (on the identity they were obtained on) and re-obtain the three pens on `screen` at `depth`; stores the pen numbers in
 * s->pen_dim/pen_knob/pen_inbar. Called with no screen it only forgets. */
void flat_pens_refresh(flat_pens *p, const flat_pen_ops *o, flat_state *s, const void *screen, unsigned epoch, int depth);
/* Let go of the pens: ReleasePen only when `screen`/`epoch` is the identity they were obtained on, else forget them. */
void flat_pens_release(flat_pens *p, const flat_pen_ops *o, flat_state *s, const void *screen, unsigned epoch);
/* The 1 s Workbench watch step, after the icon pens synced: `want` 0 (held, kill switch) releases/forgets; the screen is gone
 * (0) or another identity forgets without ReleasePen; a new screen with `want` obtains the three pens on it. Returns 1 when it
 * obtained. */
int flat_pens_follow(flat_pens *p, const flat_pen_ops *o, flat_state *s, int want, const void *screen, unsigned epoch, int depth);
/* S57-ICL-PINK-SHADE: call before flat_pens_follow. Same screen and epoch is not proof that the pens are still ours: a Workbench
 * reopen at the same address leaves both equal (the epoch moves only in ipd pens_sync, and not at all when ipd holds no pens). Asks
 * the ColorMap (ip_any_free over the held pens); if any is free the pens are forgotten WITHOUT ReleasePen and 1 is returned, so the
 * follow step re-obtains. Else 0. */
int flat_pens_verify(flat_pens *p, flat_state *s, int (*is_free)(void *ctx, int pen), void *ctx, const void *screen, unsigned epoch);

/* TE-10.6a: pens per screen slot. Colours per screen, look global (D10-7): `s` is the one look block (pen roles, rgb overrides), the
 * pen numbers a refresh obtains go to `store` when it is not 0 (the Workbench slot passes the flat_state the draw hook reads) and
 * are only kept in the flat_pens otherwise. flat_pens_release and flat_pens_verify take s == 0 as "store nothing"; flat_pens_refresh
 * and flat_pens_follow above are the _on form with store == s. */
void flat_pens_refresh_on(flat_pens *p, const flat_pen_ops *o, const flat_state *s, flat_state *store, const void *screen, unsigned epoch,
                          int depth);
int flat_pens_follow_on(flat_pens *p, const flat_pen_ops *o, const flat_state *s, flat_state *store, int want, const void *screen,
                        unsigned epoch, int depth);

/* The ONE lookup rule of every per-screen table (flat_pens_tab, icl_pentab): in n records of `stride` bytes whose screen pointer
 * sits at scr_off and whose epoch (unsigned) at epoch_off, the index of the record holding (screen, epoch); else, with
 * allow_free, the first record that holds no screen; else -1 (also for screen 0). It never releases or forgets anything. */
int flat_ident_slot(const void *base, size_t stride, size_t scr_off, size_t epoch_off, int n, const void *screen, unsigned epoch,
                    int allow_free);

/* Equal to IP_SCREENS (iconpen_core.h, the pen holder table of Patina main); tests/test_flat_core.c checks it. */
#define FLAT_PENS_SLOTS 40
typedef struct flat_pens_tab {
    flat_pens slot[FLAT_PENS_SLOTS];
} flat_pens_tab;
void flat_pens_tab_init(flat_pens_tab *t);
/* The slot to obtain / refresh on: the one holding (screen, epoch), else a free one; 0 when the table is full or screen is 0. */
flat_pens *flat_pens_tab_for(flat_pens_tab *t, const void *screen, unsigned epoch);
/* What the draw hook reads: the slot holding exactly that identity, else 0. */
const flat_pens *flat_pens_tab_find(const flat_pens_tab *t, const void *screen, unsigned epoch);
/* Forget (WITHOUT release: the ColorMap went with the screen) every slot whose identity is_open says is gone; returns the count. */
int flat_pens_tab_reap(flat_pens_tab *t, int (*is_open)(void *ctx, const void *screen, unsigned epoch), void *ctx);

/* TE-10.6b: the state a draw hook works with for a window on `screen` (epoch = that screen's slot epoch): *out is the global look `look`
 * with the pen numbers (dim, knob, inbar, sel) of the slot holding exactly (screen, epoch); a screen with no slot or other epoch has
 * no pens (all four 0, the "none" the pen functions already fall back from). Returns 1 when a slot was found. Never obtains. */
int flat_state_for(const flat_state *look, const flat_pens_tab *t, const void *screen, unsigned epoch, flat_state *out);

/* TE-10.6b budget fix: the draw table. The main task of patina-flat keeps it; a draw hook (any task, on its own small stack) only looks
 * up a pointer into it: no flat_state copy on the hook's stack and no iconpen call (FLAT-C3, tests/test_flat_budget.py). */
typedef struct flat_draw_slot {
    const void *screen;   /* 0 = free */
    unsigned epoch;       /* the pen record epoch of the screen at the last sync */
    flat_state st;        /* the look with the four own pens of this screen (0 when it holds none) */
} flat_draw_slot;

typedef struct flat_draw_tab {
    const void *wb;       /* the Workbench screen at the last sync, 0 = unknown */
    unsigned wb_epoch;
    flat_state plain;     /* the look with the four own pens 0: a screen the table does not list */
    flat_draw_slot slot[FLAT_PENS_SLOTS];
} flat_draw_tab;

typedef struct flat_draw_scr { const void *screen; unsigned epoch; } flat_draw_scr;

void flat_draw_init(flat_draw_tab *d);
/* Main task, hooks excluded by the caller (Forbid): plain = look with the four pens 0; one slot per listed screen (not the Workbench),
 * st = flat_state_for(look, pens, screen, epoch). A screen already in the table keeps its slot (a hook may hold the pointer); a
 * screen not listed frees its slot. */
void flat_draw_sync(flat_draw_tab *d, const flat_state *look, const flat_pens_tab *pens, const flat_draw_scr *list, int n, const void *wb,
                    unsigned wb_epoch);
/* Hook: screen 0 or the Workbench screen = live (the shared state, no lag on the Workbench); a listed screen = its slot state; any other
 * screen = plain. Pointer compares only, no copy. */
const flat_state *flat_draw_state(const flat_draw_tab *d, const flat_state *live, const void *screen);
/* Hook, label path: the mirrored epoch (Workbench = wb_epoch, a listed screen = its epoch, any other = 0). */
unsigned flat_draw_epoch(const flat_draw_tab *d, const void *screen);

/* S57-BUTTON-ASPECT-BORDERS: the width in pixels of a button's left and right outline lines: side (flat_side_px; below 1 counts 1),
 * never more than a third of the box width w. Top and bottom lines stay 1 px. */
int flat_button_side(int side, int w);

/* FLAT-SPACING: two filled flat elements whose program boxes touch show window ground between them. The box x0,y0..x1,y1 shrinks by
 * 1 row at top and bottom and by side columns (flat_side_px; below 1 counts 1) at left and right, so neighbours show 2 visual pixels of
 * ground. An inset under FLAT_INSET_MIN wide or high leaves the box as it is (returns 0); 1 = inset. out = x0,y0,x1,y1. */
#define FLAT_INSET_MIN 5
int flat_inset(int side, int x0, int y0, int x1, int y1, int out[4]);
/* Band k of box minus its inset in, clipped to clip (all x0,y0,x1,y1): 0 top rows (full width), 1 bottom rows, 2 left columns, 3 right
 * columns (both on the inset rows). 1 and the rect in out, 0 when empty. The four bands cover box minus inset exactly once. */
int flat_inset_band(const int box[4], const int in[4], const int clip[4], int k, int out[4]);
/* flat_inset_band on a ground record: band k of gb's program box around its inset box, o[] = clip on entry, the band on 1. */
int flat_gr_band(const flat_grbox *gb, int k, int o[4]);
/* The scalar form both use: band k of box x0..y1 around inset ix0..iy1, o[] = clip on entry, the band on 1. */
int flat_band_k(int x0, int y0, int x1, int y1, int ix0, int iy0, int ix1, int iy1, int k, int o[4]);

/* FLAT-ASPECT-BORDERS: columns per row of visual height on a mode whose DisplayInfo Resolution is rx x ry ticks per pixel
 * (also the width in pixels of a vertical line that looks as thick as a 1 px horizontal one). Non-square modes with taller
 * pixels (PAL/NTSC hires non-interlace 22 x 44, super hires 11 x 44) give ry / rx rounded (2, 4). Square modes, wide-pixel
 * modes, RTG and an unknown mode (rx or ry 0) give 1. Shared by the flat patch and the Patina GUI (welcome checkbox). */
int flat_side_px(int rx, int ry);

/* FLAT-ASPECT-SLOTS: the side-line column count per screen. A small table filled on the main task (which can look at every
 * screen); the draw hook only reads it (flat_aspect_find), so no DisplayInfo call or frame lands on the draw task's stack. */
#define FLAT_ASPECT_SLOTS 8
typedef struct flat_aspect_slot {
    const void *scr;            /* the screen (compared, never dereferenced); NULL = free */
    unsigned long mode;         /* its mode ID when px was measured */
    int px;                     /* flat_side_px of that mode's Resolution */
} flat_aspect_slot;
/* px of scr, 1 when scr is NULL or has no slot. */
int flat_aspect_find(const flat_aspect_slot *t, int n, const void *scr);
/* 1 when the main task has published scr (it has a slot): the draw hook's proof that a pointer it derived is a live screen. */
int flat_aspect_known(const flat_aspect_slot *t, int n, const void *scr);
/* 1 when scr has no slot yet or its slot was measured for another mode: the caller then measures and calls flat_aspect_put. */
int flat_aspect_need(const flat_aspect_slot *t, int n, const void *scr, unsigned long mode);
/* store px for scr: its own slot, else a free one, else the last (evicted). */
void flat_aspect_put(flat_aspect_slot *t, int n, const void *scr, unsigned long mode, int px);

/* S74-TIME-ROW: the Time preferences (time 39.1) top row laid out full width at gadtools.library CreateGadgetA time
 * (thoughts/shared/s74-evidence/flat-time-row-core.md). The glue feeds every CreateGadgetA call of a task in creation order; the
 * answer is "unchanged" or "create it with this left edge and width". Only left edges and widths change, by deltas, so the
 * NewGadget values pass through as the program gave them. */
#define FLAT_GT_GENERIC 0               /* gadtools.h GENERIC_KIND (gadtools' own nested sub-gadget calls; never sequence events) */
#define FLAT_GT_BUTTON 1                /* gadtools.h BUTTON_KIND */
#define FLAT_GT_INTEGER 3               /* INTEGER_KIND */
#define FLAT_GT_CYCLE 7                 /* CYCLE_KIND */
#define FLAT_GT_STRING 12               /* STRING_KIND (gadtools builds an INTEGER through a nested STRING call of the same id) */
#define FLAT_TROW_YEAR_ID 14            /* time 39.1 ng_GadgetID of the year INTEGER */
#define FLAT_TROW_MONTH_ID 15           /* time 39.1 ng_GadgetID of the month CYCLE */
#define FLAT_TROW_SLOTS 4               /* creating tasks followed at once (only Time tasks take one; all busy: the oldest is evicted) */

/* Why the last sequence left the row stock (STATUS "last mismatch reason"); FLAT_TROW_OK after a changed row. */
enum {
    FLAT_TROW_OK = 0,
    FLAT_TROW_NOBUTTON,     /* INTEGER before any BUTTON: no row left */
    FLAT_TROW_ORDER,        /* a gadget of another kind came before the INTEGER, or a BUTTON sits on the INTEGER's row */
    FLAT_TROW_ID,           /* INTEGER or CYCLE without the 39.1 gadget id */
    FLAT_TROW_GEOM,         /* row left not left of the INTEGER, negative or empty boxes */
    FLAT_TROW_NOCYCLE,      /* INTEGER moved, the next gadget is no CYCLE of id 15 (the INTEGER stays moved, see the note) */
    FLAT_TROW_ROW           /* the CYCLE is not on the INTEGER's row, not right of it, or would not grow */
};

typedef struct flat_trow_ev {   /* one CreateGadgetA call: the kind and the NewGadget fields as given */
    int kind, left, top, width, height, id;
} flat_trow_ev;

typedef struct flat_trow_slot {
    const void *task;           /* the creating task (compared, never dereferenced); 0 = free */
    unsigned long stamp;        /* clock at the last event: the oldest is evicted when all are busy */
    int phase;                  /* 0 buttons so far, 1 INTEGER moved: the next gadget decides the month */
    int rl;                     /* row left: the leftmost BUTTON left so far (Save on 39.1) */
    int by0, by1;               /* vertical span of those BUTTONs */
    int ynl, yw, yt, yh;        /* the moved INTEGER: new left, width, top, height (NewGadget values) */
    int yr;                     /* the INTEGER's stock right edge (left + width - 1) */
} flat_trow_slot;

typedef struct flat_trow_tab {
    flat_trow_slot slot[FLAT_TROW_SLOTS];
    unsigned long clock;
    unsigned long rows;         /* STATUS: rows changed (CYCLE widened) */
    int why;                    /* STATUS: FLAT_TROW_* of the last sequence that ended */
} flat_trow_tab;

void flat_trow_init(flat_trow_tab *t);
/* 1 when the FilePart of the program name (after the last ':' or '/') equals "Time", case ignored as AmigaDOS does. */
int flat_trow_name(const char *prog);
/* MUI-FLAT: the UP-*.mcc class (MusicPlayer up-mcc) a stock built-in MUI class name maps to while flat is on, or 0 (stay
 * stock). The UP class answers the stock MUIA_* IDs itself, so the name is all Patina swaps. Exact name, case kept. */
const char *flat_mui_map(const char *cls);
/* Year: new left = row left + frame_out (frame_out = columns the drawn INTEGER frame stands outside its NewGadget box; 0 when the
 * NewGadget carries the frame box). 0 (leave it) unless that moves the box left and every value is sane. */
int flat_trow_year(int row_left, int frame_out, int yl, int yw, int *new_left);
/* Month: the CYCLE's new left and width beside the year moved to ynl (width yw, vertical yt,yh). The two program boxes are placed so
 * the window ground between them is the FLAT-SPACING gap of two touching flat boxes, 2 * side columns (flat_inset; side =
 * flat_side_px of the screen): boxes that flat_inset shrinks touch, a box too small to inset adds its side columns of program space.
 * The right edge (ml + mw - 1) stays. 0 (leave it) when the CYCLE is not on the row, not right of the stock INTEGER (right edge yr),
 * or would not grow. */
int flat_trow_month(int side, int frame_out, int ynl, int yw, int yt, int yh, int yr, int ml, int mt, int mw, int mh,
                    int *new_left, int *new_width);
/* One CreateGadgetA call of task (program name prog, side of the window's screen): 1 = create it with *new_left / *new_width, 0 =
 * unchanged. Tasks whose program is not Time never take a slot. A slot is freed when its sequence ends (row changed or mismatch).
 * gadtools builds each kind by calling CreateGadgetA again through its own vector (rig 68 trace: BUTTON -> GENERIC, INTEGER ->
 * STRING -> GENERIC, CYCLE -> GENERIC). Those nested calls are told apart by shape and ignored (0, no state touched): every
 * GENERIC_KIND call, and a STRING_KIND call of the year id while the slot holds the moved INTEGER. */
int flat_trow_feed(flat_trow_tab *t, const void *task, const char *prog, int side, int frame_out, const flat_trow_ev *e,
                   int *new_left, int *new_width);
/* Forget task's slot (the glue may call it when the task's window closes); harmless when it has none. */
void flat_trow_drop(flat_trow_tab *t, const void *task);
/* STATUS name of a FLAT_TROW_* reason ("ok", "nobutton", ...); "bad" out of range. */
const char *flat_trow_why_name(int why);


/* PALETTE-FLAT-PREVIEW (owner 2026-11-25): Palette 40.2 (the 3.1 editor) draws its three example windows itself with RectFill
 * from its own code (no frameiclass, no ROM caller), so the bevels and scroller dithers stay 3D. The rule is keyed on the
 * caller's return offset inside Palette's code hunk, and only once the hunk is identified (flat_palette_id). Offsets from the
 * 40.2 disassembly: 0x5428 is its bevel routine (pen A top/left, pen B bottom/right), 0x538e its two-pen dither box, 0x5bee and
 * 0x5df6 the scroller-container dither of the Active/Inactive samples.
 * PALETTE-GROOVE: 0x34e8 / 0x353a are the two 1-row fills (SHADOWPEN, SHINEPEN of Palette's own pens) of the groove above the
 * samples: GROOVE = paint the ground instead. Text, checkmarks and arrows are other calls: stock. */
enum { FLAT_PAL_STOCK, FLAT_PAL_EDGE, FLAT_PAL_DITHER, FLAT_PAL_KNOB, FLAT_PAL_GROOVE, FLAT_PAL_HILITE };    /* PALETTE-SAMPLE-SCROLLER: KNOB = a sample scroller's knob fill */
#define FLAT_PAL_CODE_LEN 0x6704UL
/* 1 when code (len bytes, the first hunk of the caller's seglist) is Palette 40.2: size, the bevel routine's FNV-1a and the
 * jsr RectFill opcode before every site. Relocation-free bytes only (the hunk is relocated in memory). */
int flat_palette_id(const unsigned char *code, unsigned long len);
/* FLAT_PAL_* of a RectFill whose return address is off bytes into the identified hunk */
int flat_palette_site(unsigned long off);
/* PALETTE-PREVIEW-BUTTONS: 1 when off is the return of a bevel call (0x5428) that draws a sample push button */
int flat_palette_button(unsigned long off);

#endif
