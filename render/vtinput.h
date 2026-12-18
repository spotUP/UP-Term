/* vtinput: what the window's input means, without Intuition. A wheel notch,
 * a button, a pointer move, a click run, a console key or a pasted character
 * is decided here from the terminal's modes; render/vtwin.c reads the events
 * and does what these say (reports to the program, selection, scrollback,
 * paste). Portable C89 like the engine, tested on the host (suite input). */
#ifndef VTINPUT_H
#define VTINPUT_H

#include "../engine/vtengine.h"

/* The Amiga's qualifier bits and button codes as devices/inputevent.h has
 * them (this file stays free of the OS headers to be host-tested). */
#define VTI_QUAL_SHIFT    0x0003 /* IEQUALIFIER_LSHIFT | RSHIFT */
#define VTI_QUAL_CONTROL  0x0008
#define VTI_QUAL_ALT      0x0030 /* LALT | RALT */
#define VTI_QUAL_LCOMMAND 0x0040 /* Left Amiga */
#define VTI_CODE_LBUTTON  0x68
#define VTI_CODE_RBUTTON  0x69
#define VTI_CODE_MBUTTON  0x6A
#define VTI_CODE_UP       0x80

/* The modifiers (VT_MOD_*) a key or a mouse event carries. Meta (the ESC
 * prefix, VT_MOD_ALT) is Left Amiga: Alt belongs to the keymap, where many
 * layouts type ; @ { [ with it. With meta_alt the Alt keys are Meta. */
int vti_mods(unsigned qual, int meta_alt);

/* With meta_alt, does Alt still belong to the keymap for this key? 1 when
 * `alt`, the keymap's character with Alt (Shift as held), is printable ASCII
 * and differs from `plain`, the same key without Alt: a layout that moves
 * ; @ [ { | there (Swedish ';' Alt+0x29, '@' Shift+Alt+2) types it. Alt is
 * Meta for every other key: the Latin-1 extras (usa Alt+x is 0xD7), dead
 * keys (0) and keys where Alt changes nothing. */
int vti_alt_char(long alt, long plain);

/* The modifiers the encoder gets for a character the keymap made (mods from
 * vti_mods). Meta's ESC prefix is the wire form for an xterm program that
 * reads bytes; while the console's own line editor reads (cooked), Meta
 * travels in the key's mods and the bytes are the character alone (le_key's
 * contract), so Alt+b reaches it as M-b, not as ESC. Under modifyOtherKeys
 * (mok_ctrl, never cooked) the encoder gets every modifier. */
int vti_char_mods(int xterm, int cooked, int mok_ctrl, int mods);

/* An IDCMP_MOUSEBUTTONS code: *btn 0 left, 1 middle, 2 right, *down 1 for
 * a press. 0 when the code is no button. */
int vti_button_code(unsigned code, int *btn, int *down);

/* The text area in window pixels: its top left, the cell size and the
 * cells that fit (vr_render's ox, oy, cw, ch, cols, rows). */
typedef struct vti_geom {
    int ox, oy, cw, ch, cols, rows;
} vti_geom;

/* The cell under window pixel px, py: 1 inside the text area, 0 outside
 * (x, y untouched). */
int vti_cell_at(const vti_geom *g, int px, int py, int *x, int *y);

/* Lines a wheel notch moves (the view, or cursor keys with ?1007). */
#define VTI_WHEEL_LINES 3

/* The wheel as a NewMouse driver (and FS-UAE, WinUAE, Amiberry: the emulator's own wheel) sends it on
 * a machine with no IDCMP_EXTENDEDMOUSE (Kickstart 3.1): the raw keys 0x7A (up) and 0x7B (down), key down
 * only. Returns 1 and sets *up when code is a wheel notch; a key release (0xFA, 0xFB) and every other
 * code is 0 (the key path takes them). */
int vti_newmouse_wheel(unsigned code, int *up);
/* IntuiWheelData (IDCMP_EXTENDEDMOUSE): 1 and *up for a vertical notch
 * (WheelY, negative = up), 0 when WheelY is 0 (a tilt moves only WheelX) */
int vti_wheeldata(int wheel_y, int *up);

/* A wheel notch (up 1, down 0) at window pixel px, py. A program that asked
 * for the mouse gets a report (buttons 64/65, the cell under the pointer,
 * clamped to the grid); on the alternate screen with ?1007 and no mouse mode
 * it gets VTI_WHEEL_LINES cursor keys (xterm's alternateScroll). Returns
 * the bytes in out (at most 32), or 0: then the window's scrollback moves
 * by *lines (up positive). view: how far back the window shows now -- a
 * scrolled-back view keeps the wheel for itself. */
int vti_wheel(const vti_geom *g, const vt_term *t, int view, int up, int mods,
              int px, int py, vt_u8 *out, int *lines);

/* The mouse between events: which buttons went to the program, the cell
 * the last report named, the run of clicks. */
typedef struct vti_mouse {
    int held;            /* bit b: button b's press was reported */
    int last_x, last_y;  /* the cell of the last report (-1: none yet) */
    int clicks;          /* 1, 2, 3: the click run the last local press was in */
    int click_x, click_y;
} vti_mouse;

