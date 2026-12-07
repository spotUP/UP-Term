/* vtengine -- a terminal engine with three personalities.
 *
 * Bytes go in through vt_write(); the engine keeps a grid of Unicode cells
 * and tells the renderer what changed through callbacks (damage, scroll).
 * Replies the host must send back (DSR, DA, the Amiga window status report)
 * go out through the reply callback. Keys are encoded with vt_encode_key(),
 * because what a cursor key sends depends on the personality and on modes
 * the host set (DECCKM).
 *
 * Portable C89 without OS calls: it runs in the host test suites and on a
 * plain 68000 inside DCTelnet. Memory comes from VT_MALLOC / VT_FREE, which
 * an Amiga build points at AllocVec / FreeVec.
 */
#ifndef VTENGINE_H
#define VTENGINE_H

typedef unsigned char  vt_u8;
typedef unsigned short vt_u16;
typedef unsigned long  vt_u32;

enum vt_personality {
    VT_XTERM = 0,   /* what Unix ports expect; UTF-8 */
    VT_AMIGA = 1,   /* the ROM console.device dialect; Latin-1 */
    VT_PCANSI = 2   /* ANSI.SYS / BBS art; CP437 */
};

/* Colours in a cell. 0-255 index a palette: ANSI colours for xterm and
 * pcansi, screen pens for amiga. VT_COLOR_DEFAULT is the personality's
 * default; VT_COLOR_RGB | 0xRRGGBB is a direct colour (SGR 38;2), kept at
 * full 24 bits so a true-colour screen can show it exactly. */
typedef vt_u32 vt_color;
#define VT_COLOR_DEFAULT 0x0100
/* vt_resolve_colors only: the default background, so that it stays itself
 * when inverse swaps it into the foreground (the default foreground is
 * VT_COLOR_DEFAULT). */
#define VT_COLOR_DEFAULT_BG 0x0101
#define VT_COLOR_RGB     0x01000000UL
#define VT_RGB(r, g, b) (vt_color)(VT_COLOR_RGB | ((vt_u32)((r) & 0xFF) << 16) | \
                                    ((vt_u32)((g) & 0xFF) << 8) | (vt_u32)((b) & 0xFF))
#define VT_RGB_OF(c) ((vt_u32)(c) & 0xFFFFFFUL) /* 0xRRGGBB of a VT_COLOR_RGB colour */

#define VT_ATTR_BOLD      0x01
#define VT_ATTR_FAINT     0x02
#define VT_ATTR_ITALIC    0x04
#define VT_ATTR_UNDERLINE 0x08
#define VT_ATTR_BLINK     0x10
#define VT_ATTR_INVERSE   0x20
#define VT_ATTR_CONCEAL   0x40
#define VT_ATTR_STRIKE    0x80
#define VT_ATTR_OVERLINE  0x0100  /* SGR 53 */
#define VT_ATTR_RAPID     0x0200  /* SGR 6: with BLINK, the fast rate */
#define VT_ATTR_SUPER     0x0400  /* SGR 73 */
#define VT_ATTR_SUB       0x0800  /* SGR 74 */
#define VT_ATTR_FRAMED    0x1000  /* SGR 51 */
#define VT_ATTR_ENCIRCLED 0x2000  /* SGR 52 */
typedef vt_u16 vt_attr;

/* vt_cell.deco: the underline's style (with VT_ATTR_UNDERLINE set) and an
 * ideogram line (SGR 60-64), which ECMA-48 draws beside or over the text. */
#define VT_DECO_UL_MASK   0x07
#define VT_UL_SINGLE      1       /* SGR 4, 4:1 */
#define VT_UL_DOUBLE      2       /* SGR 21, 4:2 */
#define VT_UL_CURLY       3       /* 4:3 */
#define VT_UL_DOTTED      4       /* 4:4 */
#define VT_UL_DASHED      5       /* 4:5 */
#define VT_DECO_IDEO_SHIFT 3
#define VT_DECO_IDEO_MASK 0x38
#define VT_IDEO_UNDERLINE        1 /* SGR 60 */
#define VT_IDEO_DOUBLE_UNDERLINE 2 /* SGR 61 */
#define VT_IDEO_OVERLINE         3 /* SGR 62 */
#define VT_IDEO_DOUBLE_OVERLINE  4 /* SGR 63 */
#define VT_IDEO_STRESS           5 /* SGR 64 */

typedef struct vt_cell {
    vt_color fg, bg; /* see VT_COLOR_* */
    vt_u16 ch;      /* Unicode code point (BMP); 0x20 for blank; in
                     * VT_CLUSTER_FIRST..LAST an entry of the terminal's
                     * cluster table (vt_cell_text) */
    vt_attr attr;   /* VT_ATTR_* */
    vt_u8  width;   /* 1; 2 for the first cell of a wide glyph, 0 for its second */
    vt_u8  deco;    /* VT_DECO_*: underline style, ideogram line */
    vt_u8  ext;     /* 0, or 1 + an entry of the terminal's rare styles:
                     * underline colour and font (vt_cell_underline_color,
                     * vt_cell_font) */
    vt_u8  pad;     /* VT_CELL_IMAGE, VT_CELL_UNDER, else 0 */
} vt_cell;
/* vt_cell.pad: the cell shows a tile of an image placed on its row
 * (vt_row_image) over its text. A sixel blanks the cell's text; a kitty
 * picture (z >= 0) keeps it, drawn first and seen through the picture's
 * translucent pixels (O6). Erasing the cell rewrites it whole; text written
 * into a sixel's cell takes its place, but not into a kitty z >= 0 cell
 * (VT_CELL_FRONT), where the picture stays over the new glyph (D12). */
#define VT_CELL_IMAGE 0x01
/* vt_cell.pad: a kitty picture placed with z < 0 lies under the cell's
 * text (K30). The text stays and keeps the bit when it is rewritten or
 * erased; draw the background, then the picture, then the glyph. */
#define VT_CELL_UNDER 0x02
/* vt_cell.pad: set with VT_CELL_IMAGE on the cells of a kitty picture with
 * z >= 0: text written into the cell keeps both bits (the picture stays over
 * it, D12). A sixel's cells carry VT_CELL_IMAGE alone. */
#define VT_CELL_FRONT 0x04

/* A cell's ch in U+D800..U+DFFF (the surrogates, which are never a
 * character of their own) is not a character: it names an entry of the
 * terminal's cluster table, which holds a character beyond the BMP (emoji,
 * CJK Extension B, Nerd Font icons in plane 15), or any character with the
 * combining marks, variation selectors and joiners that followed it. The
 * cell stays 16 bytes. vt_cell_text gives the code points. */
