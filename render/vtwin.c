/* vtwin: one terminal bound to one window; see vtwin.h. Moved out of the
 * XCON: handler (plan 2026-09-30-console-device.md, DX1/DX2): the same code,
 * with the owner's policy behind vtwin_host. */
#include "vtwin.h"
#include "vtmusic.h"
#include <string.h>
#include <exec/memory.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <devices/inputevent.h>
#include <devices/console.h>
#include <graphics/gfxbase.h>
#include <intuition/intuitionbase.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/diskfont.h>
#include <proto/dos.h>
#include <proto/console.h>
/* ReadEClock for the frame pacing: on the frame clock's own timer.device
 * (vtwin_timer), not a TimerBase of the program's -- vtwin is linked into
 * the handler and the console device alike */
#define TimerBase vtwin_timer
struct Device *vtwin_timer; /* also read by amiga_render.c's PROF=1 counters */
#include <proto/timer.h>
#include "pace.h"
#include "../handler/clip.h"
#include "../handler/clipfmt.h"
#include "fontpair.h"
#include "layout.h" /* lay_sb_lines: the pane cap (NS4.3) */
#include "synchold.h" /* the frame clock and the ?2026 hold */
#include <graphics/displayinfo.h>

extern struct GfxBase *GfxBase;
/* RawKeyConvert is a macro that calls into the console device at
 * CONSOLE_BASE_NAME (ConsoleDevice by default), so it needs the base here.
 * Both programs that link vtwin.c define it: the handler from its console
 * device packet, upcon_device.c from the ROM device it fronts. */
extern struct Device *ConsoleDevice;

/* The frame clock's interval follows what the last frame cost (pace.h):
 * 1.5 times it, 20 to 160 ms. The ?2026 hold and a notice's time in the
 * title count the microseconds it actually waited (synchold.h). */

static void frame_start(vtwin *w);
static void set_view(vtwin *w, int lines);
static int sb_want(int sb, int panes);

/* ---- engine callbacks ------------------------------------------------------- */

#ifdef VTCON_PROF
/* the render pass split up (PROF=1): EClock ticks in each part */
#define PROF_IN(w) struct EClockVal pe0, pe1; if (vtwin_timer) ReadEClock(&pe0)
extern ULONG vr_cp_pass;
/* the cursor pass split (slot 2 stays the whole of it; 4 mask, 5 off, 6 on): four more clock reads a frame */
#define PROF_SPLIT_IN(t) if (vtwin_timer) ReadEClock(&(t))
#define PROF_SPLIT_ADD(w, k, a, b) if (vtwin_timer) (w)->prof_part[k] += (b).ev_lo - (a).ev_lo
#define PROF_OUT(w, k) if (vtwin_timer) { ReadEClock(&pe1); (w)->prof_part[k] += pe1.ev_lo - pe0.ev_lo; }
#else
#define PROF_IN(w)
#define PROF_OUT(w, k)
#define PROF_SPLIT_IN(t)
#define PROF_SPLIT_ADD(w, k, a, b)
#endif

/* A write or an erase over a selected cell drops the selection, as xterm does (UT5; the rule is
 * vti_sel_hit). vr_select repaints the rows it held with the grid as it is. */
static void sel_drop_if_hit(vtwin *w, int x0, int y0, int x1, int y1)
{
    int ax, ay, bx, by;
    if (w->t && vr_selection(&w->r, &ax, &ay, &bx, &by) &&
        vti_sel_hit(1, ax, ay, bx, by, 0, x0, y0, x1, y1)) {
        w->dragging = 0;
        vr_select(&w->r, 0, 0, 0, 0, 0);
    }
}

static void cb_damage(void *u, int x0, int y0, int x1, int y1)
{
    vtwin *w = (vtwin *)u;
    PROF_IN(w);
    sel_drop_if_hit(w, x0, y0, x1, y1);
    vr_damage(&w->r, x0, y0, x1, y1);
    PROF_OUT(w, 0);
}

static void cb_scroll(void *u, int top, int bot, int n)
{
    vtwin *w = (vtwin *)u;
    int ax, ay, bx, by, hit = 0;
    long now = w->t ? vt_lines_scrolled(w->t) : 0;
    PROF_IN(w);
    /* vr_selection gives rows relative to the screen now: base 0 for vti_sel_scroll_hit */
    if (w->t && vr_selection(&w->r, &ax, &ay, &bx, &by))
        hit = vti_sel_scroll_hit(1, ax, ay, bx, by, 0, top, bot, vt_rows(w->t), n, now - w->scroll_base);
    w->scroll_base = now;
    vr_scroll(&w->r, top, bot, n);
    if (hit) {
        w->dragging = 0;
        vr_select(&w->r, 0, 0, 0, 0, 0);
        vr_damage(&w->r, 0, top, vt_cols(w->t), bot); /* the moved rows carried the highlight */
    }
    PROF_OUT(w, 1);
}

static void cb_reply(void *u, const vt_u8 *b, long n)
{
    vtwin *w = (vtwin *)u;
    w->host->reply(w->user, b, n);
}

/* The profile's bell: 1 beeps, 2 reverses the screen for one frame (50 ms;
 * vtwin_tick ends the flash on the next frame, in the renderer only --
 * the program's own reverse-video mode is not touched). */
static void cb_bell(void *u)
{
    vtwin *w = (vtwin *)u;
    if (w->bell == 1)
        DisplayBeep(w->win ? w->win->WScreen : 0);
    else if (w->bell == 2 && w->t) {
        vr_bell_flash(&w->r);
        w->render_pending = 1;
        frame_start(w);
    }
}

/* The title where it shows: the window's title bar, or -- a borderless
 * full-screen window has none -- the screen's (a title given to such a
 * window makes Intuition draw a title bar over the text). */
void vtwin_show_title(vtwin *w)
{
    if (!w->win)
        return;
    if (w->title_on_screen)
        SetWindowTitles(w->win, (UBYTE *)~0, (UBYTE *)w->title);
    else
        SetWindowTitles(w->win, (UBYTE *)w->title, (UBYTE *)~0);
}

/* UTF-8 text (the engine's) as Latin-1 (Intuition's) into out, cap bytes
 * with the NUL; symbols get the glyph map's stand-ins. */
static void latin1_copy(char *out, int cap, const char *s)
{
    /* through the glyph map: Claude Code's spinner star becomes '*', not '?' */
    vt_latin1_text(s, out, cap);
}

static void cb_title(void *u, const char *s)
{
    vtwin *w = (vtwin *)u;
    if (w->note_us) {
        /* a notice is in the title bar: the new title waits behind it */
        latin1_copy(w->note_saved, sizeof(w->note_saved), s);
        return;
    }
    latin1_copy(w->title, sizeof(w->title), s);
    if (w->win && !w->r.off)
        vtwin_show_title(w);
    if (w->host->titled)
        w->host->titled(w->user);
}

/* OSC 9 / 777: the Amiga has no notification centre, so the notice takes
 * the title bar for 5 s (the frame clock's waits count it down, vtwin_tick) and
 * the window's own title comes back after. */
static void cb_notify(void *u, const char *title, const char *body)
{
    vtwin *w = (vtwin *)u;
    char text[256];
    int n = 0;
    if (!w->note_us)
        memcpy(w->note_saved, w->title, sizeof(w->note_saved));
    if (*title) {
        n = (int)strlen(title);
        if (n > 120)
            n = 120;
        memcpy(text, title, n);
        text[n++] = ':';
        text[n++] = ' ';
    }
    strncpy(text + n, body, sizeof(text) - 1 - n);
    text[sizeof(text) - 1] = 0;
    latin1_copy(w->title, sizeof(w->title), text);
    w->note_us = w->frame_open ? VTWIN_NOTE_MICROS : 0; /* no clock: until the next title */
    if (w->win && !w->r.off)
        vtwin_show_title(w);
    if (w->host->titled)
        w->host->titled(w->user);
    frame_start(w);
}

/* A frame clock's wait of a notice gone; at its end the window's title is back. */
static void note_tick(vtwin *w, ULONG waited)
{
    if (!w->note_us)
        return;
    w->note_us = w->note_us > (long)waited ? w->note_us - (long)waited : 0;
    if (w->note_us) {
        frame_start(w);
        return;
    }
    memcpy(w->title, w->note_saved, sizeof(w->title));
    if (w->win && !w->r.off)
        vtwin_show_title(w);
    if (w->host->titled)
        w->host->titled(w->user);
}

/* The engine's idea of the default colours: what the pens show. */
static void report_defaults(vtwin *w)
{
    ULONG fg = vr_pen_rgb(&w->r, w->r.pen_default_fg), bg = vr_pen_rgb(&w->r, w->r.pen_default_bg);
    vt_set_default_colors(w->t, fg, bg, fg);
}

/* A program changed the palette or the default colours (OSC 4, 10-12):
 * new pens, then the whole window redrawn (the engine marked it). With a
 * profile cursor colour, OSC 12's new cursor colour follows through. */
static void cb_colors(void *u)
{
    vtwin *w = (vtwin *)u;
    ULONG fg = vt_default_color(w->t, 0), bg = vt_default_color(w->t, 1);
    vr_palette_changed(&w->r);
    vr_set_program_defaults(&w->r, fg, bg);
    if (w->cursor_rgb != VR_KEEP)
        vr_set_cursor_color(&w->r, vt_default_color(w->t, 2));
}

/* OSC 52 from a program: its text (UTF-8, or the window's 8-bit set, taken
 * as Latin-1) to the clipboard, which keeps UTF-8 beside Latin-1 (clip.c). */
static void cb_clipboard_set(void *u, const char *sel, const vt_u8 *data, long len)
{
    vtwin *w = (vtwin *)u;
    char *utf;
    long n;
    /* the Amiga has one clipboard (unit 0), for c, p, s and 0-7 alike; a
     * set of xterm's secondary selection (q) alone is not the clipboard */
    if (sel[0] == 'q' && !sel[1])
        return;
    if (!(w->latin1 || w->cp437)) {
        clip_write((const char *)data, len);
        return;
    }
    utf = (char *)AllocVec(2 * len + 1, MEMF_ANY); /* not static: every window's process runs this */
    if (!utf)
        return;
    n = cf_from_latin1((const char *)data, len, utf);
    clip_write(utf, n);
    FreeVec(utf);
}

/* OSC 52 ; ? -- only when the profile allows it (program-clipboard =
 * read-write): the clipboard as the program reads text, at most max bytes
 * and whole characters only. */
static long cb_clipboard_get(void *u, vt_u8 *buf, long max)
{
    vtwin *w = (vtwin *)u;
    long n;
    char *text = clip_read(&n);
    if (!text)
        return 0;
    if (w->latin1 || w->cp437)
        n = cf_to_latin1(text, n, text); /* in place: Latin-1 is never longer */
    if (n > max) {
        n = max;
        if (!(w->latin1 || w->cp437))
            while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80)
                n--; /* not into the middle of a character */
    }
    memcpy(buf, text, n);
    FreeVec(text);
    return n;
}

/* Amiga page length, line length and offsets (CSI t / u / x / y): the text
 * area changes, as the console recomputes it (-1: back to automatic). The
 * resize happens after the write that asked for it (see vtwin_write()). */
static void cb_layout(void *u, int which, int value)
{
    vtwin *w = (vtwin *)u;
    switch (which) {
    case VT_LAYOUT_PAGE_LENGTH: w->r.lay_rows = (WORD)value; break;
    case VT_LAYOUT_LINE_LENGTH: w->r.lay_cols = (WORD)value; break;
    case VT_LAYOUT_LEFT_OFFSET: w->r.lay_x = (WORD)value; break;
    case VT_LAYOUT_TOP_OFFSET: w->r.lay_y = (WORD)value; break;
    case VT_LAYOUT_COLUMNS: w->want_cols = (WORD)value; break;
    default: return;
    }
    w->layout_dirty = 1;
}