/* No button held, no report made, no clicks: a window's start. */
void vti_mouse_reset(vti_mouse *m);

/* What a button event is for (vti_button). */
enum vti_action {
    VTI_NONE = 0,
    VTI_REPORT,      /* out holds the program's report */
    VTI_SELECT,      /* start a selection at the cell: m->clicks says char / word / line */
    VTI_SELECT_END,  /* the selecting button went up */
    VTI_PASTE        /* the middle button with nobody else asking: paste */
};

/* A button (0 left, 1 middle, 2 right) went down (down 1) or up at cell
 * x, y (in: the pointer is on the grid; x, y are only read when it is).
 * A program in a mouse mode gets it unless Shift is held (xterm: Shift
 * gives the mouse back to selection) or a local selection is on
 * (selecting); a release of a button whose press it got always goes to it.
 * dclick: Intuition's DoubleClick() says this press followed the last one
 * in time. *n gets the report's length (out: at most 32 bytes). */
int vti_button(vti_mouse *m, const vt_term *t, int btn, int down, int x, int y, int in,
               int mods, int selecting, int dclick, vt_u8 *out, int *n);

/* The pointer moved to cell x, y: the program's motion report (?1002 while
 * a reported button is down, ?1003 always), once per cell. Returns the
 * report's length in out, 0 for none. */
int vti_motion(vti_mouse *m, const vt_term *t, int x, int y, int mods, vt_u8 *out);

/* 1 while the program wants pointer moves (the window must report them):
 * ?1003, or ?1002 with a reported button down. */
int vti_wants_motion(const vti_mouse *m, const vt_term *t);

/* The word around cell x of row y (vt_row numbering, below 0 the
 * scrollback): *x0 .. *x1 inclusive. A word is a run of letters, digits and
 * the path and URL characters -#%&+,./=?@\_~: ; a run of blanks is one too,
 * any other character stands alone. 0 when the row does not exist. */
int vti_word(const vt_term *t, int x, int y, int *x0, int *x1);

/* The logical line row y belongs to (rows a wrap joined): *y0 .. *y1. */
void vti_line(const vt_term *t, int y, int *y0, int *y1);

/* Shift+PgUp / PgDn: 1 when they move the window's scrollback (the main
 * screen, no mouse mode), 0 when they belong to the program (terminfo's
 * kPRV / kNXT: the alternate screen has no scrollback of its own, and a
 * program that took the mouse runs full screen). */
int vti_page_keys_scroll(const vt_term *t);

/* A pasted character: 0 when it must be dropped. Inside bracketed paste
 * (?2004) only text, Tab and line breaks go through: ESC (which could end
 * the brackets early with ESC [ 201 ~ and type commands) and the other
 * C0 / C1 controls do not. */
int vti_paste_keeps(const vt_term *t, unsigned long ch);

/* The rows a selection change has to repaint (W42): a selection is on or off
 * (on), from cell ax, ay to bx, by (any order; rows absolute, one number
 * line for the old and the new). Row by row the selected span of the old
 * and the new differ only between the ends that moved; a drag step that
 * moves one end by a cell touches one or two rows, not the whole selection.
 * 1 and *y0 .. *y1 (inclusive) when any row differs, 0 when none does. */
int vti_sel_dirty(int on_old, long ax, long ay, long bx, long by,
                  int on_new, long cx, long cy, long dx, long dy, long *y0, long *y1);

/* A scrollback view that moves from old_view to new_view lines back, of a window of `rows` text rows:
 * 1 when the picture can be carried by one blit and only the exposed rows drawn, 0 when all of it must be
 * drawn again. Then *n is the scroll (rows, positive = the text moves up, as vr_scroll's n: scrolling back
 * moves the text down, so n < 0) and *y0 .. *y1 (exclusive) the screen rows to draw. 0 when either end is
 * the live grid (its double-size rows and cursor are not the scrollback's), when the screen is stale (live
 * output reached the grid while the view was back), and when the move is a screenful or more. */
int vti_view_scroll(int old_view, int new_view, int rows, int stale, int *n, int *y0, int *y1);

/* 1 when a change to the cells x0 <= x < x1, y0 <= y < y1 of the visible grid touches a selected cell:
 * the selection (on, from ax, ay to bx, by in absolute rows, any order of ends) must go, as xterm drops
 * it when a write or an erase (ESC[2J, ED, EL, ECH, DCH) reaches it. base is vt_lines_scrolled. */
int vti_sel_hit(int on, long ax, long ay, long bx, long by, long base, int x0, int y0, int x1, int y1);

/* The same for a scroll of the rows top <= y < bot by n (down when n < 0) of a grid of `rows`: 1 when
 * the selection must go. A scroll of the whole screen that feeds the scrollback (base_gain, how far
 * vt_lines_scrolled rose, equals n) leaves it alone: the lines keep their absolute rows. A region, the
 * alternate screen and a scroll down lose or move text under it. */
int vti_sel_scroll_hit(int on, long ax, long ay, long bx, long by, long base, int top, int bot,
                       int rows, int n, long base_gain);

#endif