#define VT_CLUSTER_FIRST 0xD800
#define VT_CLUSTER_LAST  0xDFFF
#define VT_CELL_IS_CLUSTER(c) (((c)->ch & 0xF800) == 0xD800)
#define VT_CLUSTER_CPS 6 /* code points a cell holds: the character and up to 5 marks */

/* Window-level requests the engine does not own itself (amiga personality). */
enum vt_layout {
    VT_LAYOUT_PAGE_LENGTH = 1, /* CSI n t: text lines */
    VT_LAYOUT_LINE_LENGTH,     /* CSI n u: columns */
    VT_LAYOUT_LEFT_OFFSET,     /* CSI n x: pixels */
    VT_LAYOUT_TOP_OFFSET,      /* CSI n y: pixels */
    VT_LAYOUT_COLUMNS          /* DECCOLM (?3, allowed by ?40): 80 or 132 columns */
};

/* ANSI music (PC-ANSI personality: CSI M / CSI N / CSI | ... SO): one
 * note. chz is the pitch in centi-Hz (26163 = middle C), 0 a rest; ms the
 * whole length, on_ms the part that sounds (articulation), the rest silent. */
typedef struct vt_note {
    vt_u32 chz;
    vt_u16 ms, on_ms;
} vt_note;
#define VT_MUSIC_NOTES 64 /* notes handed over in one music call at most */

typedef struct vt_callbacks {
    /* Cells x0 <= x < x1, y0 <= y < y1 of the visible grid changed. */
    void (*damage)(void *user, int x0, int y0, int x1, int y1);
    /* Rows top <= y < bottom moved up by n rows (down when n < 0), all
     * columns. The renderer fills the rows it vacates with the DEFAULT
     * background (as ScrollRaster does with the background pen); the engine
     * damages them afterwards only when they hold something else (a BCE
     * erase colour). All scrolls of one vt_write arrive as one call. When
     * this is NULL the engine damages the whole region instead. */
    void (*scroll)(void *user, int top, int bottom, int n);
    void (*reply)(void *user, const vt_u8 *buf, long len);
    void (*bell)(void *user);
    void (*title)(void *user, const char *utf8);
    /* A setting that changes the window's layout (see vt_layout); value is
     * the parameter, -1 when the sequence reset it to the default. */
    void (*layout)(void *user, int which, int value);
    /* A program changed the palette (OSC 4 / 104) or the default colours
     * (OSC 10-12 / 110-112): the renderer's pens are out of date. */
    void (*colors)(void *user);
    /* OSC 52: a program sets the clipboard -- len bytes, as the program
     * sent them (UTF-8 in a UTF-8 window), 0 to empty it. sel is the
     * selection parameter ("c", "p", "s0"... or ""). Only while
     * vt_set_clipboard_access allows writing (it does by default). */
    void (*clipboard_set)(void *user, const char *sel, const vt_u8 *data, long len);
    /* OSC 52 query: up to max bytes of the clipboard as UTF-8; the length.
     * Asked only while vt_set_clipboard_access allows reading (it does
     * not by default). */
    long (*clipboard_get)(void *user, vt_u8 *buf, long max);
    /* OSC 7: the shell's working directory, a file: URL as the program
     * sent it ("file://host/path", path percent-encoded). vt_cwd keeps it. */
    void (*cwd)(void *user, const char *uri);
    /* OSC 9 ; text (title "") and OSC 777 ; notify ; title ; body: a
     * program asks to tell the user something. UTF-8. */
    void (*notify)(void *user, const char *title, const char *body);
    /* ANSI music: n notes to play in order (a long string comes in several
     * calls). background: MB was given (MF / default 0). The host must not
     * block: the notes are queued and played while output goes on. */
    void (*music)(void *user, const vt_note *notes, int n, int background);
    /* RIPscrip level-9 block transfer (`!|9<ESC>` mode proto type res name): the BBS
     * is about to send (mode 0) or wants (mode 1) a file. The engine does no I/O and
     * does not touch the line: the host runs the transfer itself (the next bytes are
     * the protocol's, not RIP's) and saves the file through vt_set_download_sink.
     * name is the file name the BBS gave, reduced to a base name by the shared
     * sanitiser ("" when it gave none or only a path). Unset: the command is ignored. */
    /* call vt_feed_stop from here to take the rest of the stream (the protocol bytes that follow) */
    void (*rip_block)(void *user, int mode, int proto, int type, const char *name);
} vt_callbacks;

/* vt_modes() bits the host needs for input. */
#define VT_MODE_APP_CURSOR   0x0001 /* DECCKM */
#define VT_MODE_APP_KEYPAD   0x0002 /* DECKPAM */
#define VT_MODE_BRACKET_PASTE 0x0004
#define VT_MODE_MOUSE_X10    0x0008 /* ?9 */
#define VT_MODE_MOUSE_NORMAL 0x0010 /* ?1000 */
#define VT_MODE_MOUSE_BUTTON 0x0020 /* ?1002 */
#define VT_MODE_MOUSE_ANY    0x0040 /* ?1003 */
#define VT_MODE_MOUSE_SGR    0x0080 /* ?1006 */
#define VT_MODE_ALT_SCREEN   0x0100
#define VT_MODE_CURSOR_VISIBLE 0x0200
#define VT_MODE_NEWLINE      0x0400 /* LNM: LF also returns; Return sends CR LF */
#define VT_MODE_FOCUS        0x0800 /* ?1004 */
#define VT_MODE_SCREEN_REVERSE 0x1000 /* DECSCNM ?5: the whole screen in reverse video */
#define VT_MODE_CURSOR_BLINK 0x2000   /* ?12 (or a blinking DECSCUSR shape) */
#define VT_MODE_AUTOREPEAT   0x4000   /* ?8 DECARM: held keys repeat (default on) */
#define VT_MODE_REVERSE_WRAP 0x8000   /* ?45: BS at the left edge goes up a line */
#define VT_MODE_MOUSE_UTF8   0x10000  /* ?1005: mouse coordinates as UTF-8 */
#define VT_MODE_META_8BIT    0x20000  /* ?1034: Meta sets the 8th bit, no ESC prefix */
#define VT_MODE_SCHEME_UPDATES 0x40000 /* ?2031: report dark/light changes */
#define VT_MODE_APP_ESCAPE   0x80000  /* ?7727: the Escape key sends ESC O [ */
#define VT_MODE_SYNC         0x100000 /* ?2026: synchronized output -- a program is in the middle of
                                       * a frame; the host holds its drawing until this is reset (or a
                                       * moment has passed), so no half-updated screen is shown */