/* ---- lifetime ----------------------------------------------------------------- */

void vtwin_profile_defaults(vtwin *w)
{
    int i;
    w->bell = 1;          /* beep; a profile may choose none or a flash */
    w->bold_bright = 1;   /* xterm SGR 1 takes the bright 8-15 */
    w->wheel_scroll = 1;  /* the wheel moves through the scrollback */
    w->music = 1;         /* ANSI music plays */
    w->reflow = 1;        /* a resize re-wraps, as modern terminals do (gaps #11) */
    w->cursor_rgb = VR_KEEP;
    w->sel_fg_rgb = w->sel_bg_rgb = VR_KEEP;
    /* every other profile field too: a window switching profiles must not
     * keep the last one's cursor or palette */
    w->cursor_style = 0;
    w->cursor_blink = 0;
    w->image_animation = 1; /* D14: on */
    w->meta_alt = 1; /* Alt is Meta; Left Amiga is Super (the keymap) */
    w->copy_on_select = 0;
    w->amiga_keys = 1;   /* on by default */
    w->blend_dest = 1;   /* edges blend with the dither under them */
    w->outline_aa = 1;   /* outline glyphs antialiased */
    w->dither = 1;       /* few-pen screens dither (W-T9) */
    w->copper = 1;       /* copper colours rows: on by default (owner 2026-12-06) */
    w->copper_pens = 1;  /* 4 pens per row */
    w->pad_extend = 0;   /* padding-color = background */
    w->backspace_bs = 0; /* DEL, ^?: a profile without the key must not keep the last one's bs */
    w->clip_access = VT_CLIP_WRITE; /* OSC 52 sets the clipboard, never reads it */
    for (i = 0; i < 16; i++)
        w->pal16[i] = 0;
    w->fallback[0] = 0;
}

/* The outline font follows fallback: opened, changed or closed so the
 * renderer has the one the spec names (0 when it cannot be opened: the
 * cells look as without one). 1 when it changed. */
static int outline_sync(vtwin *w)
{
    if (w->outline && !strcmp(vo_name(w->outline), w->fallback))
        return 0;
    if (!w->outline && !w->fallback[0])
        return 0;
    vr_set_outline(&w->r, 0);
    if (w->outline)
        vo_close(w->outline);
    w->outline = w->fallback[0] && w->font
                     ? vo_open(w->fallback, w->font->tf_XSize, w->font->tf_YSize, w->font->tf_Baseline)
                     : 0;
    if (w->outline && w->aspect_known)
        vo_set_aspect(w->outline, w->res_x, w->res_y);
    vr_set_outline(&w->r, w->outline);
    return 1;
}

/* The glyph worker that reads page files (the handler may make no DOS
 * call): the outline font's when there is one, else one of its own. */
static vo_font *page_reader(vtwin *w)
{
    if (w->outline)
        return w->outline;
    if (!w->reader && w->font)
        w->reader = vo_open("", w->font->tf_XSize, w->font->tf_YSize, w->font->tf_Baseline);
    return w->reader;
}

/* Unifont's page files (U2), read by the glyph worker. A page is read
 * whole and kept in a buffer of its size. */
static long uni_load(void *u, int page, vt_u8 **buf)
{
    vtwin *w = (vtwin *)u;
    char path[32];
    UBYTE *b, *e;
    LONG n;
    vo_font *f = page_reader(w);
    if (!f)
        return -2; /* no worker now: asked again later */
    strcpy(path, UF_DIR);
    uf_page_name(page, path + strlen(path));
    if (!(b = (UBYTE *)AllocVec(UF_PAGE_MAX, MEMF_ANY)))
        return -2;
    n = vo_read(f, path, b, UF_PAGE_MAX);
    if (n <= 0) {
        FreeVec(b);
        return -1; /* not installed: the replacement glyph, and not asked again */
    }
    if ((e = (UBYTE *)AllocVec((ULONG)n, MEMF_ANY)) != 0) {
        CopyMem(b, e, (ULONG)n);
        FreeVec(b);
        b = e;
    }
    *buf = b;
    return n;
}

static void uni_release(void *u, vt_u8 *buf)
{
    if (u) /* always: every page came from uni_load */
        FreeVec(buf);
}

/* The colour emoji pages (U4), read by the same worker: the header first
 * for the page's length (they are up to ~106 KB, not one size), then the
 * page into a buffer of that length. */
static long emo_load(void *u, int page, vt_u8 **buf)
{
    vtwin *w = (vtwin *)u;
    char path[32];
    UBYTE head[CE_HEADER], *b;
    LONG n, len;
    vo_font *f = page_reader(w);
    if (!f)
        return -2;
    strcpy(path, CE_DIR);
    uf_page_name(page, path + strlen(path));
    n = vo_read(f, path, head, CE_HEADER);
    if (n <= 0)
        return -1; /* not installed: Unifont's glyph, and not asked again */
    if ((len = ce_page_length(head, n)) < 0)
        return -1;
    if (!(b = (UBYTE *)AllocVec((ULONG)len, MEMF_ANY)))
        return -2;
    if (vo_read(f, path, b, len) != len) {
        FreeVec(b);
        return -1;
    }
    *buf = b;
    return len;
}

/* The Unifont cache on the renderer: made at the first bind, its mask in
 * chip RAM; none without it (the cells look as before U2). The colour
 * emoji's store beside it, made at the first bind to a screen that shows
 * colour (none on AGA or 8-bit RTG: ~3.3 KB a window saved); its pages
 * are read when an emoji is first drawn. None for the amiga personality
 * either: its cells hold Latin-1, one cell wide, and colour emoji are only
 * wide ones -- a console.device unit (always that personality) never draws
 * one, and the 3.3 KB put a STANDARD unit over DV4's 64 KB (68,136 bytes on
 * a 24-bit screen, 2026-10-08). */
static void uni_bind(vtwin *w)
{
    if (!w->uni_mask && (w->uni_mask = (UBYTE *)AllocVec(UF_MASK_MAX, MEMF_CHIP | MEMF_CLEAR)) != 0)
        uf_init(&w->uni, uni_load, uni_release, w, w->uni_mask, UF_MASK_MAX);
    vr_set_unifont(&w->r, w->uni_mask ? &w->uni : 0);
    if (!w->emo && w->pers != VT_AMIGA && vr_can_colour(&w->r) && (w->emo = (struct ce_store *)AllocVec(sizeof(ce_store), MEMF_ANY)) != 0)
        uf_init_pages(&w->emo->pages, emo_load, uni_release, w, ce_page_check, CE_SLOTS);
    vr_set_emoji(&w->r, w->emo);
}

static void uni_free(vtwin *w)
{
    vr_set_emoji(&w->r, 0);
    if (w->emo) {
        uf_flush(&w->emo->pages);
        FreeVec(w->emo);
        w->emo = 0;
    }
    vr_set_unifont(&w->r, 0);
    if (w->uni_mask) {
        uf_flush(&w->uni);
        FreeVec(w->uni_mask);
        w->uni_mask = 0;
    }
    if (w->reader) {
        vo_close(w->reader);
        w->reader = 0;
    }
}

void vtwin_init(vtwin *w, const vtwin_host *host, void *user)
{
    w->host = host;
    w->user = user;
    w->find_next = VT_ROW_NONE;
    vti_mouse_reset(&w->mouse);
    /* every owner starts from the historical look: a console.device unit
     * (MEMF_CLEAR'd) had a silent bell, a black cursor and black-on-black
     * selection (2026-10-02 review) */
    vtwin_profile_defaults(w);
    w->frame_port = CreateMsgPort();
    if (w->frame_port) {
        w->frame = (struct timerequest *)CreateIORequest(w->frame_port, sizeof(struct timerequest));
        if (w->frame && !OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)w->frame, 0)) {
            w->frame_open = 1;
            vtwin_timer = w->frame->tr_node.io_Device;
            /* the animation clock: a second request on the same port (no new signal), same device and unit */
            w->anim = (struct timerequest *)CreateIORequest(w->frame_port, sizeof(struct timerequest));
            if (w->anim) {
                w->anim->tr_node.io_Device = w->frame->tr_node.io_Device;
                w->anim->tr_node.io_Unit = w->frame->tr_node.io_Unit;
            }
        }
    }
}

static void frame_stop(vtwin *w)
{
    if (w->frame_busy) {
        AbortIO((struct IORequest *)w->frame);
        WaitIO((struct IORequest *)w->frame);
        w->frame_busy = 0;
    }
}

static void anim_stop(vtwin *w)
{
    if (w->anim_busy) {
        AbortIO((struct IORequest *)w->anim);
        WaitIO((struct IORequest *)w->anim);
        w->anim_busy = 0;
    }
}

void vtwin_cleanup(vtwin *w)
{
    frame_stop(w);
    anim_stop(w);
    if (w->anim)
        DeleteIORequest((struct IORequest *)w->anim);
    w->anim = 0;
    if (w->frame_open)
        CloseDevice((struct IORequest *)w->frame);
    w->frame_open = 0;
    if (w->frame)
        DeleteIORequest((struct IORequest *)w->frame);
    w->frame = 0;
    if (w->frame_port)
        DeleteMsgPort(w->frame_port);
    w->frame_port = 0;
}

ULONG vtwin_sigmask(const vtwin *w)
{
    return w->frame_port ? 1UL << w->frame_port->mp_SigBit : 0;
}

static void frame_start(vtwin *w)
{
    if (!w->frame_open || w->frame_busy)
        return;
    w->frame->tr_node.io_Command = TR_ADDREQUEST;
    w->frame->tr_time.tv_secs = 0;
    w->frame_wait = w->frame_us ? w->frame_us : VT_PACE_MIN_US;
    w->frame->tr_time.tv_micro = w->frame_wait;
    SendIO((struct IORequest *)w->frame);
    w->frame_busy = 1;
}

/* Jump scroll's end (vr_settle): the text back where the grid has it, in a
 * render pass of its own -- once the output has been quiet this long. A
 * program that writes a line and waits for it (conbench sync-line) leaves
 * a frame or two between lines; settling there cost a blit and a repaint
 * a line (10 s for sync-line on the stock rig, against 4 without the jump). */
#define SETTLE_QUIET_US 250000UL
static void settle(vtwin *w)
{
    if (!w->t || !w->win || !w->r.jump)
        return;
    vr_mask_begin(&w->r);
    vr_cursor_off(&w->r);
    vr_settle(&w->r);
    vr_cursor_on(&w->r);
    vr_mask_end(&w->r);
    vtwin_knob_sync(w); /* the jump has ended: the knob as the grid has it */
}

void vtwin_render(vtwin *w)
{
    if (!w->render_pending || !w->t || !w->win)
        return; /* (no window -- the handler hid it while the Workbench reopens: the grid waits, bind redraws it) */
    if (w->frame_open && (vt_modes(w->t) & VT_MODE_SYNC) && VTWIN_SYNC_HOLD(w->sync_held)) {
        /* synchronized output (?2026): the program is in the middle of a
         * frame. Nothing is drawn until it says the frame is whole -- or
         * a second has passed (synchold.h: vtwin_tick adds each wait of the
         * frame clock; without a clock nothing could end the hold, so there
         * is none), should it never say so. (A frame sent
         * in several writes showed its top new and its bottom old.) */
        frame_start(w);
        return;
    }
    w->sync_held = 0;
    w->render_pending = 0;
    {
        struct EClockVal e0, e1;
        ULONG freq = vtwin_timer ? ReadEClock(&e0) : 0;
#ifdef VTCON_PROF
        struct EClockVal s0, s1, s2, s3, s4, s5;
#endif
        {
            PROF_IN(w);
#ifdef VTCON_PROF
            vr_cp_pass = 1;
#endif
            PROF_SPLIT_IN(s0);
            vr_mask_begin(&w->r); /* planar screens: only the planes in use (S1) */
            PROF_SPLIT_IN(s1);
            vr_cursor_off(&w->r);
            PROF_SPLIT_IN(s2);
            PROF_OUT(w, 2);
#ifdef VTCON_PROF
            vr_cp_pass = 0;
#endif
        }
        {
            /* a ?2026 frame ended since the last pass: drawn off screen,
             * shown at once (vr_compose_begin; W-T3) */
            vr_compose_begin(&w->r);
            vt_flush(w->t);
            vr_compose_end(&w->r); /* also when drawn in place: the frame settles (C1) */
        }
        {
            PROF_IN(w);
#ifdef VTCON_PROF
            vr_cp_pass = 1;
#endif
            PROF_SPLIT_IN(s3);
            vr_cursor_on(&w->r);
            PROF_SPLIT_IN(s4);
            vr_mask_end(&w->r);
            PROF_SPLIT_IN(s5);
            PROF_OUT(w, 2);
            PROF_SPLIT_ADD(w, 4, s0, s1);
            PROF_SPLIT_ADD(w, 4, s4, s5);
            PROF_SPLIT_ADD(w, 5, s1, s2);
            PROF_SPLIT_ADD(w, 6, s3, s4);
#ifdef VTCON_PROF
            vr_cp_pass = 0;
#endif
        }
        if (freq) {
            /* the next frame waits 1.5 times what this one cost (S1) */
            ReadEClock(&e1);
            w->frame_us = vt_pace_next(vt_pace_us(e1.ev_lo - e0.ev_lo, freq));
            w->prof_render += e1.ev_lo - e0.ev_lo;
            w->prof_frames++;
        }
    }
    vtwin_knob_sync(w); /* once a frame: the scrollback grew, the alternate screen came */
    if (w->r.has_blink || vr_cursor_blinks(&w->r) || w->r.jump)
        frame_start(w); /* blinking cells or cursor, or a jump to settle: the frames keep coming */
}

static void drag_to(vtwin *w, WORD mx, WORD my);
static void end_drag(vtwin *w);
static void motion_to(vtwin *w, WORD mx, WORD my);
static void pointer_sync(vtwin *w);

void vtwin_clock(vtwin *w)
{
    frame_start(w);
}

/* K36: kitty animations have a clock of their own (pace.h vt_anim_arm_us; kitty graphics.c
 * scan_active_animations): the request completes when the next frame is due, the tick passes the wait it
 * armed, one frame switches, the clock re-arms for the next due time. While none runs (due < 0) or the window
 * is hidden or scrolled back nothing is armed; anim_kick starts it again. */
static void anim_arm(vtwin *w, long due)
{
    if (!w->anim || w->anim_busy || due < 0)
        return;
    w->anim->tr_node.io_Command = TR_ADDREQUEST;
    w->anim_wait = vt_anim_arm_us(due, w->frame_us);
    w->anim->tr_time.tv_secs = w->anim_wait / 1000000UL;
    w->anim->tr_time.tv_micro = w->anim_wait % 1000000UL;
    SendIO((struct IORequest *)w->anim);
    w->anim_busy = 1;
}

static void anim_tick(vtwin *w, ULONG waited)
{
    unsigned long sw0;
    long due;
    struct EClockVal e0, e1;
    ULONG freq;
    if (!w->t || !w->win || vt_anim_paused(w->r.hidden, w->r.view))
        return;
    sw0 = vt_kitty_frame_switches(w->t);
    due = vt_anim_tick(w->t, (long)waited);
    if (vt_kitty_frame_switches(w->t) != sw0) {
        w->render_pending = 1;
        freq = vtwin_timer ? ReadEClock(&e0) : 0;
        vtwin_render(w);
        if (freq) {
            ReadEClock(&e1);
            w->prof_anim += e1.ev_lo - e0.ev_lo;
        }
    }
    anim_arm(w, due);
}

/* an animation starts or the pause ends: arm the clock when it is idle and something is due */
static void anim_kick(vtwin *w)
{
    if (!w->anim || w->anim_busy)
        return;
    anim_tick(w, 0); /* (a switch it makes draws, like one the clock makes) */
}

ULONG vtwin_tick(vtwin *w)
{
    ULONG waited = 0;
    if (w->frame_busy && CheckIO((struct IORequest *)w->frame)) {
        WaitIO((struct IORequest *)w->frame);
        w->frame_busy = 0;
        waited = w->frame_wait; /* (a frame_start below sets the next one) */
        int pending = w->render_pending;
        if (w->render_pending && w->t && (vt_modes(w->t) & VT_MODE_SYNC))
            w->sync_held += (long)w->frame_wait; /* a ?2026 frame waited this long */
        vtwin_render(w); /* the frame is due */
        if (pending || w->wrote) /* (a WaitForChar draws at once: pending says nothing then) */
            w->quiet_us = 0;
        else if ((w->quiet_us += w->frame_wait) >= SETTLE_QUIET_US)
            settle(w); /* the output has stopped: the jump scroll ends */
        w->wrote = 0;
        note_tick(w, w->frame_wait); /* a notice in the title counts down */
        if (w->t && (vr_flash_tick(&w->r) || vr_blink_tick(&w->r, w->frame_wait)))
            frame_start(w); /* that frame ended a flash or a blink phase */
        if (w->t)
            vr_copper_tick(&w->r); /* the copper colours went off or came back: the rows with copper colours again */
        if (w->t && vr_copper_waiting(&w->r))
            frame_start(w); /* shortcut: an idle frame per tick while copper waits (off-screen, covered: forever, like a
                               blinking cursor); a signal from the copper worker would let the clock stop */
        anim_kick(w); /* output may have started an animation, a pause may have ended */
    }
    if (w->anim_busy && CheckIO((struct IORequest *)w->anim)) {
        WaitIO((struct IORequest *)w->anim);
        w->anim_busy = 0;
        anim_tick(w, w->anim_wait);
    }
    if (!w->frame_open) {
        vtwin_render(w); /* no frame clock: draw at once */
        settle(w);
        if (w->t && vr_flash_tick(&w->r))
            vtwin_render(w); /* the flash's frame is over */
    }
    if (w->dragging && !w->inactive && w->win) {
        /* follow the pointer on the frame clock (after the frame's own
         * bookkeeping, or frame_start finds it busy and the polling stops):
         * moves may never reach us as events -- Intuition keeps absolute
         * pointer moves to itself */
        drag_to(w, w->win->MouseX, w->win->MouseY);
        frame_start(w);
    } else if (w->mouse.held && w->win && w->t && vti_wants_motion(&w->mouse, w->t)) {
        motion_to(w, w->win->MouseX, w->win->MouseY); /* the same for a program's ?1002 drag */
        frame_start(w);
    }
    return waited;
}

/* A fixed-width font by name ("topaz" or "topaz.font") and size; 0 if it
 * cannot be opened or is proportional. */
/* OpenDiskFont in a process of its own: diskfont reads FONTS: (DOS calls),
 * and a handler's own DOS call shares its process port with the packets
 * DOS sends it, so the reply goes astray -- the call failed and every font
 * came back as the nearest one in memory (rig 2026-10-03: /font topaz 11
 * and View > Bigger font drew topaz 8). The worker opens the font and
 * ends; the font is a system object, the caller closes it. */
struct font_job {
    struct Message msg;
    struct TextAttr ta;
    char name[48];
    struct TextFont *font;
};

static void font_worker(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    struct font_job *j;
    struct Library *DiskfontBase;
    WaitPort(&me->pr_MsgPort);
    j = (struct font_job *)GetMsg(&me->pr_MsgPort);
    me->pr_WindowPtr = (APTR)-1; /* a missing font is an answer, not a requester */
    if ((DiskfontBase = OpenLibrary((STRPTR)"diskfont.library", 36)) != 0) {
        j->font = OpenDiskFont(&j->ta);
        CloseLibrary(DiskfontBase);
    }
    Forbid(); /* the caller frees j: end before it can run on */
    ReplyMsg(&j->msg);
}

static struct TextFont *disk_font(const struct TextAttr *ta)
{
    struct font_job j;
    struct MsgPort *reply = CreateMsgPort();
    struct Process *p;
    if (!reply)
        return 0;
    memset(&j, 0, sizeof(j));
    strncpy(j.name, (const char *)ta->ta_Name, sizeof(j.name) - 1);
    j.ta = *ta;
    j.ta.ta_Name = (STRPTR)j.name;
    j.msg.mn_ReplyPort = reply;
    j.msg.mn_Length = sizeof(j);
    p = CreateNewProcTags(NP_Entry, (ULONG)font_worker, NP_Name, (ULONG)"UP-Term font", NP_StackSize, 8192,
                          TAG_DONE);
    if (p) {
        PutMsg(&p->pr_MsgPort, &j.msg);
        WaitPort(reply);
        GetMsg(reply);
    }
    DeleteMsgPort(reply);
    return j.font;
}

/* A font by name ("topaz" or "topaz.font") and size, fixed width only:
 * from memory, else from disk. designed: only a size the font has on disk
 * (diskfont scales one otherwise; FPF_DESIGNED in the request says no). */
static struct TextFont *open_font(const char *fontname, WORD fontsize, int designed)
{
    struct TextFont *f = 0;
    if (fontname[0]) {
        struct TextAttr ta;
        char name[48];
        int i;
        for (i = 0; fontname[i] && i < (int)sizeof(name) - 7; i++)
            name[i] = fontname[i];
        name[i] = 0;
        if (i < 5 || (name[i - 5] != '.' || (name[i - 4] | 32) != 'f' || (name[i - 3] | 32) != 'o' ||
                      (name[i - 2] | 32) != 'n' || (name[i - 1] | 32) != 't'))
            strcpy(name + i, ".font");
        ta.ta_Name = (STRPTR)name;
        ta.ta_YSize = (UWORD)(fontsize ? fontsize : 8);
        ta.ta_Style = 0;
        ta.ta_Flags = designed ? FPF_DESIGNED : 0;
        f = OpenFont(&ta);
        if (!f || f->tf_YSize != ta.ta_YSize) {
            if (f)
                CloseFont(f);
            f = disk_font(&ta);
        }
        if (f && ((f->tf_Flags & FPF_PROPORTIONAL) || (designed && f->tf_YSize != ta.ta_YSize))) {
            CloseFont(f);
            f = 0;
        }
    }
    return f;
}

static struct TextFont *open_named(const char *fontname, WORD fontsize)
{
    return open_font(fontname, fontsize, 0);
}

/* a and b the same name, any case, ".font" optional on one of them */
static int strcmp_nocase(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char y = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (x != y)
            break;
    }
    if (!*a && !*b)
        return 0;
    if (!*a)
        return strcmp(b, ".font") && strcmp(b, ".FONT");
    if (!*b)
        return strcmp(a, ".font") && strcmp(a, ".FONT");
    return 1;
}

/* The font a pair (render/fontpair) gives this screen for the font
 * asked for -- the system's default font when none was -- or 0 when it
 * is the font asked for, or not installed. Never for the amiga
 * personality: the ROM console keeps its font on every screen, and a CON:
 * window served by UP-Term must have the ROM's grid (H5.6: TopazPro 16 on
 * square pixels gave 12 rows where the ROM's CON: has 25, 2026-10-08). */