#define VT_MODE_ALT_SCROLL   0x200000 /* ?1007: the wheel on the alternate screen sends cursor keys */
#define VT_MODE_BACKSPACE_BS 0x400000 /* ?67 DECBKM: Backspace sends BS (^H), not DEL */
/* (0x400000-0x800000 free) */
#define VT_MODE_MOUSE_URXVT  0x1000000 /* ?1015: CSI Cb;Cx;Cy M in decimal */
#define VT_MODE_MOUSE_PIXELS 0x2000000 /* ?1016: the SGR form with pixel coordinates */
#define VT_MODE_IN_BAND_RESIZE 0x4000000 /* ?2048: vt_resize reports the size (a reply) */

typedef struct vt_term vt_term;

#ifdef VT_COUNT_ALLOC
/* Host tests only (built with -DVT_COUNT_ALLOC, tests/harness.c): the
 * engine's and the line editor's memory goes through these, which count
 * the bytes held, so a test can say what a window costs. */
void *vt_count_malloc(unsigned long n);
void vt_count_free(void *p);
extern long vt_count_live;   /* bytes held now */
extern long vt_count_blocks; /* blocks held now */
extern long vt_count_peak;   /* the most vt_count_live has been (a test may reset it) */
/* The bytes of packed lines (text and style runs, the format in
 * vtengine.c) the scrollback holds, without their headers and blocks. */
long vt_count_sb_payload(const vt_term *t);
extern long vt_count_fast_sgr; /* ESC [ m and ESC [ 3n m / 4n m taken by csi_fast's short form */
extern long vt_count_fast_esc; /* ESC ( B (G already B) taken by vt_feed's fast path */
#endif

vt_term *vt_new(int cols, int rows, int scrollback, const vt_callbacks *cb, void *user);
void     vt_free(vt_term *t);
void     vt_set_personality(vt_term *t, enum vt_personality p); /* also resets */
enum vt_personality vt_personality(const vt_term *t);
/* the global background pen a program set with SGR >n (a screen pen; 0: none, the window default) */
int      vt_global_bg(const vt_term *t);
/* How the xterm personality reads bytes (and encodes typed characters):
 * UTF-8 (the default); Latin-1 with 8-bit C1 controls, as Amiga Unix ports
 * (ixemul/libnix) write; or CP437 for programs drawing for an IBM font
 * (BitchX's logo and prefixes). A lone $9B is the 8-bit CSI in all three. */
enum vt_charset { VT_CS_UTF8 = 0, VT_CS_LATIN1 = 1, VT_CS_CP437 = 2 };
void     vt_set_charset(vt_term *t, enum vt_charset cs);
/* ONLCR: a received LF also returns the carriage, as a Unix tty's output
 * does by default (the host's AmigaDOS programs end lines with a bare LF).
 * Unlike LNM (CSI 20 h) it does not change what Return sends. */
void     vt_set_onlcr(vt_term *t, int on);
/* ANSI music (PC-ANSI personality only): on by default. Off, the music
 * string is still swallowed (it never prints), the callback is not called. */
void     vt_set_music(vt_term *t, int on);
/* The Paula period that plays chz (centi-Hz) from a wave_len byte sample
 * (PAL clock 3546895 Hz), clamped to 124..65535; 0 for a rest. */
vt_u16   vt_note_period(vt_u32 chz, int wave_len);
/* Reflow on resize, as modern terminals and the ROM console's
 * character-mapped units do: vt_resize joins the rows a wrap linked into
 * logical lines and wraps them again at the new width, the cursor staying
 * on its character. Where the personality keeps a scrollback it is laid
 * out with the screen as one text (a line that began in the scrollback
 * joins its rest), the screen is the bottom of it, and a taller window
 * brings rows back down from the scrollback. The alternate screen is cut
 * or padded (its program redraws). Off by default (rows are cut or padded,
 * as xterm does); a setting of the host, so vt_reset leaves it. */
void     vt_set_reflow(vt_term *t, int on);
/* Backspace's default for the xterm personality: 1 BS (^H), 0 DEL (^?, the
 * default). The ?67 (DECBKM) a program sets changes it until RIS, which
 * returns to this. A remote host whose terminfo says kbs=^H wants 1. */
void     vt_set_backspace_bs(vt_term *t, int bs);
/* AmigaShell keys (on by default): Shift+Left / Right send Home / End (CSI H /
 * F, or SS3 H / F under DECCKM) instead of xterm's CSI 1;2D / 1;2C, so a
 * shell or editor that knows Home / End gets the line's start / end. Off
 * for programs that use the xterm forms (nvim, tmux). A setting of the host,
 * so vt_reset leaves it. */
void     vt_set_amiga_keys(vt_term *t, int on);
void     vt_reset(vt_term *t);  /* RIS */
void     vt_write(vt_term *t, const vt_u8 *buf, long len);
/* Frame-paced output: vt_feed changes the grid without telling the
 * renderer; vt_flush then sends everything changed since, as one batch
 * (all scrolls in between become one scroll call). vt_write = both. */
void     vt_feed(vt_term *t, const vt_u8 *buf, long len);
void     vt_flush(vt_term *t);
void     vt_resize(vt_term *t, int cols, int rows);

int      vt_cols(const vt_term *t);
int      vt_rows(const vt_term *t);
/* row >= 0: the visible grid; row < 0: scrollback, -1 the newest line.
 * NULL outside. *ncells gets how many cells the row holds: vt_cols() for the
 * grid, the width at the time for a scrollback line. The scrollback keeps
 * its lines packed (text and style runs) and decodes one into cells when
 * asked: such a pointer stays good until three other scrollback rows have
 * been asked for, or the next write (NULL when there was no memory to
 * decode it in). */
const vt_cell *vt_row(const vt_term *t, int row, int *ncells);
/* How many of the row's cells may hold something: from this column on
 * they are default blanks (a space, default colours, no attribute) since
 * the line was last cleared. A renderer need not look at them one by one. */
int vt_row_used(const vt_term *t, int row);
int      vt_row_wrapped(const vt_term *t, int row); /* continues on the next row */
/* DEC line size of grid row `row` (ESC # 3/4/5/6): the row shows its first
 * half of the columns at twice the width, and for the height halves the
 * top or bottom half of glyphs twice as tall. */