static struct TextFont *aspect_font(vtwin *w, char *name, int max, WORD *size)
{
    fontpair_choice ch;
    const char *base = w->fontname;
    int bsize = w->fontsize;
    struct TextFont *f;
    if (!w->aspect_known || w->aspect_off || w->pers == VT_AMIGA)
        return 0;
    if (!base[0]) {
        base = (const char *)GfxBase->DefaultFont->tf_Message.mn_Node.ln_Name;
        bsize = GfxBase->DefaultFont->tf_YSize;
    }
    fontpair_choose(base, bsize ? bsize : 8, w->square, w->square_fits, &ch);
    if (!ch.changed)
        return 0;
    f = open_named(ch.name, (WORD)ch.size);
    if (f && name) {
        strncpy(name, ch.name, (size_t)max - 1);
        name[max - 1] = 0;
        *size = (WORD)ch.size;
    }
    return f;
}

void vtwin_set_screen(vtwin *w, struct Screen *scr)
{
    struct DisplayInfo di;
    ULONG mode;
    w->aspect_known = 0;
    if (w->t)
        vt_set_pixel_aspect(w->t, 0, 0);
    if (!scr)
        return;
    mode = GetVPModeID(&scr->ViewPort);
    if (mode == (ULONG)INVALID_ID ||
        !GetDisplayInfoData(0, (UBYTE *)&di, sizeof(di), DTAG_DISP, mode))
        return;
    w->square = di.Resolution.x == di.Resolution.y;
    w->res_x = di.Resolution.x;
    w->res_y = di.Resolution.y;
    if (w->t) /* kitty pictures keep their look on tall pixels (IMAGE-ASPECT-HIRES) */
        vt_set_pixel_aspect(w->t, w->res_x, w->res_y);
    if (w->outline) /* outline glyphs keep their shape on this screen's pixels (R6.1) */
        vo_set_aspect(w->outline, w->res_x, w->res_y);
    w->square_fits = fontpair_square_fits(scr->Height, scr->BarHeight);
    w->aspect_known = 1;
}

int vtwin_fit_aspect(vtwin *w)
{
    char name[40], base[40];
    WORD size = 0, bsize = w->fontsize;
    struct TextFont *f;
    const char *now;
    if (!w->t || !w->win || w->given_font || !w->font)
        return 0;
    /* the font this screen wants: the pair's other one, or the one asked
     * for -- compared with the font drawn NOW (a move from square pixels
     * back to tall ones has TopazPro open while topaz was asked for: it
     * kept the 16-pixel font, rig 2026-10-03) */
    f = aspect_font(w, name, sizeof(name), &size);
    if (f)
        CloseFont(f); /* vtwin_set_font opens it again for the window */
    else {
        strncpy(base, w->fontname, sizeof(base) - 1);
        base[sizeof(base) - 1] = 0;
        if (!base[0]) {
            strncpy(base, (const char *)GfxBase->DefaultFont->tf_Message.mn_Node.ln_Name, sizeof(base) - 1);
            bsize = GfxBase->DefaultFont->tf_YSize;
        }
        strncpy(name, base, sizeof(name));
        size = bsize ? bsize : 8;
    }
    now = (const char *)w->font->tf_Message.mn_Node.ln_Name;
    if (now && size == w->font->tf_YSize && !strcmp_nocase(now, name))
        return 0; /* already that one */
    return vtwin_set_font(w, name, size);
}

struct TextFont *vtwin_open_font(vtwin *w)
{
    struct TextFont *f;
    if (w->given_font) {
        w->font_opened = 0;
        return w->font = w->given_font;
    }
    if ((f = aspect_font(w, 0, 0, 0)) != 0) {
        /* the pair's other font for this screen's pixels (P2) */
        w->font_opened = 1;
        return w->font = f;
    }
    f = open_named(w->fontname, w->fontsize);
    w->font_opened = f != 0;
    /* else the system default font: the one the user chose for text, as
     * the Shell uses it. It is fixed width by definition. */
    w->font = f ? f : GfxBase->DefaultFont;
    return w->font;
}

/* The spec's settings into the engine and the renderer (vtwin_attach,
 * vtwin_apply_settings). Every field is set, so one turned back off takes
 * effect in a live window too. */
static void settings(vtwin *w)
{
    int i;
    vr_set_antialias(&w->r, w->outline_aa);
    vr_set_blend_dest(&w->r, w->blend_dest);
    vr_set_dither(&w->r, w->dither); /* before the defaults: a change gives the pens back */
    vr_set_copper(&w->r, w->copper, 2 << w->copper_pens);
    vr_set_pad_extend(&w->r, w->pad_extend);
    vr_set_defaults(&w->r, w->fg_rgb, w->bg_rgb);
    report_defaults(w);
    /* after report_defaults(): the default colours must be in place so a
     * palette change can re-derive the pens through cb_colors() */
    vt_set_bold_bright(w->t, w->bold_bright);
    vt_set_reflow(w->t, w->reflow);
    vt_set_music(w->t, w->music);
    vt_set_backspace_bs(w->t, w->backspace_bs);
    vt_set_amiga_keys(w->t, w->amiga_keys);
    vt_set_cursor_style(w->t, w->cursor_style);
    vt_set_cursor_blink(w->t, w->cursor_blink);
    vt_set_animation(w->t, w->image_animation);
    vt_set_clipboard_access(w->t, w->no_clipboard ? 0 : w->clip_access);
    for (i = 0; i < 16; i++)
        if (w->pal16[i] & 0x01000000UL)
            vt_set_palette(w->t, i, w->pal16[i] & 0xFFFFFFUL);
        else
            vt_clear_palette(w->t, i);
    if (w->cursor_rgb != VR_KEEP) {
        vt_set_default_colors(w->t, vt_default_color(w->t, 0),
                              vt_default_color(w->t, 1), w->cursor_rgb);
        vr_set_cursor_color(&w->r, w->cursor_rgb);
    }
    vr_set_selection_colors(&w->r, w->sel_fg_rgb, w->sel_bg_rgb);
}

static void bind(vtwin *w, struct Window *win);

/* A RIP level-9 block transfer: the owner decides whether to take the stream (vt_feed_stop). */
static void cb_rip_block(void *u, int mode, int proto, int type, const char *name)
{
    vtwin *w = (vtwin *)u;
    if (w->host->rip_block)
        w->host->rip_block(w->user, mode, proto, type, name);
}

static void cb_music(void *u, const vt_note *n, int c, int bg)
{
    if (u) /* the window; vbcc refuses (void)u */
        vtmusic_play(n, c, bg);
}

/* Windows with an engine: the last one to go closes audio.device. */
static int vtwin_live;

void vtwin_callbacks(struct vt_callbacks *cb)
{
    memset(cb, 0, sizeof(*cb)); /* a callback the engine gains is off until set here */
    cb->damage = cb_damage;
    cb->scroll = cb_scroll;
    cb->reply = cb_reply;
    cb->bell = cb_bell;
    cb->title = cb_title;
    cb->layout = cb_layout;
    cb->colors = cb_colors;
    cb->clipboard_set = cb_clipboard_set; /* vt_set_clipboard_access (settings) says what may run */
    cb->clipboard_get = cb_clipboard_get;
    cb->notify = cb_notify;
    cb->music = cb_music; /* ANSI music (render/vtmusic) */
    cb->rip_block = cb_rip_block;
}

int vtwin_attach(vtwin *w, struct Window *win)
{
    struct vt_callbacks cb;
    w->win = win;
    if (!w->font)
        vtwin_open_font(w);
    vtwin_callbacks(&cb);
    vtwin_live++;
    {
        /* size from the window before the engine exists */
        int cols = (win->Width - win->BorderLeft - win->BorderRight) / w->font->tf_XSize;
        int rows = (win->Height - win->BorderTop - win->BorderBottom) / w->font->tf_YSize;
        w->t = vt_new(cols > 0 ? cols : 1, rows > 0 ? rows : 1, sb_want(w->sb_lines, w->panes), &cb, w);
    }
    if (!w->t)
        return 0;
    w->scroll_base = vt_lines_scrolled(w->t);
    /* open_window reads the screen (vtwin_set_screen) before the engine exists: hand the pixel
     * aspect over here, or a new window places kitty pictures square (IMAGE-ASPECT-HIRES) */
    vt_set_pixel_aspect(w->t, w->aspect_known ? w->res_x : 0, w->aspect_known ? w->res_y : 0);
    vt_set_title(w->t, w->title); /* the open string: CSI 22 t / 23 t put it back */
    vt_set_personality(w->t, w->pers);
    if (w->pers == VT_XTERM)
        vt_set_onlcr(w->t, 1); /* LF out as CR LF, as a Unix tty does */
    if (w->pers == VT_XTERM && w->latin1)
        vt_set_charset(w->t, VT_CS_LATIN1);
    else if (w->pers == VT_XTERM && w->cp437)
        vt_set_charset(w->t, VT_CS_CP437);
    bind(w, win);
    {
        /* once per process: no diskfont.library means ROM and loaded fonts only; say so, keep running */
        static int diskfont_checked;
        if (!diskfont_checked) {
            struct Library *lib = OpenLibrary((STRPTR)"diskfont.library", 36);
            static const vt_u8 msg[] = "UP-Term: diskfont.library missing, using system font\r\n";
            diskfont_checked = 1;
            if (lib)
                CloseLibrary(lib);
            else
                vtwin_write(w, msg, sizeof(msg) - 1);
        }
    }
    return 1;
}

/* The renderer on win for the engine there is: attach's second half, and
 * all of a rebind (the window moved to another screen). The grid takes
 * the window's size when it differs. */
static void bind(vtwin *w, struct Window *win)
{
    int k;
    w->win = win;
    w->knob_valid = 0; /* a new window: its scroll bar has not had the knob */
    vr_init(&w->r, win, w->font, w->t, w->pers == VT_PCANSI ? VT_ENC_CP437 : VT_ENC_LATIN1);
    if (w->own_rp) {
        w->r.rp = w->own_rp; /* a shared window: our pens and font, its layer */
        SetFont(w->own_rp, w->font);
    }
    if (w->inset_top)
        vr_set_inset(&w->r, w->inset_top);
    if (w->rect_on)
        vr_set_rect(&w->r, w->rect_x, w->rect_y, w->rect_w, w->rect_h);
    for (k = 1; k <= 10; k++) {
        if (!w->alt[k] && w->altname[k][0])
            w->alt[k] = open_named(w->altname[k], w->altsize[k] ? w->altsize[k] : w->font->tf_YSize);
        vr_set_alt_font(&w->r, k, w->alt[k]);
    }
    if (w->outline)
        vr_set_outline(&w->r, w->outline); /* a rebind keeps the open outline font */
    outline_sync(w);
    uni_bind(w); /* a rebind keeps the pages read */
    settings(w);
    vt_set_cell_pixels(w->t, w->font->tf_XSize, w->font->tf_YSize);
    vr_layout(&w->r);
    if (w->r.cols != vt_cols(w->t) || w->r.rows != vt_rows(w->t)) {
        vt_resize(w->t, w->r.cols, w->r.rows);
        w->host->resized(w->user);
    }
    vr_redraw(&w->r);
    vr_cursor_on(&w->r);
}

void vtwin_unbind(vtwin *w)
{
    if (!w->t || !w->win)
        return;
    frame_stop(w);
    w->render_pending = 0;
    w->layout_dirty = 0;
    w->dragging = 0;
    vti_mouse_reset(&w->mouse);
    w->pointer_on = 0; /* the window's ReportMouse goes with it */
    vr_set_outline(&w->r, 0);
    vr_set_unifont(&w->r, 0);
    vr_set_emoji(&w->r, 0);
    vr_free(&w->r);
    w->win = 0;
}

int vtwin_rebind(vtwin *w, struct Window *win)
{
    if (!w->t || w->win || !win)
        return 0;
    bind(w, win);
    vtwin_show_title(w);
    return 1;
}

int vtwin_set_font(vtwin *w, const char *name, WORD size)
{
    struct TextFont *f, *old = w->font;
    int opened;
    if (!w->t || !w->win || w->given_font)
        return 0; /* a window drawn in its own font (console.device units) keeps it */
    f = name[0] ? open_named(name, size) : GfxBase->DefaultFont;
    if (!f)
        return 0;
    opened = name[0] != 0;
    vr_cursor_off(&w->r);
    vr_set_font(&w->r, f);
    if (old && w->font_opened && old != f)
        CloseFont(old);
    w->font = f;
    w->font_opened = opened;
    strncpy(w->fontname, name, sizeof(w->fontname) - 1);
    w->fontname[sizeof(w->fontname) - 1] = 0;
    w->fontsize = size;
    vt_set_cell_pixels(w->t, f->tf_XSize, f->tf_YSize);
    vr_layout(&w->r);
    vt_resize(w->t, w->r.cols, w->r.rows);
    w->host->resized(w->user);
    /* vr_redraw fills the whole text area with the theme background first, covering the old cells
     * (an EraseRect here painted pen 0 -- white -- before it) */
    vr_redraw(&w->r);
    vr_cursor_on(&w->r);
    return 1;
}

/* the engine's scrollback for setting sb (the spec's: -1 none, 0 the
 * built-in 500, else lines) in a tab of panes panes: the one place a
 * window's scrollback is sized */
static int sb_want(int sb, int panes)
{
    return lay_sb_lines(sb < 0 ? 0 : sb ? sb : 500, panes);
}

static int sb_apply(vtwin *w, int sb, int panes)
{
    int lines = sb_want(sb, panes);
    if (!w->t)
        return 0;
    if (lines == vt_scrollback_size(w->t))
        return 1;
    if (w->r.view)
        set_view(w, 0); /* the old view may be past the new size */
    if (!vt_set_scrollback(w->t, lines))
        return 0;
    vtwin_knob_sync(w);
    return 1;
}

int vtwin_set_scrollback(vtwin *w, int lines)
{
    int sb = lines ? lines : -1; /* the spec's encoding: 0 is the built-in 500 */
    if (!sb_apply(w, sb, w->panes))
        return 0;
    w->sb_lines = sb;
    return 1;
}

void vtwin_set_panes(vtwin *w, int panes)
{
    if (panes == w->panes)
        return;
    w->panes = panes;
    sb_apply(w, w->sb_lines, panes);
}

int vtwin_scrollback_size(const vtwin *w)
{
    return w->t ? vt_scrollback_size(w->t) : 0;
}

void vtwin_show(vtwin *w, int on)
{
    if (!w->t || !w->win)
        return;
    vr_set_off(&w->r, !on);
    if (!on)
        return;
    vr_layout(&w->r);
    if (w->r.cols != vt_cols(w->t) || w->r.rows != vt_rows(w->t)) {
        vt_resize(w->t, w->r.cols, w->r.rows); /* the window changed while we were away */
        w->host->resized(w->user);
    }
    vtwin_show_title(w);
    /* no EraseRect: it fills with the RastPort's pen 0 (white) and vr_redraw then paints the theme
     * background over it, the white flash on a tab switch. vr_redraw fills the same rectangle. */
    vr_redraw(&w->r);
    vr_cursor_on(&w->r);
    vtwin_knob_resend(w); /* a tab shown: the window's scroll bar is its now */
    anim_kick(w); /* shown again: a paused animation plays on */
}

void vtwin_set_inset(vtwin *w, WORD top)
{
    w->inset_top = top;
    if (!w->t || !w->win || w->rect_on)
        return; /* a split pane's rect already sits below the bar (the host moves it) */
    vr_set_inset(&w->r, top);
    vtwin_resize(w);
}

void vtwin_set_rect(vtwin *w, WORD x, WORD y, WORD rw, WORD rh)
{
    w->rect_on = rw > 0;
    w->rect_x = x;
    w->rect_y = y;
    w->rect_w = rw;
    w->rect_h = rh;
    if (!w->t || !w->win)
        return;
    if (w->rect_on) {
        vr_set_rect(&w->r, x, y, rw, rh);
    } else {
        vr_reset_rect(&w->r);
        vr_set_inset(&w->r, w->inset_top);
    }
    vtwin_resize(w);
}

void vtwin_apply_settings(vtwin *w)
{
    if (!w->t || !w->win)
        return;
    vr_cursor_off(&w->r);
    outline_sync(w); /* a profile's font-fallback, live */
    settings(w);
    vr_redraw(&w->r);
    vr_cursor_on(&w->r);
    /* a blink just turned on runs on the frame clock, which only output
     * started: Settings > Cursor > Blinking did nothing in an idle window
     * (owner 2026-10-03: "the cursor doesnt blink when i select that") */
    if (w->r.has_blink || vr_cursor_blinks(&w->r))
        frame_start(w);
}

void vtwin_detach(vtwin *w)
{
    int k;
    if (w->t && vtwin_live > 0 && --vtwin_live == 0)
        vtmusic_close();
    /* the frame clock draws (cursor blink) through the renderer freed
     * below: stop it; an AUTO window closes mid-life and opens again
     * (the reopened window hung the handler on the rig, 2026-09-30) */
    frame_stop(w);
    w->render_pending = 0;
    w->layout_dirty = 0;
    w->want_cols = 0;
    w->dragging = 0;
    vti_mouse_reset(&w->mouse);
    w->pointer_on = 0; /* the window's ReportMouse goes with it */
    if (w->outline) {
        vr_set_outline(&w->r, 0);
        vo_close(w->outline);
        w->outline = 0;
    }
    uni_free(w);
    if (w->t) {
        vr_free(&w->r);
        vt_free(w->t);
        w->t = 0;
    }
    w->win = 0;
    if (w->font && w->font_opened)
        CloseFont(w->font);
    w->font = 0;
    w->font_opened = 0;
    for (k = 1; k <= 10; k++)
        if (w->alt[k]) {
            CloseFont(w->alt[k]);
            w->alt[k] = 0;
        }
}

/* ---- output --------------------------------------------------------------------- */

/* scroll-mode = lines (default): feed a line (or one row's worth of bytes) at a time and draw
 * before the pending scroll reaches half the scrolling region. Past the region's height
 * pend_scroll gives up the blit and the burst would appear at once (page jumps); flushed
 * early, every line scrolls through as a blit. Slower on a flood, never drops output. */
static long feed_lines(vtwin *w, const vt_u8 *b, long n)
{
    long done = 0, max = vt_cols(w->t) > 0 ? vt_cols(w->t) : 80;
    while (done < n) {
        long k = 0, len = n - done < max ? n - done : max, got;
        int h;
        while (k < len && b[done + k++] != '\n')
            ;
        if (vt_modes(w->t) & VT_MODE_SYNC)
            k = n - done; /* ?2026 began: the program's frame is held and shown whole */
        else if (2 * (vt_scroll_pending(w->t, &h) + 2) >= h && h > 0) {
            w->render_pending = 1;
            vtwin_render(w);
        }
        vt_feed(w->t, b + done, k);
        got = vt_fed(w->t);
        done += got;
        if (got < k)
            break; /* RIP stopped the feed: the caller hands the rest back later */
    }
    return done;
}

long vtwin_write(vtwin *w, const vt_u8 *b, long n)
{
    long fed;
    if (!w->t)
        return n;
    if (w->r.view) {
        /* new output shows the live screen, as xterm does; the engine's
         * pending batch goes first (ignored by the renderer while the view
         * is back), then the view redraws from the grid */
        vtwin_render(w);
        set_view(w, 0);
    }
    /* Frame-paced: the grid changes now, the screen at the next frame
     * (vtwin_render()), so a flood of one-line writes costs one scroll blit
     * per frame instead of one per line (the chip bus of a 4-plane hires
     * screen could not keep up: 45 ms per scroll, cycle-exact rig). */
    {
        vt_u32 sync = vt_modes(w->t) & VT_MODE_SYNC;
        w->wrote = 1; /* output since the last frame: no settling yet */
        PROF_IN(w);
        if (w->scroll_pages || sync) {
            /* scroll-mode = pages: a flood past a window's height is composed off screen and shown at once */
            vt_feed(w->t, b, n);
            fed = vt_fed(w->t);
            if (w->scroll_pages)
                vt_scroll_as_redraw(w->t); /* SCROLL-PAGE-MODE-FAIL: a frame scrolling less than a screenful is composed whole too, not filled in from mid-window */
        } else {
            fed = feed_lines(w, b, n);
        }
        PROF_OUT(w, 3);
        w->render_pending = 1;
        if (sync && !(vt_modes(w->t) & VT_MODE_SYNC))
            vtwin_render(w); /* the program's frame is whole: shown now, not at the next tick */
    }
    pointer_sync(w); /* ?1003 set or reset: the window reports moves, or stops */
    if (w->layout_dirty) {
        w->layout_dirty = 0;
        vtwin_render(w);
        if (w->want_cols && w->rect_on)
            w->want_cols = 0; /* NS5.3: DECCOLM from a program is ignored while split (the window is all its panes') */
        if (w->want_cols && w->win) {
            /* DECCOLM: the window as wide as that many columns (as far
             * as the screen allows); its new size resizes the grid */
            struct Window *win = w->win;
            WORD width = (WORD)(w->want_cols * w->font->tf_XSize + win->BorderLeft + win->BorderRight);
            if (width > win->WScreen->Width - win->LeftEdge)
                width = (WORD)(win->WScreen->Width - win->LeftEdge);
            w->want_cols = 0;
            ChangeWindowBox(win, win->LeftEdge, win->TopEdge, width, win->Height);
        } else {
            vtwin_resize(w); /* not inside vt_feed: the engine is mid-parse there */
        }
    }
    frame_start(w);
    return fed;
}

int vtwin_raw_report(vtwin *w, int cls)
{
    char b[48];
    int n = 0, k;
    static const char tail[] = ";0;0;0;0;0;0;0|";
    if (!w->t || !(vt_raw_events(w->t) & (1UL << cls)))
        return 0;
    b[n++] = (char)0x9B;
    if (cls >= 10)
        b[n++] = (char)('0' + cls / 10);
    b[n++] = (char)('0' + cls % 10);
    for (k = 0; tail[k]; k++)
        b[n++] = tail[k];
    w->host->input(w->user, (const vt_u8 *)b, n);
    return 1;
}

void vtwin_resize(vtwin *w)
{
    if (!w->t)
        return;
    if (vr_layout(&w->r)) {
        if (w->reflow && w->r.cols != vt_cols(w->t)) {
            /* the text moves to other rows and columns: a selection would
             * stand on other text afterwards (Alacritty clears it too) */
            w->dragging = 0;
            vr_select(&w->r, 0, 0, 0, 0, 0);
        }
        vt_resize(w->t, w->r.cols, w->r.rows);
        if (w->nodraw_resize)
            vt_write(w->t, (const vt_u8 *)"\x0c", 1); /* the ROM clears the unit, cursor home (DP4) */
        w->host->resized(w->user);
    }
    if (!w->nodraw_resize) {
        vr_redraw(&w->r);
        vr_cursor_on(&w->r);
    }
    vtwin_knob_sync(w); /* other rows: another knob size */
    vtwin_raw_report(w, 12); /* IECLASS_SIZEWINDOW */
    anim_kick(w); /* big enough again: a paused animation plays on */
}