#define VT_LINE_DOUBLE_WIDTH  1
#define VT_LINE_DOUBLE_TOP    2
#define VT_LINE_DOUBLE_BOTTOM 3
int      vt_row_size(const vt_term *t, int row);
int      vt_scrollback_lines(const vt_term *t);
/* A new scrollback size (0: none): the newest lines it can hold stay, the
 * older ones go. 0 when there was no memory for it (nothing changed). */
int      vt_set_scrollback(vt_term *t, int lines);
/* The scrollback's size in lines (what vt_new / vt_set_scrollback gave it). */
int      vt_scrollback_size(const vt_term *t);
/* Every scrollback line gone (Edit > Clear scrollback; xterm's ED 3). */
void     vt_clear_scrollback(vt_term *t);
/* Lines that have scrolled off the top of the primary screen since vt_new:
 * grid row y + vt_lines_scrolled() names a line for good (a selection
 * stays on its text while output scrolls). */
long     vt_lines_scrolled(const vt_term *t);
/* Synchronized-output frames (?2026 set, then reset) ended since vt_new: a
 * host whose count moved since its last flush has a whole frame to show,
 * and may compose it off screen and show it at once (W-T3). */
long     vt_sync_frames(const vt_term *t);
/* 1 when the next flush draws every row of the screen again (output that scrolled a screenful or more since the
 * last flush: nothing left on screen to move, pend_scroll). A host that draws that in place shows the new page
 * sweeping down the window from the top, frame after frame of a listing; composed, it appears at once. */
int vt_full_pending(const vt_term *t);
/* Rows the next flush still has to scroll and the height of the region they move in (0 and 0: none
 * pending). A host that wants every line to scroll through (scroll-mode = lines) flushes before the
 * pending scroll reaches the region's height: past it pend_scroll gives up the blit and redraws. */
int vt_scroll_pending(const vt_term *t, int *height);
/* scroll-mode = pages: a pending scroll of the whole screen becomes a redraw of every row, so the next flush is
 * vt_full_pending and a host composes the new screenful off screen (one copy) instead of blitting the old rows
 * up and drawing the new ones in place from mid-window down. A scroll region smaller than the screen keeps
 * its blit. */
void vt_scroll_as_redraw(vt_term *t);
void     vt_cursor(const vt_term *t, int *x, int *y);
/* 1 while the cursor waits on the last column for the next character to
 * wrap it (xterm's deferred wrap): logically it stands one cell further. */
int      vt_wrap_pending(const vt_term *t);
vt_u32   vt_modes(const vt_term *t);
const char *vt_title(const vt_term *t);
/* The title the host's window already shows (its open string), so CSI 22 t
 * pushes it and CSI 23 t brings it back; no title callback. */
void     vt_set_title(vt_term *t, const char *s);
/* Amiga raw input event classes the host asked for (CSI n {), bit n. */
vt_u32   vt_raw_events(const vt_term *t);

/* The text of a selection from (ax, ay) to (bx, by) inclusive, in reading
 * order (rows below 0 are scrollback, as for vt_row). Trailing blanks of a
 * line are dropped and lines end with '\n', except a line that wrapped into
 * the next: selecting a wrapped paragraph gives it back as one line.
 * Written as UTF-8, NUL-terminated; returns the length (at most max - 1).
 * With out NULL (max ignored) nothing is written and the return is the
 * length the whole text needs, without the NUL: size the buffer with it. */
long     vt_copy_text(const vt_term *t, int ax, int ay, int bx, int by, char *out, long max);

/* The visible screen as text, one line per row (a wrapped row stays its own line, unlike
 * vt_copy_text), trailing blanks cut, every row ends with '\n' (blank rows too). UTF-8,
 * NUL-terminated; returns the length (at most max - 1); out NULL: the length needed. */
long     vt_screen_text(const vt_term *t, char *out, long max);

/* The code points of a cell (from vt_row): its character, then the marks
 * that combine with it, at most VT_CLUSTER_CPS. Returns how many (1 for
 * every cell outside the cluster range). */
int      vt_cell_text(const vt_term *t, const vt_cell *c, vt_u32 *cp);
/* The cell's character alone (a cluster's first code point). */
vt_u32   vt_cell_char(const vt_term *t, const vt_cell *c);
/* The cell's code points as UTF-8 into out (VT_CELL_UTF8_MAX bytes at
 * most, not terminated); returns the byte count. */
#define VT_CELL_UTF8_MAX (4 * VT_CLUSTER_CPS)
int      vt_cell_utf8(const vt_term *t, const vt_cell *c, char *out);

/* vt_find: what vt_row returns when nothing matched. Below any real row. */
#define VT_ROW_NONE (-1000000L)
/* Search the grid and the scrollback for the ASCII-case-insensitive substring
 * `q`, oldest line first, starting at row `from` (a vt_row number: below 0
 * the scrollback, -1 its newest line; 0..rows-1 the grid). Returns the row
 * the match starts in, or VT_ROW_NONE. The scan stops at the newest line, so
 * repeating a search means calling again with the row after the last hit and
 * wrapping to the oldest yourself.
 * A line the terminal wrapped is searched as one line, so a query can cross a
 * wrap. A logical line longer than VT_FIND_MAX is searched to that many
 * bytes. Only ASCII A-Z fold: PETSCII and non-ASCII case are compared as
 * they are. */
#define VT_FIND_MAX 4096
/* The query itself is a short line of typing, not a screenful of text: the
 * window's find prompt keeps one of these, the console one for "find next". */
#define VT_FIND_QUERY_MAX 256
long     vt_find(const vt_term *t, const char *q, long from);

/* How many sequences were parsed but not acted on since vt_new, and the
 * distinct kinds (up to 16 are kept) with their counts, as text: "C ?12h"
 * a CSI, "E x" an ESC, "M 1005" a DEC mode, "S 58" an SGR value, "O 11" an
 * OSC, "D 0" / "X 0" a DCS / other string. Unused slots are NULL. */
long     vt_unhandled(const vt_term *t, const char **kinds, long *counts, int max);

/* Images (DEC sixel, DCS P1;P2;P3 q ... ST). vt_images: how many are
 * alive (on the screen or in the scrollback); 0 means there is nothing to
 * draw, which is all a renderer needs to test per frame. */