void vtwin_refresh(vtwin *w)
{
    if (!w->win)
        return;
    BeginRefresh(w->win);
    vr_redraw(&w->r);
    EndRefresh(w->win, TRUE);
    vr_cursor_on(&w->r);
}

/* ---- keys -------------------------------------------------------------------------- */

static long special_key(UWORD code)
{
    switch (code) {
    case 0x4C: return VT_KEY_UP;
    case 0x4D: return VT_KEY_DOWN;
    case 0x4E: return VT_KEY_RIGHT;
    case 0x4F: return VT_KEY_LEFT;
    case 0x41: return VT_KEY_BACKSPACE;
    case 0x42: return VT_KEY_TAB;
    case 0x43: return VT_KEY_KP_ENTER;
    case 0x44: return VT_KEY_RETURN;
    case 0x45: return VT_KEY_ESCAPE;
    case 0x46: return VT_KEY_DELETE;
    case 0x47: return VT_KEY_INSERT;
    case 0x48: return VT_KEY_PAGE_UP;
    case 0x49: return VT_KEY_PAGE_DOWN;
    case 0x4B: return VT_KEY_F11;
    case 0x5F: return VT_KEY_HELP;
    case 0x6F: return VT_KEY_F12;
    case 0x70: return VT_KEY_HOME;
    case 0x71: return VT_KEY_END;
    default: break;
    }
    if (code >= 0x50 && code <= 0x59)
        return VT_KEY_F1 + (code - 0x50);
    return 0;
}

/* Amiga numeric keypad raw codes (the A1200/A500 layout). */
static long keypad_key(UWORD code)
{
    switch (code) {
    case 0x0F: return VT_KEY_KP_0;
    case 0x1D: return VT_KEY_KP_1;
    case 0x1E: return VT_KEY_KP_2;
    case 0x1F: return VT_KEY_KP_3;
    case 0x2D: return VT_KEY_KP_4;
    case 0x2E: return VT_KEY_KP_5;
    case 0x2F: return VT_KEY_KP_6;
    case 0x3D: return VT_KEY_KP_7;
    case 0x3E: return VT_KEY_KP_8;
    case 0x3F: return VT_KEY_KP_9;
    case 0x3C: return VT_KEY_KP_DOT;
    case 0x4A: return VT_KEY_KP_MINUS;
    case 0x5E: return VT_KEY_KP_PLUS;
    case 0x5D: return VT_KEY_KP_STAR;
    case 0x5C: return VT_KEY_KP_SLASH;
    case 0x5A: return VT_KEY_KP_LPAREN;
    case 0x5B: return VT_KEY_KP_RPAREN;
    default: return 0;
    }
}

/* The selection's text to the clipboard, whole: UTF-8, and Latin-1 for
 * the programs that read only that (clip.c). */
static void copy_selection(vtwin *w)
{
    /* allocated, not static: every window's process runs this code */
    char *utf;
    int ax, ay, bx, by;
    long n;
    if (!vr_selection(&w->r, &ax, &ay, &bx, &by))
        return;
    n = vt_copy_text(w->t, ax, ay, bx, by, 0, 0); /* the length it needs */
    utf = (char *)AllocVec((ULONG)n + 1, MEMF_ANY);
    if (!utf)
        return;
    n = vt_copy_text(w->t, ax, ay, bx, by, utf, n + 1);
    clip_write(utf, n);
    FreeVec(utf);
    if (w->host->clipped)
        w->host->clipped(w->user, VTWIN_CLIP_COPY);
}

/* A key's bytes: the plain legacy ones while the console's own line editor
 * reads (H1), else what the program's modes make of it. */
static int encode_key(const vtwin *w, int cooked, long key, int mods, vt_u8 *out)
{
    return cooked ? vt_encode_key_plain(w->t, key, mods, out) : vt_encode_key(w->t, key, mods, out);
}

/* Text typed into the program the way the keyboard would: each character
 * in the terminal's encoding, Return for each line break (so a cooked
 * line ends there), controls other than TAB dropped (clipfmt.h). */
static void type_text(vtwin *w, const char *text, long n, int raw)
{
    long i;
    vt_u8 out[40];
    int k;
    for (i = 0; i < n;) {
        unsigned long ch = cf_next(text, n, &i);
        long key = (long)ch;
        if (ch == '\r' || ch == '\n') {
            /* a line break is one Return whichever way the text spells it: LF, CR LF, or a lone CR (old Mac) */
            if (ch == '\r' && i < n && text[i] == '\n')
                i++;
            key = VT_KEY_RETURN;
        } else if (!cf_paste_keeps(ch)) {
            continue;
        }
        if (!vti_paste_keeps(w->t, ch))
            continue; /* controls never; inside ?2004 nothing that ends the brackets early */
        k = encode_key(w, !raw, key, 0, out);
        w->host->pasted(w->user, out, k, key == VT_KEY_RETURN ? key : 0);
    }
}

/* The clipboard, typed into the program: each character in the terminal's
 * encoding (type_text), bracketed when the program asked for it (?2004). */
static void paste(vtwin *w)
{
    long n;
    char *text = clip_read(&n);
    vt_u8 out[40];
    int k, raw = w->host->raw(w->user);
    if (!text)
        return;
    if (n <= 0) {
        FreeVec(text);
        return;
    }
    if (raw) {
        k = vt_encode_paste(w->t, 0, out);
        w->host->input(w->user, out, k);
    }
    type_text(w, text, n, raw);
    if (raw) {
        k = vt_encode_paste(w->t, 1, out);
        w->host->input(w->user, out, k);
    }
    FreeVec(text);
    if (w->host->clipped)
        w->host->clipped(w->user, VTWIN_CLIP_PASTE);
}

void vtwin_focus(vtwin *w, int in)
{
    vt_u8 out[8];
    int k;
    w->inactive = !in;
    if (!in && w->dragging) {
        /* the button's release goes to the window that took the focus: the drag ends here, as on the release */
        end_drag(w);
        pointer_sync(w);
    }
    if (!w->t || !w->host->raw(w->user))
        return; /* a cooked line would get the bytes as typing */
    k = vt_encode_focus(w->t, in, out);
    if (k)
        w->host->input(w->user, out, k);
}

/* the window's menu (the owner's): the same copy and paste as the keys */
void vtwin_copy(vtwin *w)
{
    if (w->t && !w->no_clipboard)
        copy_selection(w);
}

void vtwin_paste(vtwin *w)
{
    if (w->t && !w->no_clipboard)
        paste(w);
}

void vtwin_type(vtwin *w, const char *text, long n)
{
    if (w->t && text && n > 0)
        type_text(w, text, n, w->host->raw(w->user));
}

/* The modifiers a key or a mouse event carries (vti_mods: Meta is Left
 * Amiga -- the rig's ';' is Alt + 0x29, Alt-as-Meta turned it into ESC +
 * o-umlaut -- or Alt with meta_alt). */
static int qual_mods(const vtwin *w, UWORD qual)
{
    return vti_mods(qual, w->meta_alt);
}

/* Right Amiga C/V copy and paste, Right Amiga Up/Down and Shift+PgUp/PgDn
 * move through the scrollback (Shift+PgUp/PgDn on the main screen with no
 * mouse mode: vti_page_keys_scroll). Returns 1 when the key was the
 * console's. */
static int console_key(vtwin *w, UWORD code, UWORD qual)
{
    int page = w->r.rows > 1 ? w->r.rows - 1 : 1;
    if ((qual & IEQUALIFIER_RCOMMAND) && (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) &&
        (code == 0x4C || code == 0x4D)) {
        /* Right Amiga + Shift + Up / Down: the previous / next prompt a
         * shell marked (OSC 133) to the top of the view */
        long r = vt_find_mark(w->t, -(long)w->r.view, code == 0x4C ? -1 : 1, VT_MARK_PROMPT);
        if (r != VT_ROW_NONE) {
            set_view(w, r < 0 ? (int)-r : 0);
        }
        return 1;
    }
    if (qual & IEQUALIFIER_RCOMMAND) {
        switch (code) {
        case 0x33: if (w->no_clipboard) return 0; copy_selection(w); return 1;
        case 0x34: if (w->no_clipboard) return 0; paste(w); return 1;
        case 0x4C: set_view(w, w->r.view + 1); return 1;
        case 0x4D: set_view(w, w->r.view - 1); return 1;
        default: return 0;
        }
    }
    if ((qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) && vti_page_keys_scroll(w->t)) {
        /* (a full-screen program gets them: kPRV / kNXT) */
        if (code == 0x48) {
            set_view(w, w->r.view + page);
            return 1;
        }
        if (code == 0x49) {
            set_view(w, w->r.view - page);
            return 1;
        }
    }
    return 0;
}

/* The keymap's characters for raw key `code` with qualifiers `qual`: the
 * first one, 0 when it makes none (a dead key) or several. */
static long keymap_char(vtwin *w, UWORD code, UWORD qual, ULONG prev)
{
    struct InputEvent ie;
    UBYTE buf[8];
    LONG k;
    ie.ie_NextEvent = 0;
    ie.ie_Class = IECLASS_RAWKEY;
    ie.ie_SubClass = 0;
    ie.ie_Code = code;
    ie.ie_Qualifier = qual;
    ie.ie_EventAddress = (APTR)prev;
    k = RawKeyConvert(&ie, (STRPTR)buf, sizeof(buf), w->keymap);
    return k == 1 ? (long)buf[0] : 0;
}

/* A key while a program speaks the kitty keyboard protocol (CSI > u): the
 * engine gets the event (press, repeat, release), the key's own character
 * (the keymap without Shift, Ctrl and Meta), the one Shift makes and the
 * text, so it can tell Ctrl+I from Tab and report releases. 0 when the
 * protocol is off (the keys go the usual way). */
static int kitty_key(vtwin *w, UWORD code, UWORD qual, ULONG prev)
{
    /* the modifier keys themselves (flag 8 reports them): LShift RShift
     * CapsLock Ctrl LAlt RAlt LAmiga RAmiga, as kitty's left/right shift,
     * caps lock, control, alt and super */
    static const long modkey[8] = { 57441, 57447, 57358, 57442, 57443, 57449, 57444, 57450 };
    int f = vt_kitty_flags(w->t), ev, mods, n;
    UWORD raw = (UWORD)(code & ~IECODE_UP_PREFIX), keep;
    long key, text = 0, shifted = 0;
    vt_u8 out[72];
    if (!f || w->pers != VT_XTERM)
        return 0;
    ev = (code & IECODE_UP_PREFIX) ? VT_KEY_EV_RELEASE : (qual & IEQUALIFIER_REPEAT) ? VT_KEY_EV_REPEAT
                                                                                    : VT_KEY_EV_PRESS;
    if (ev != VT_KEY_EV_RELEASE && console_key(w, raw, qual))
        return 1; /* copy, paste, scrollback stay the console's */
    mods = qual_mods(w, qual);
    if (raw >= 0x60 && raw <= 0x67) {
        key = modkey[raw - 0x60];
        if (!(f & VT_KITTY_ALL_KEYS))
            return 1;
        n = vt_encode_key_kitty(w->t, key, mods, ev, 0, 0, 0, out);
    } else if ((key = special_key(raw)) != 0 || (key = keypad_key(raw)) != 0) {
        n = vt_encode_key_kitty(w->t, key, mods, ev, 0, 0, 0, out);
    } else {
        /* the keymap sees Alt (national characters) unless Alt is Meta;
         * never Ctrl or Meta here: the protocol carries them */
        keep = (UWORD)(qual & ~(IEQUALIFIER_CONTROL | IEQUALIFIER_LCOMMAND | IEQUALIFIER_REPEAT));
        if (w->meta_alt)
            keep &= (UWORD)~(IEQUALIFIER_LALT | IEQUALIFIER_RALT);
        key = keymap_char(w, raw, (UWORD)(keep & ~(IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)), prev);
        if (!key)
            return 1; /* a dead key, or nothing: the keymap's business */
        if (mods & VT_MOD_SHIFT)
            shifted = keymap_char(w, raw, keep, prev);
        text = (mods & VT_MOD_SHIFT) ? shifted : key;
        n = vt_encode_key_kitty(w->t, key, mods, ev, shifted, 0, text, out);
    }
    if (n) {
        if (w->r.view)
            set_view(w, 0);
        w->host->key(w->user, out, n, key >= 0x110000 ? key : 0, mods);
    }
    return 1;
}

void vtwin_key(vtwin *w, UWORD code, UWORD qual, ULONG prev, ULONG secs, ULONG micros)
{
    long key;
    int mods = 0, n = 0;
    vt_u8 out[40];
    /* H1: while the console's own line editor reads, the keys are the plain
     * legacy ones whatever a program left on (kitty flags, modifyOtherKeys,
     * raw key events, DECKPAM); a program that reads raw gets its modes */
    int cooked;
    if (!w->t)
        return;
    cooked = !w->host->raw(w->user);
    if ((qual & IEQUALIFIER_REPEAT) && !(vt_modes(w->t) & VT_MODE_AUTOREPEAT))
        return; /* DECARM off: a held key types once */
    if (!cooked && (vt_raw_events(w->t) & (1UL << 1))) {
        /* the program asked for raw keyboard events (CSI 1 {): an input
         * event report per key, press and release (matrix 5.2) */
        char b[80];
        int k = 0;
        long v[8];
        int i;
        v[0] = 1;
        v[1] = 0;
        v[2] = code;
        v[3] = qual;
        /* the previous two down keys (dead keys): one ULONG, prev1 code and
         * qualifier in the high word, prev2 in the low */
        v[4] = (long)(prev >> 16);
        v[5] = (long)(prev & 0xFFFF);
        v[6] = (long)secs;
        v[7] = (long)micros;
        b[k++] = (char)0x9B;
        for (i = 0; i < 8; i++) {
            char d[12];
            int m = 0;
            unsigned long x = (unsigned long)v[i];
            if (i)
                b[k++] = ';';
            do {
                d[m++] = (char)('0' + x % 10);
                x /= 10;
            } while (x);
            while (m)
                b[k++] = d[--m];
        }
        b[k++] = '|';
        w->host->input(w->user, (const vt_u8 *)b, k);
        return;
    }
    if (!cooked && kitty_key(w, code, qual, prev))
        return; /* the kitty keyboard protocol: presses, repeats and releases */
    if (code & IECODE_UP_PREFIX)
        return;
    if (console_key(w, code, qual))
        return; /* copy, paste, scrollback: the console's own keys */
    if (w->r.view)
        set_view(w, 0);
    mods = qual_mods(w, qual);
    key = special_key(code);
    if (!key && !cooked && w->pers == VT_XTERM && (vt_modes(w->t) & VT_MODE_APP_KEYPAD))
        key = keypad_key(code); /* DECKPAM: the keypad sends SS3 codes */
    if (key) {
        n = encode_key(w, cooked, key, mods, out);
    } else {
        /* Character keys go through the keymap (dead keys, Alt chars). */
        struct InputEvent ie;
        UBYTE buf[16];
        LONG k, i;
        /* modifyOtherKeys (xterm, CSI > 4 ; n m): the keymap gives the
         * character without Ctrl and the encoder gets Ctrl and Shift, so
         * Ctrl+; or Ctrl+Shift+X can be told apart; otherwise the keymap
         * applies Ctrl itself (its control characters, as always) */
        int mok_ctrl = !cooked && w->pers == VT_XTERM && (mods & VT_MOD_CTRL) && vt_modify_other_keys(w->t);
        ie.ie_NextEvent = 0;
        ie.ie_Class = IECLASS_RAWKEY;
        ie.ie_SubClass = 0;
        ie.ie_Code = code;
        /* the keymap sees Alt (national characters); Left Amiga, our
         * Meta, it does not -- with meta_alt the other way round */
        ie.ie_Qualifier = (UWORD)(w->meta_alt ?
                                  (qual & ~(IEQUALIFIER_LALT | IEQUALIFIER_RALT)) :
                                  (qual & ~IEQUALIFIER_LCOMMAND));
        if (mok_ctrl)
            ie.ie_Qualifier &= (UWORD)~IEQUALIFIER_CONTROL;
        ie.ie_EventAddress = (APTR)prev;
        k = RawKeyConvert(&ie, (STRPTR)buf, sizeof(buf), w->keymap);
        for (i = 0; i < k && n < (int)sizeof(out) - 16; i++) {
            /* Meta (vt_encode_key adds the ESC for an xterm program, the
             * line editor gets it in mods), and Ctrl and Shift when the
             * keymap left Ctrl to the encoder */
            int km = vti_char_mods(w->pers == VT_XTERM, cooked, mok_ctrl, mods);
            n += encode_key(w, cooked, buf[i], km, out + n);
        }
    }
    if (n == 1 && !key) {
        /* a RIP button's hotkey sends the button's command instead of the key */
        vt_u8 rb[VT_RIP_OUT_MAX];
        int rn = vt_rip_key(w->t, out[0], rb);
        if (rn > 0) {
            w->host->input(w->user, rb, rn);
            return;
        }
    }
    if (n)
        w->host->key(w->user, out, n, key,
                     mods | ((qual & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) ? VTWIN_MOD_ALTKEY : 0));
}

/* ---- the mouse ---------------------------------------------------------------------- */

/* The text area's geometry, for vtinput's pixel-to-cell maths. */
static void geom(const vtwin *w, vti_geom *g)
{
    g->ox = w->r.ox;
    g->oy = w->r.oy;
    g->cw = w->r.cw;
    g->ch = w->r.ch;
    g->cols = w->r.cols;
    g->rows = w->r.rows;
}

/* The cell under window pixel mx, my: 0 outside the text area. */
static int cell_at(const vtwin *w, WORD mx, WORD my, int *x, int *y)
{
    vti_geom g;
    geom(w, &g);
    return vti_cell_at(&g, mx, my, x, y);
}

/* The selection to the cell under the pointer, while a drag is on. */
static void drag_to(vtwin *w, WORD mx, WORD my)
{
    int x, y;
    if (!w->dragging || w->sel_whole || !w->t || !cell_at(w, mx, my, &x, &y))
        return; /* a word or line selection is whole as it is */
    if (x == w->drag_x && y == w->drag_y)
        return;
    w->drag_x = x;
    w->drag_y = y;
    vr_select(&w->r, 1, w->drag_ax, w->drag_ay, x, y - w->r.view);
    w->drag_moved = 1;
}

/* The drag ends: on the release, when the window loses the focus, when a move comes with the left button up
 * (the release went to another window). The selection stays as it is; a click that never moved clears it. */
static void end_drag(vtwin *w)
{
    w->dragging = 0;
    if (!w->drag_moved)
        vr_select(&w->r, 0, 0, 0, 0, 0); /* a click clears the selection */
    else if (w->copy_on_select && !w->no_clipboard)
        copy_selection(w); /* the profile's copy-on-select */
}

/* Ctrl + click on a cell of an OSC 8 hyperlink: the owner opens it. 1 when
 * the click was that. */
static int link_click(vtwin *w, UWORD code, UWORD qual, WORD mx, WORD my)
{
    int x, y, n;
    const vt_cell *row;
    const char *uri;
    if (code != SELECTDOWN || !(qual & IEQUALIFIER_CONTROL) || !w->host->open_link ||
        !cell_at(w, mx, my, &x, &y))
        return 0;
    row = vt_row(w->t, y - w->r.view, &n);
    if (!row || x >= n || !(uri = vt_cell_link(w->t, &row[x])))
        return 0;
    w->host->open_link(w->user, uri);
    return 1;
}

/* Pointer moves as IDCMP_MOUSEMOVE while a drag selects or the program
 * wants them (?1003, ?1002 with a button down): ReportMouse follows. Never
 * on a window that is not ours. */
static void pointer_sync(vtwin *w)
{
    int want;
    if (!w->t || !w->win || w->foreign_window)
        return;
    want = w->dragging || vti_wants_motion(&w->mouse, w->t);
    if (want != w->pointer_on) {
        ReportMouse((BOOL)want, w->win);
        w->pointer_on = want;
    }
}

/* The pointer at window pixel mx, my: the program's motion report, when
 * it wants one for that cell. */
static void motion_to(vtwin *w, WORD mx, WORD my)
{
    int x, y, n;
    vt_u8 out[40];
    if (!cell_at(w, mx, my, &x, &y))
        return;
    n = vti_motion(&w->mouse, w->t, x, y, w->mouse_mods, out);
    if (n)
        w->host->input(w->user, out, n);
}

/* vti_button decides: reports to a program that asked for them (Shift held
 * gives the mouse back to selection, as in xterm), else drag-to-select. */
void vtwin_mouse(vtwin *w, int move, UWORD code, UWORD qual, WORD mx, WORD my, ULONG secs, ULONG micros)
{
    int x = 0, y = 0, btn, down, n, in, dclick = 0, x0, x1, y0, y1;
    vt_u8 out[40];
    if (!w->t)
        return;
    settle(w); /* the pointer's cell is the grid's again */
    if (!move && link_click(w, code, qual, mx, my))
        return; /* Ctrl + click on a hyperlink: opened, not selected or reported */
    in = cell_at(w, mx, my, &x, &y);
    w->mouse_mods = qual_mods(w, qual); /* Ctrl +16, Meta +8 in the reports */
    if (move) {
        if (w->dragging && !(qual & IEQUALIFIER_LEFTBUTTON)) {
            end_drag(w); /* the left button is up and the release never came here */
            pointer_sync(w);
        } else if (w->dragging)
            drag_to(w, mx, my);
        else
            motion_to(w, mx, my);
        return;
    }
    if (!vti_button_code(code, &btn, &down))
        return;
    if (btn == 0 && down) {
        /* the run of clicks (word, line) goes by the user's double-click time */
        dclick = (w->click_secs || w->click_micros) &&
                 DoubleClick(w->click_secs, w->click_micros, secs, micros);
        w->click_secs = secs;
        w->click_micros = micros;
    }
    if (btn == 0 && down && in && !w->r.view) {
        /* a RIP mouse field or button under the pointer answers before any report or selection */
        vt_u8 rb[VT_RIP_OUT_MAX];
        int rn = vt_rip_click(w->t, mx - w->r.ox, my - w->r.oy, rb);
        if (rn > 0) {
            w->host->input(w->user, rb, rn);
            return;
        }
    }
    switch (vti_button(&w->mouse, w->t, btn, down, x, y, in, w->mouse_mods,
                       w->dragging, dclick, out, &n)) {
    case VTI_REPORT:
        w->host->input(w->user, out, n);
        if (w->mouse.held)
            frame_start(w); /* vtwin_tick follows the pointer for ?1002 */
        break;
    case VTI_SELECT:
        w->dragging = 1;
        w->drag_x = x;
        w->drag_y = y;
        w->drag_ax = x;
        w->drag_ay = y - w->r.view;
        w->sel_whole = w->mouse.clicks > 1;
        if (w->mouse.clicks == 2 && vti_word(w->t, x, w->drag_ay, &x0, &x1)) {
            vr_select(&w->r, 1, x0, w->drag_ay, x1, w->drag_ay); /* double-click: the word */
        } else if (w->mouse.clicks == 3) {
            vti_line(w->t, w->drag_ay, &y0, &y1);                /* triple-click: the line */
            if (!vt_row(w->t, y1, &n))
                n = vt_cols(w->t);
            vr_select(&w->r, 1, 0, y0, n - 1, y1);
        } else {
            w->sel_whole = 0;
            vr_select(&w->r, 0, 0, 0, 0, 0);
            frame_start(w); /* vtwin_tick follows the pointer */
        }
        w->drag_moved = w->sel_whole; /* a word or line stays selected on release */
        break;
    case VTI_SELECT_END:
        end_drag(w);
        break;
    case VTI_PASTE:
        if (!w->no_clipboard)
            paste(w); /* middle-click: the clipboard, as Right Amiga V */
        break;
    default:
        break;
    }
    pointer_sync(w);
}