int      vt_images(const vt_term *t);
typedef struct vt_image_view {
    const vt_u8 *pix;   /* w x h indices into pal, row after row */
    int w, h;
    int dh;             /* the rows the picture shows: h, or fewer/more for a RIP canvas fitted to the screen's pixel aspect (output row r takes picture row vt_scale_row(r, h, dh)) */
    const vt_u32 *pal;  /* 0xRRGGBB; entry 0 is the pixels the image left
                         * unset when bg0 is 1: draw them in the default
                         * background; with bg0 0 it is a real colour */
    int npal;
    int fmt;            /* 0 pix holds indices into pal; 1 it holds w x h x 4 bytes R G B A (pal, npal unused) */
    int opaque;         /* fmt 1: no pixel has an alpha below 255 */
    const vt_u8 *rgb;   /* fmt 0: w x h x 3 bytes R G B, the picture's own colours (vt_set_image_rgb_copy was on when it was made); 0 none */
    int exact;          /* kitty fmt 0: pal holds the picture's own colours (255 or fewer) or 255 cut from them, undithered; 0 a cube cut */
    int kitty;          /* a kitty picture: its index 0 (fmt 0) is transparent, draw nothing there; sixel: the background */
    int cw, ch;         /* the cell size the image was placed with */
    int col0;           /* the grid column of the image's left edge on this
                         * row (negative when a reflow split the image) */
    int px0, py0;       /* the image starts px0 pixels into its first cell
                         * column and py0 into its first cell row (kitty X=, Y=) */
    int py;             /* the image's pixel row at the top of this row
                         * (negative on the first row when py0 > 0) */
    long serial;        /* different for every image (a pen cache's key) */
    long z;             /* kitty's z= (0 for a sixel): below 0 the image is
                         * under the text, in the VT_CELL_UNDER cells */
    int bg0;            /* 1: index 0 means unset, draw the default background (sixel); 0: index 0 is a real palette colour (RIP) or transparent (kitty, see kitty) */
} vt_image_view;
/* The i-th image on row `row` (vt_row's numbering), in draw order: by z,
 * then kitty i=, then the oldest first, so drawing them in order puts the
 * top one last. Draw a tile with z >= 0 only in the row's VT_CELL_IMAGE
 * cells, one with z < 0 only in its VT_CELL_UNDER cells, under the text
 * (with z <= -1073741824 only in the cells with the default background).
 * 0 when there is no i-th. */
int      vt_row_image(const vt_term *t, int row, int i, vt_image_view *v);
/* Kitty graphics (APC G ... ST): raw RGB / RGBA (f=24, 32), o=z, chunks,
 * a=t T p d q, replies, become the same images. A PNG (f=100) needs the
 * host: it sets a decoder that turns the file's bytes into w x h pixels
 * 0xAARRGGBB in a buffer it owns (return 0 on a bad file), and the
 * function that frees that buffer. Without one, f=100 answers an error. */
typedef int (*vt_image_decoder)(const vt_u8 *data, long n, vt_u32 **argb, int *w, int *h);
typedef void (*vt_image_release)(vt_u32 *argb);
void     vt_set_image_decoder(vt_term *t, vt_image_decoder decode, vt_image_release release);
/* Kitty t=f / t=t: the engine has no OS calls, the host reads. read(path, offset,
 * size, &buf, &n): size 0 is "to the end"; return 1 with a host-owned buffer of n
 * bytes (freed through the release function given to vt_set_image_decoder, which
 * must be set too), or 0. unlink(path) removes a t=t file after a good read; the
 * engine calls it only for a path containing "tty-graphics-protocol", never for
 * t=f; the host decides whether the place is a temp place. Any failure, no reader
 * or no release function answers EBADF. t=s answers EBADF always. */
typedef int (*vt_file_reader)(const char *path, long offset, long size, vt_u8 **buf, long *n);
typedef int (*vt_file_unlinker)(const char *path);
/* iTerm2 OSC 1337 File= with inline=0 is a file to keep. The engine sanitises <name>
 * (base name only, no '/' or ':') and <host>, drops a file over 4 MB (and tells the
 * host through notify) and does no I/O itself. host NULL or "" is "local".
 * Preferred sink: vt_dl_sink hands the host the sanitised host and the sanitised name
 * SEPARATELY, so the host builds the path (the engine knows no directory layout).
 * Return 1 when saved. Set with vt_set_download_sink. */
typedef int (*vt_dl_sink)(const char *host, const char *name, const vt_u8 *data, long len);
void     vt_set_download_sink(vt_term *t, vt_dl_sink sink, const char *host);
/* The sanitised <host> folder the download sink gets: "local" when none. */
const char *vt_download_host(const vt_term *t);
/* Older writer: path is the relative "<host>/<name>" (no root; the host adds it). Used
 * only while no sink is set. Without a sink or a writer the file is dropped. */
typedef int (*vt_file_writer)(const char *path, const vt_u8 *data, long n);
void     vt_set_download(vt_term *t, vt_file_writer write, const char *host);
void     vt_set_file_reader(vt_term *t, vt_file_reader read, vt_file_unlinker unlink_file);
/* The largest sixel image, in pixels, and the memory all images share. */
#define VT_SIXEL_MAX_W 1024
#define VT_SIXEL_MAX_H 1024
#define VT_IMAGE_MEMORY (2048L * 1024L)
/* Animation frames (kitty a=f) have their own budget, on top of VT_IMAGE_MEMORY (D15). */
#define VT_ANIM_MEMORY (2048L * 1024L)
#define VT_ANIM_FRAMES 128 /* frames of one picture, the root included */

/* The palette indices a cell draws with, for this personality: default
 * colours, bold-as-bright (pcansi, and xterm for colours 0-7), iCE blink,
 * faint, inverse (the cell's, XOR the screen's DECSCNM) and conceal all
 * resolved. RGB colours pass through unchanged. Faint (SGR 2) makes any
 * text colour an RGB one halfway to the background (xterm, pcansi; the
 * amiga personality keeps its pens: 7 and 15 become pen 2). */
void     vt_resolve_colors(const vt_term *t, const vt_cell *c, vt_color *fg, vt_color *bg);
/* The colour of the cell's underline (SGR 58), VT_COLOR_DEFAULT when it
 * follows the text; and its font, 0 primary, 1-9 SGR 11-19, 10 Fraktur (20). */
vt_color vt_cell_underline_color(const vt_term *t, const vt_cell *c);
int      vt_cell_font(const vt_term *t, const vt_cell *c);

/* Colours as programs query and set them (OSC 4, 10-12): 0xRRGGBB of
 * palette entry i (xterm's 16 + 6x6x6 cube + 24 greys, or what OSC 4 set),
 * and of the default text (0), background (1) and cursor (2) colours. The
 * host tells the engine the defaults it draws with; OSC 10-12 override. */
vt_u32   vt_palette_rgb(const vt_term *t, int i);
/* The xterm 256-colour index (16..255: the 6x6x6 cube or the grey ramp)
 * nearest to 0xRRGGBB, for screens that cannot show every colour. */
int      vt_rgb_to_256(vt_u32 rgb);
void     vt_set_default_colors(vt_term *t, vt_u32 fg, vt_u32 bg, vt_u32 cursor);
vt_u32   vt_default_color(const vt_term *t, int which);
/* The host's own palette (a profile default): entry i becomes 0xRRGGBB,
 * as OSC 4 does it from a program. The colours callback fires. */
void     vt_set_palette(vt_term *t, int i, vt_u32 rgb);
/* Entry i back to xterm's table (a theme or profile without it). The
 * colours callback fires. */
void     vt_clear_palette(vt_term *t, int i);
/* xterm SGR 1: the bright colours 8-15 for the default 0-7 (on, as xterm
 * draws it) or the plain colours; the bold font style stays either way. A
 * host setting, so vt_reset leaves it. */
void     vt_set_bold_bright(vt_term *t, int on);
/* ?12 from the host: a profile's cursor-blink default, overridable by the
 * programs' ?12 like anything else. A blinking DECSCUSR shape blinks alone. */
void     vt_set_cursor_blink(vt_term *t, int on);
/* ?5 (DECSCNM) from the host: the whole screen in reverse video, until
 * turned off or a program sets it. The host redraws. */
void     vt_screen_reverse(vt_term *t, int on);
/* The cell size in pixels, for the size reports programs ask for (CSI 14t,
 * 16t). */
void     vt_set_cell_pixels(vt_term *t, int w, int h);
/* RIPscrip (engine/rip.h, rip_vt.c). vt_set_rip(t, 0) is off, 1 is On (RIP is active at
 * once), 2 is Auto (inactive until the host sends ESC [ ! / ESC [ 0 !, or a complete line
 * that starts with `!|` parses as valid RIP; a line that fails the parse is plain text,
 * unchanged). On->Auto keeps active=1 by design; a fresh inactive Auto is vt_set_rip(t,0) then
 * vt_set_rip(t,2). In both modes ESC [ ! and ESC [ 0 ! answer RIPSCRIP015410, ESC [ 1 ! turns
 * RIP off, ESC [ 2 ! on, and with RIP active the
 * `!|` command lines of the stream draw on a 640 x 350 canvas, an image under the text
 * (z -1) at the top left. 0 (the default) leaves vt_feed byte for byte as without RIP.
 * vt_rip_commands: the commands the parser handed on since RIP was set (the reachability
 * sentinel). Needs the cell size (vt_set_cell_pixels) before the canvas is placed. */
void vt_set_rip(vt_term *t, int on);
/* 1 when RIP is active (Auto has switched on, or On and not turned off by ESC [ 1 !), else 0. */
int vt_rip_active(const vt_term *t);
long vt_rip_commands(const vt_term *t);
/* The canvas area changed since the last call (union of all drawing, in canvas pixels; *x1, *y1
 * exclusive), so a host redraws that part and not the whole picture. Returns 1 and the rect, or 0
 * with all four outputs zeroed when nothing changed (also when RIP is off). The whole canvas
 * (0, 0, 640, 350) after the canvas was built or its tiles re-anchored on the text grid (text
 * moved). Clears on take. Any output pointer may be NULL. */
int vt_rip_take_dirty(vt_term *t, int *x0, int *y0, int *x1, int *y1);
/* Icons (1I) loaded through vt_set_file_reader and drawn since start (sentinel). The file name
 * handed to the reader is the sanitised name alone, no directory; the host resolves it. The
 * image release function (vt_set_image_decoder) must be set too, as for kitty t=f. */
long vt_rip_icons(const vt_term *t);
/* Level-9 block transfers (9<ESC>) handed to the host's rip_block callback since RIP was set
 * (sentinel). */
long vt_rip_blocks(const vt_term *t);
/* Take the rest of the stream: call from inside a callback (cb.rip_block) during vt_feed. vt_feed
 * returns after the byte that ended the current RIP command; the bytes after it are not parsed or
 * drawn, the host owns them. Only a RIP command can be stopped at (RIP set up through vt_set_rip);
 * without RIP vt_feed reads the whole buffer. vt_fed: bytes of the last vt_feed buffer consumed
 * (== len unless stopped). */
void vt_feed_stop(vt_term *t);
long vt_fed(const vt_term *t);
/* RIP text font option (RIP-3b): 0 draws every BGI font with the 8x8 bitmap (the default), 1 draws
 * font styles 1..4 (triplex, small, sans-serif, gothic) as Hershey strokes. Call after vt_set_rip(t, 1);
 * it is kept across the canvas being rebuilt. vt_rip_stroke_glyphs: stroke glyphs drawn (sentinel). */
void vt_set_rip_stroke(vt_term *t, int stroke);
long vt_rip_stroke_glyphs(void);
long vt_rip_gput_calls(void); /* sentinel: per-pixel RIP writes so far */
/* RIP mouse fields and buttons (1M, 1U; rip_mouse.c). A left press at px, py (pixels from the text
 * area's top left, as vt_encode_mouse_px takes them) over a field gives the field's host command
 * with ^x, backquote and $VAR$ expanded into out (VT_RIP_OUT_MAX bytes at most) and returns its
 * length; 0 when RIP is off, nothing is hit or the command is empty (the click is then not the
 * RIP's). A field with the clear flag first resets the text window and the canvas (`*`).
 * The last defined field holding the point wins. vt_rip_key does the same for a button's hotkey:
 * key is the character the key made (letters match in either case). Same return and out. */
#define VT_RIP_OUT_MAX 128
int  vt_rip_click(vt_term *t, int px, int py, vt_u8 *out);
int  vt_rip_key(vt_term *t, int key, vt_u8 *out);
/* the fields defined: the reachability sentinel of the mouse path */
long vt_rip_mouse_fields(const vt_term *t);
/* IMAGE-ASPECT-HIRES: the screen's pixel in ticks (DisplayInfo Resolution, 44x22 on 640x256 hires: twice as
 * tall as wide). A kitty picture placed without both cell counts is scaled so its source pixels keep their
 * look: the height shrinks by rx/ry. 0 or equal: square pixels, nothing changes. */
void     vt_set_pixel_aspect(vt_term *t, int rx, int ry);
/* h screen rows of a picture on pixels rx wide by ry tall, rounded to nearest (half up), at least 1;
 * h unchanged when the pixels are square or unknown. */