/* The mouse wheel (vti_wheel decides): the program's report when it asked
 * for the mouse, otherwise the scrollback (the spec's wheel_scroll). */
void vtwin_wheel(vtwin *w, int up, UWORD qual, WORD mx, WORD my)
{
    int n, lines;
    vt_u8 out[40];
    vti_geom g;
    if (!w->t)
        return;
    geom(w, &g);
    n = vti_wheel(&g, w->t, w->r.view, up, qual_mods(w, qual), mx, my, out, &lines);
    if (n) {
        w->host->input(w->user, out, n);
        return;
    }
    if (w->wheel_scroll)
        set_view(w, w->r.view + lines);
}

/* Find: scroll the view to the line a match is on. A match in the live grid
 * brings the view back to the live output (the line is already showing), a
 * match in the scrollback puts the line on the last row of the window so
 * what follows it is readable. Repeating with the same query carries on from
 * the line after the last hit and wraps at the newest line. */
void vtwin_select_all(vtwin *w)
{
    if (!w->t || !w->win)
        return;
    /* grid coordinates now: the scrollback is above row 0 */
    vr_select(&w->r, 1, 0, -vt_scrollback_lines(w->t), vt_cols(w->t) - 1, vt_rows(w->t) - 1);
}

void vtwin_clear_scrollback(vtwin *w)
{
    if (!w->t)
        return;
    if (w->r.view)
        set_view(w, 0); /* the view was in what goes */
    vr_select(&w->r, 0, 0, 0, 0, 0);
    vt_clear_scrollback(w->t);
    vtwin_knob_sync(w); /* no scrollback: the knob fills the track */
}

void vtwin_reset(vtwin *w)
{
    if (!w->t || !w->win)
        return;
    vr_select(&w->r, 0, 0, 0, 0, 0);
    vt_reset(w->t);
    vtwin_apply_settings(w); /* the window's own settings again, drawn whole */
}

/* the next designed (not scaled) size of the window's font up (dir 1) or
 * down (-1), within 6..64 pixels: 0 when there is none. The sizes are the
 * face's: a pair's square font is its tall face's (TopazPro 16 is topaz
 * 8: down from it is topaz 11), and on square pixels the pair's square
 * font is one of the sizes (up from topaz 11 is TopazPro 16) -- stepping
 * TopazPro alone found nothing either way (rig 2026-10-03, menus_rig). */
int vtwin_font_step(vtwin *w, int dir)
{
    fontpair_choice tall, sq;
    char family[40], best[40];
    WORD cur, s, best_size = 0;
    if (!w->t || !w->win || !w->font || w->given_font)
        return 0;
    cur = w->font->tf_YSize;
    fontpair_choose((const char *)w->font->tf_Message.mn_Node.ln_Name, cur, 0, 1, &tall);
    strncpy(family, tall.name, sizeof(family) - 1);
    family[sizeof(family) - 1] = 0;
    if (w->aspect_known && !w->aspect_off) {
        fontpair_face(family, w->square, w->square_fits, &sq);
        if (sq.changed && (dir > 0 ? sq.size > cur : sq.size < cur)) {
            strncpy(best, sq.name, sizeof(best) - 1);
            best[sizeof(best) - 1] = 0;
            best_size = (WORD)sq.size;
        }
    }
    for (s = (WORD)(cur + dir); s >= 6 && s <= 64; s = (WORD)(s + dir)) {
        struct TextFont *f;
        if (best_size && (dir > 0 ? s >= best_size : s <= best_size))
            break; /* the pair's font is nearer */
        if ((f = open_font(family, s, 1)) != 0) {
            CloseFont(f);
            strcpy(best, family);
            best_size = s;
            break;
        }
    }
    if (!best_size)
        return 0;
    return vtwin_set_font(w, best, best_size);
}

/* FULLSCREEN: the window is the screen and stays so (shrinking it left a bare
 * screen around it, the menu-outside-the-window bug, 69b112f), so a size is
 * reached through the font: the largest designed size of the font's face
 * whose grid is at least cols x rows (the closest grid that is not smaller),
 * set through vtwin_set_font, the /font-size path. The estimate from the
 * window's inner area is checked against the grid the renderer made; a size
 * that comes out short is stepped down from. 0 when no size fits (the font
 * stays). */
static int fullscreen_size(vtwin *w, int cols, int rows)
{
    struct Window *win = w->win;
    fontpair_choice tall;
    char family[40];
    WORD s, cur;
    long aw, ah;
    if (!w->font || w->given_font)
        return 0;
    cur = w->font->tf_YSize;
    fontpair_choose((const char *)w->font->tf_Message.mn_Node.ln_Name, cur, 0, 1, &tall);
    strncpy(family, tall.name, sizeof(family) - 1);
    family[sizeof(family) - 1] = 0;
    aw = win->Width - win->BorderLeft - win->BorderRight;
    ah = win->Height - win->BorderTop - win->BorderBottom - w->inset_top;
    for (s = 64; s >= 6; s--) {
        struct TextFont *f = open_font(family, s, 1);
        int fits;
        if (!f)
            continue;
        fits = f->tf_XSize > 0 && f->tf_YSize > 0 && aw / f->tf_XSize >= cols && ah / f->tf_YSize >= rows;
        CloseFont(f);
        if (!fits)
            continue;
        if (s == cur && w->r.cols >= cols && w->r.rows >= rows)
            return 1; /* the font already in use is the closest */
        if (vtwin_set_font(w, family, s) && w->r.cols >= cols && w->r.rows >= rows)
            return 1;
    }
    return 0;
}

int vtwin_set_size(vtwin *w, int cols, int rows)
{
    struct Window *win = w->win;
    WORD ww, wh;
    if (!w->t || !win || cols < 1 || rows < 1)
        return 0;
    if ((win->Flags & WFLG_BACKDROP) && (win->Flags & WFLG_BORDERLESS) && win->LeftEdge == 0 && win->TopEdge == 0 &&
        win->Width == win->WScreen->Width && win->Height == win->WScreen->Height)
        return w->rect_on ? 0 : fullscreen_size(w, cols, rows); /* a split's font is the slot's (slot_font_share), not one pane's */
    /* NS5.3 (owner 2026-10-19): in a split the size is the whole window's
     * grid -- the same borders and bar (a pane's inset_top is the bar's) --
     * and the host re-lays the panes on IDCMP_NEWSIZE, as after a drag */
    ww = (WORD)(win->BorderLeft + win->BorderRight + cols * w->r.cw);
    wh = (WORD)(win->BorderTop + win->BorderBottom + w->inset_top + rows * w->r.ch);
    if (ww > win->WScreen->Width || wh > win->WScreen->Height)
        return 0; /* the screen is too small for it */
    ChangeWindowBox(win, (WORD)(win->LeftEdge + ww > win->WScreen->Width ? win->WScreen->Width - ww : win->LeftEdge),
                    (WORD)(win->TopEdge + wh > win->WScreen->Height ? win->WScreen->Height - wh : win->TopEdge),
                    ww, wh);
    return 1; /* the grid follows on IDCMP_NEWSIZE */
}

int vtwin_find(vtwin *w, const char *q)
{
    long row, from;
    if (!w->t)
        return 0;
    if (q && q[0]) {
        strncpy(w->find_q, q, sizeof(w->find_q) - 1);
        w->find_q[sizeof(w->find_q) - 1] = 0;
        w->find_next = VT_ROW_NONE; /* a new query starts at the oldest line */
    }
    if (!w->find_q[0])
        return 0;
    if (w->find_next == VT_ROW_NONE)
        from = -vt_scrollback_lines(w->t);
    else
        from = w->find_next;
    row = vt_find(w->t, w->find_q, from);
    if (row == VT_ROW_NONE) {
        /* wrap to the oldest line and try once more, so a repeated find
         * cycles instead of stopping at the end */
        if (w->find_next == VT_ROW_NONE)
            return 0;
        row = vt_find(w->t, w->find_q, -vt_scrollback_lines(w->t));
        if (row == VT_ROW_NONE)
            return 0;
    }
    if (row >= vt_rows(w->t)) {
        /* the scan reports the row a match starts on, which for a query that
         * crossed a wrap can be the row above: land on the last line of the
         * window so the whole hit is readable */
        row = vt_rows(w->t) - 1;
    }
    w->find_next = row + 1;
    if (row >= 0)
        set_view(w, 0); /* the live grid: it is on screen already */
    else
        set_view(w, -row + w->r.rows - 1);
    return 1;
}

/* ---- the scroll bar (SB1) ------------------------------------------------------ */

/* The view moved by the user (keys, wheel, find, the scroll bar): drawn,
 * the cursor back on the live screen, the knob following. */
static void set_view(vtwin *w, int lines)
{
    WORD was = w->r.view;
    vr_set_view(&w->r, lines);
    if (was && !w->r.view)
        vr_cursor_on(&w->r); /* back on the live screen: its cursor too */
    vtwin_knob_sync(w);
    anim_kick(w); /* back on the live screen: a paused animation plays on */
}

/* Cheap: a few integer operations and a compare; the owner's gadget is
 * touched only when the knob looks different. */
void vtwin_knob_sync(vtwin *w)
{
    sbar_knob k;
    if (!w->t || !w->win || w->r.off || !w->host || !w->host->knob)
        return;
    sbar_from_view(&k, vt_scrollback_lines(w->t), w->r.rows, w->r.view,
                   (vt_modes(w->t) & VT_MODE_ALT_SCREEN) != 0);
    if (w->knob_valid && sbar_equal(&k, &w->knob))
        return;
    w->knob = k;
    w->knob_valid = 1;
    w->host->knob(w->user, &k);
}

void vtwin_knob_resend(vtwin *w)
{
    w->knob_valid = 0;
    vtwin_knob_sync(w);
}

void vtwin_knob_moved(vtwin *w, unsigned long top)
{
    if (!w->t || !w->win)
        return;
    if (!w->knob_valid)
        vtwin_knob_sync(w); /* the units the knob is in */
    set_view(w, sbar_to_view(&w->knob, vt_scrollback_lines(w->t), top));
}

void vtwin_knob_lines(vtwin *w, int n)
{
    if (!w->t || !w->win || !w->knob.live)
        return; /* the alternate screen, no scrollback: the arrows do nothing */
    set_view(w, w->r.view + n);
}