int      vt_aspect_rows(int h, int rx, int ry);
int      vt_scale_row(int r, int h, int dh);
/* How many colours the screen can show at once (16 pens on a 4-plane AGA
 * screen, 256 on a card): what XTGETTCAP colors (and Co) answers, so a
 * program can pick its palette -- xterm defines that query ("XTGETTCAP",
 * ctlseqs.txt: DCS + q Pt ST). 0: not told, the terminfo entry's 256. A host
 * setting; vt_reset leaves it. */
void     vt_set_screen_colors(vt_term *t, int n);
/* DECSCUSR: 0/1 blinking block, 2 block, 3 blinking underline, 4 underline,
 * 5 blinking bar, 6 bar. */
int      vt_cursor_style(const vt_term *t);
/* The DECSCUSR default the host wants before the first output (a profile);
 * a program's DECSCUSR still overrides it. */
void     vt_set_cursor_style(vt_term *t, int style);

/* What OSC 52 may do with the host's clipboard: write (VT_CLIP_WRITE, the
 * default -- kitty, foot, WezTerm allow it) and read (VT_CLIP_READ, off by
 * default: a remote program reading what the user copied is a leak, which
 * is why xterm's disallowedWindowOps has it). A host setting (the profile's
 * program-clipboard); vt_reset leaves it. A set larger than VT_CLIP_MAX
 * bytes is dropped whole; a query answers at most VT_CLIP_QUERY_MAX. */
#define VT_CLIP_WRITE 1
#define VT_CLIP_READ  2
#define VT_CLIP_MAX       1048576L
#define VT_CLIP_QUERY_MAX 65536L
void     vt_set_clipboard_access(vt_term *t, int bits);

/* OSC 7: the last working directory a program reported (a file: URL), ""
 * when none since vt_new or RIS. */
const char *vt_cwd(const vt_term *t);

/* The command line of the last OSC 133;C that carried cmdline_url= (percent-
 * decoded) or cmdline= (raw), "" when none; cleared by 133;A and 133;D. At
 * most 255 bytes: a longer one is dropped whole. */
const char *vt_command(const vt_term *t);
/* OSC 8: the URI of the hyperlink the cell is part of, NULL when none. The
 * pointer stays valid while a cell shows the link. Cells keep links through
 * their rare-style index (vt_cell.ext), so a cell is no bigger for it. */
#define VT_URI_MAX 4096 /* a longer OSC 7 / OSC 8 string is dropped */
const char *vt_cell_link(const vt_term *t, const vt_cell *c);
/* OSC 133 (FinalTerm semantic prompts): what started on a line -- the
 * prompt (A), the command typed (B), its output (C), its end (D). */
#define VT_MARK_PROMPT  1
#define VT_MARK_COMMAND 2
#define VT_MARK_OUTPUT  4
#define VT_MARK_DONE    8
int      vt_row_marks(const vt_term *t, int row); /* row as for vt_row; 0 outside */
/* The nearest row after (dir 1) or before (dir -1) row `from` whose marks
 * include `mark`, through the scrollback and the grid; VT_ROW_NONE. */
long     vt_find_mark(const vt_term *t, long from, int dir, int mark);

/* The CP437 code points of bytes 0x80-0xFF (pcansi decodes with it). */
const vt_u16 *vt_cp437_table(void);

/* Keys. key is a Unicode character, or one of VT_KEY_*. */
enum vt_key {
    VT_KEY_UP = 0x110000, VT_KEY_DOWN, VT_KEY_RIGHT, VT_KEY_LEFT,
    VT_KEY_HOME, VT_KEY_END, VT_KEY_INSERT, VT_KEY_DELETE,
    VT_KEY_PAGE_UP, VT_KEY_PAGE_DOWN, VT_KEY_HELP,
    VT_KEY_F1, VT_KEY_F2, VT_KEY_F3, VT_KEY_F4, VT_KEY_F5, VT_KEY_F6,
    VT_KEY_F7, VT_KEY_F8, VT_KEY_F9, VT_KEY_F10, VT_KEY_F11, VT_KEY_F12,
    VT_KEY_RETURN, VT_KEY_BACKSPACE, VT_KEY_TAB, VT_KEY_ESCAPE,
    VT_KEY_KP_ENTER,
    /* numeric keypad: characters normally, SS3 codes in DECKPAM (xterm) */
    VT_KEY_KP_0, VT_KEY_KP_1, VT_KEY_KP_2, VT_KEY_KP_3, VT_KEY_KP_4,
    VT_KEY_KP_5, VT_KEY_KP_6, VT_KEY_KP_7, VT_KEY_KP_8, VT_KEY_KP_9,
    VT_KEY_KP_DOT, VT_KEY_KP_MINUS, VT_KEY_KP_PLUS, VT_KEY_KP_STAR, VT_KEY_KP_SLASH,
    VT_KEY_KP_LPAREN, VT_KEY_KP_RPAREN
};
#define VT_MOD_SHIFT 1
#define VT_MOD_ALT   2
#define VT_MOD_CTRL  4
/* Writes at most 32 bytes to out; returns the count (0: nothing to send). */
int      vt_encode_key(const vt_term *t, long key, int mods, vt_u8 *out);
/* The same with no kitty flags and no modifyOtherKeys, whatever is set: for
 * keys the console's own line editor reads. */
int      vt_encode_key_plain(const vt_term *t, long key, int mods, vt_u8 *out);
/* xterm's modifyOtherKeys level (CSI > 4 ; n m), 0 off. While it is on the
 * host hands character keys over without Ctrl applied, with VT_MOD_CTRL
 * (and VT_MOD_SHIFT) in mods: the encoder decides between the control
 * character and CSI 27 ; m ; c ~. Shift alone never changes a character. */
int      vt_modify_other_keys(const vt_term *t);
/* The kitty keyboard protocol (CSI > u and friends): the flags the program
 * set for the screen in use, 0 when it did not (keys are xterm's). 1
 * disambiguate, 2 report repeats and releases, 4 alternate keys, 8 every
 * key as an escape code, 16 the text with it. */
#define VT_KITTY_DISAMBIGUATE 1
#define VT_KITTY_EVENTS       2
#define VT_KITTY_ALTERNATES   4
#define VT_KITTY_ALL_KEYS     8
#define VT_KITTY_TEXT         16
int      vt_kitty_flags(const vt_term *t);
/* How many SMILE sound-effect blocks of ANSI music were expanded to notes (a test sentinel). */
unsigned long vt_music_smile_blocks(const vt_term *t);
/* How many kitty graphics images were placed on the screen (a test sentinel). */
unsigned long vt_kitty_placed(const vt_term *t);
/* How many OSC 1337 File= (iTerm2) images were placed on the screen (a test sentinel). */
unsigned long vt_iterm_placed(const vt_term *t);
/* How many placeholder cells vt_cell_placeholder resolved to a tile (a test sentinel). */
unsigned long vt_kitty_placeholders(const vt_term *t);
/* K34: animation frames alive (a picture with a frame list counts its root too). */
unsigned long vt_kitty_frames(const vt_term *t);
/* K35: frame switches made (by the clock or by a=a c=), a test sentinel. */
unsigned long vt_kitty_frame_switches(const vt_term *t);
/* K36: the host's switch for terminal-driven playback (profile key image-animation, default on). Off: vt_anim_tick
 * switches nothing and returns -1; a client's a=a c= still switches. */
void vt_set_animation(vt_term *t, int on);
/* W180: the window holds pixels no cell draws (a picture another program put there, render's VR_PIC_ALL).
 * On: every scroll reaches cb.scroll so those pixels move with the text, never a redraw of the cells
 * instead (the full-region and dropped-scroll shortcuts are off). Off (default): the shortcuts stand. */
void vt_set_keep_pixels(vt_term *t, int on);
/* K35: advance every running kitty animation by `us` microseconds, switching
 * frames whose gap ran out (gapless ones skipped) and marking the rows of the
 * changed pictures. Returns the microseconds to the next due frame, -1 when
 * nothing runs. */
long vt_anim_tick(vt_term *t, long us);
/* Frame `frame` (1 = root) of kitty image `id`: the 6x6x6 + grey cube index at (x, y), 0 clear, -1 when none;
 * on an RGB picture (vt_set_image_rgb, K39) the exact 0xAARRGGBB. */
long vt_kitty_frame_px(const vt_term *t, unsigned long id, int frame, int x, int y);
/* Kitty unicode placeholders (U=1, K31). A cell whose base code point is
 * U+10EEEE shows one tile of a virtual placement: the cell's foreground
 * colour is the image id (256-colour index, or R<<16|G<<8|B), the third
 * combining mark its high byte, the underline colour the placement id (0
 * = any); the first two marks are the tile's row and column. Missing marks
 * are inferred from the cell to the left. Returns 1 with the placement's
 * picture scaled to its cells (cw x ch per cell, col0 = px0 = py0 = py = 0)
 * and the tile (*tile_col, *tile_row) this cell shows; 0 when the cell is
 * no placeholder, the image or placement is unknown, or the tile is out of range. */
int vt_cell_placeholder(const vt_term *t, int row, int col, vt_image_view *v, int *tile_col, int *tile_row);
/* z= of the newest kitty placement, sign kept (test accessor) */
long vt_kitty_last_z(const vt_term *t);
/* How many of the f=100 pictures the engine's own PNG decoder made (the rest went to the host's). */
unsigned long vt_kitty_png_own(const vt_term *t);
/* Deep screens (K38): on, kitty pictures are kept as RGBA, 4 bytes a pixel with the
 * picture's own alpha byte, no cube or palette, and the image budgets are x4 (the
 * same pixel capacity). Off (the default): indexed pictures as always. Turning it
 * off converts the RGBA pictures to indices. Sentinel: RGB pictures made. */
void vt_set_image_rgb(vt_term *t, int on);
/* A screen short of pens (a palette screen: fewer free pens than a picture has colours) asks for the pictures' own
 * colours: while on, each new kitty picture is stored as indices AND as 3 bytes a pixel (R G B, vt_image_view.rgb)
 * so the renderer picks pens from the colours and dithers each pixel once onto them. Off: the copies are freed.
 * Pictures made before it went on have none. Sixel pictures never have one (their palette is exact already);
 * animated and frame-edited pictures drop theirs. */
void vt_set_image_rgb_copy(vt_term *t, int on);
unsigned long vt_kitty_copy_made(const vt_term *t); /* RGB copies made (a test sentinel) */
unsigned long vt_kitty_pictures_made(const vt_term *t); /* pictures scaled and installed (a test sentinel) */
/* Pictures freed so far (delete, replace, clear, eviction) and whether the picture of a view's serial is still alive:
 * a renderer holding resources per picture lets them go when the serial is gone. */
unsigned long vt_image_frees(const vt_term *t);
int vt_image_alive(const vt_term *t, long serial);
unsigned long vt_kitty_rgb_made(const vt_term *t);
/* K39: frame canvases made as RGBA (4 bytes a pixel, charged to the x4 frame budget), a test sentinel. */
unsigned long vt_kitty_rgba_frames(const vt_term *t);
/* The bytes the pictures hold now, against the image budget (a test's view of img_mem). */
long vt_image_memory(const vt_term *t);
#define VT_KEY_EV_PRESS   1
#define VT_KEY_EV_REPEAT  2
#define VT_KEY_EV_RELEASE 3
/* A key as the kitty protocol has it, with what only the host knows: the
 * event (VT_KEY_EV_*), for a character key `key` the key's own unshifted
 * character, `shifted` what it types with Shift and `base` the key on a US
 * layout (0: unknown or the same), `text` what the key types (0: nothing).
 * With no flags set it is vt_encode_key (a release sends nothing). At most
 * 64 bytes. vt_encode_key itself speaks the protocol too, for a press,
 * from the character the keymap made. */
int      vt_encode_key_kitty(const vt_term *t, long key, int mods, int event, long shifted, long base,
                             long text, vt_u8 *out);
/* Mouse reports, when the host asked for them (?9, ?1000, ?1002, ?1003,
 * with ?1006 for the SGR form). button: 0 left, 1 middle, 2 right,
 * 64/65 wheel up/down; kind: 0 press, 1 release, 2 motion. x, y are cell
 * coordinates from 0. Returns 0 when the current modes want no report. */
int      vt_encode_mouse(const vt_term *t, int button, int kind, int x, int y, int mods, vt_u8 *out);
/* The same with the pointer's pixel position in the text area (px, py from
 * 0), which ?1016 reports; vt_encode_mouse gives the cell's corner instead
 * (vt_set_cell_pixels). */
int      vt_encode_mouse_px(const vt_term *t, int button, int kind, int x, int y, int px, int py,
                            int mods, vt_u8 *out);
/* Bracketed paste wrapper: writes the prefix or suffix (0 bytes when off). */
int      vt_encode_paste(const vt_term *t, int end, vt_u8 *out);
/* Focus report (?1004): CSI I when the window became active (in 1), CSI O
 * when it stopped being; 0 bytes when the program did not ask. */
int      vt_encode_focus(const vt_term *t, int in, vt_u8 *out);

#endif
