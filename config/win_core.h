/* The pure part of the win: action kind (config/keymap.c win_arg_ok is its text check): the verb parse and all the
 * window geometry arithmetic. No OS headers, no Amiga types: the commodity (patina/win.c) copies a window's box
 * into a win_box, calls these, and hands the result to Intuition. Host-tested by tests/test_win.c. */
#ifndef PATINA_WIN_CORE_H
#define PATINA_WIN_CORE_H

#define WIN_STEP      32   /* move / size without a pixel count */
#define WIN_RING_MAX  8    /* windows win:save remembers; the oldest is dropped */

typedef enum {
    WV_NONE = 0, WV_CYCLE, WV_FRONT, WV_BACK, WV_ZIP, WV_FULLWIDTH, WV_FULLSCREEN, WV_SAVE, WV_RESTORE,
    WV_MOVE, WV_SIZE, WV_FOCUS, WV_CLOSEDRAWERS, WV_SCREEN, WV_TITLE, WV_SNAP
} win_verb;

typedef enum {
    WA_NONE = 0, WA_LEFT, WA_RIGHT, WA_UP, WA_DOWN, WA_NEXT, WA_PREV, WA_WORKBENCH, WA_BACK,
    WA_TOGGLE, WA_SHOW, WA_HIDE, WA_TL, WA_TR, WA_BL, WA_BR, WA_CENTER
} win_arg;

typedef struct win_cmd {
    win_verb verb;
    win_arg arg;
    int pixels;            /* move / size: the step, WIN_STEP when none was given */
} win_cmd;

/* The text after "win:". 1 and *c filled when text is one of the closed forms, else 0 and *c cleared. */
int win_parse(const char *text, win_cmd *c);

typedef struct win_box {
    int left, top, width, height;
    int minw, minh;        /* Intuition's MinWidth / MinHeight */
    int maxw, maxh;        /* MaxWidth / MaxHeight; 0 or less means the screen is the limit */
    long screen;           /* opaque id of the screen the window sits on */
} win_box;

typedef struct win_screen {
    int width, height;
    int title;             /* height of the screen's title bar: fullscreen starts below it */
    int bottom;            /* height reserved at the screen's bottom edge (the Patina bar, win_strut); 0 when none */
} win_screen;

/* The work area every layout, snap and fullscreen uses: the screen below its title bar and above its bottom reserve,
 * inset by gap on every side. */
void win_work_area(const win_screen *s, int gap, int *x0, int *y0, int *w, int *h);

/* The bottom reserve a window makes: its height when the box spans the screen's width, sits below the top edge and ends
 * on the screen's bottom edge (the Patina bar), else 0. */
int win_strut(const win_box *b, const win_screen *s);

/* The usable area of a screen: from below its title bar to above its bottom reserve, full width (what a notice or a
 * window may use without covering the title bar or the Patina bar). Fills b's left, top, width and height only. */
void win_usable(const win_screen *s, win_box *b);

/* 1 when the title is one of Winner's own windows ("Winner": menu, viewer, panel; "Winner bar": the bar) or the same two
 * names with APP_NAME ("Patina" by default, the titles of up-patina 1.6 and older): never a
 * target of the win verbs, never tiled. */
int win_is_patina(const char *title);

/* IPREFS-FOREIGN-WINDOWS (desk_dos.c dk_foreign_windows): 1 when a Workbench-screen window counts as another program's: not a
 * backdrop (Workbench, Directory Opus root), not a Workbench window (wbench: WFLG_WBENCHWINDOW, the Workbench root and drawers, which
 * Workbench closes itself on CloseWorkBench) and not Patina's own (the bar closes itself through the WBRESET patch). */
int desk_window_foreign(int backdrop, int wbench, const char *title);
/* S85-DOPUS-CLOSEWB: 1 when the window's task is Directory Opus's (process name "dopus_..."). DOpus patches CloseWorkBench: on the
 * IPrefs reset it closes its own windows, retries the close and reopens them (DOpus source misc.c check_closescreen, event_loop.c
 * MAIN_CLOSEWB), so they do not stall the reset. Not the hidden clock: Hide clears DOpus's main window and skips that path. */
int desk_task_dopus(const char *task);
/* DOPUS-SPLASH-HOLD: the DOpus boot splash (rig 7, DOpus 5.104: the only window titled "Directory Opus"; listers carry
 * their path, button banks no title) */
int desk_window_splash(int backdrop, int wbench, const char *title);

/* ---- BAR-STRIP-RESERVE: what the OpenWindow patch (strut_patch.c) does with a window's requested box ---------------
 * The request is read from the NewWindow / tag list by the patch; everything below is pure. */
typedef struct win_strut_req {
    win_box box;           /* the requested outer box (left, top, width, height) and minh / minw */
    int desktop;           /* 1 for the Workbench root window or a backdrop desktop (bar_is_desktop) */
    int backdrop;          /* WFLG_BACKDROP */
    int borderless;        /* WFLG_BORDERLESS */
    int dragbar;           /* WFLG_DRAGBAR */
    int sizegad;           /* WFLG_SIZEGADGET */
} win_strut_req;

typedef enum {
    WSC_PASS = 0,          /* left alone: popups, the bar itself, a full-screen terminal, no strip on this screen */
    WSC_DESKTOP,           /* the Workbench root window: keeps its top, its bottom moves above the strip */
    WSC_BORDERED           /* a window with a drag bar or size gadget: moved up, then shrunk, out of the strip */
} win_strut_cls;

/* How a request is treated on screen s (s->bottom is the strip height, 0 = no strip: always PASS). */
win_strut_cls win_strut_class(const win_strut_req *r, const win_screen *s);

/* The box a request gets: PASS leaves b alone. DESKTOP shortens the height so the bottom is the usable bottom.
 * BORDERED moves the window up so it ends above the strip (top never above the title bar), then shrinks it to the
 * usable height, never below b->minh. Idempotent. 1 when b changed. */
int win_strut_clamp(win_strut_cls c, win_box *b, const win_screen *s);

/* BAR-STRIP-RESERVE: a window already open when the strip appears (opened before the bar, across BAR OFF / ON, or a Workbench
 * reset). Same class and clamp as at open time, but only a bordered window is moved: the desktop has its own pass and the
 * rest is left alone. 1 when b changed (b is the new box). */
int win_strut_reflow(const win_strut_req *r, win_box *b, const win_screen *s);

/* STRUT-REFLOW-RESTORE: BAR OFF puts a reflowed window back. now is its box at BAR OFF, set the box the reflow gave it, old
 * the box it had before. Only a window the user has not moved or sized since (now equals set in left, top, width, height)
 * is restored: 1 and *out = old, else 0 and *out untouched. */
int win_strut_restore(const win_box *now, const win_box *set, const win_box *old, win_box *out);

/* win:snap: the box of one zone of the work area. WA_LEFT / WA_RIGHT / WA_UP / WA_DOWN halves, WA_TL / WA_TR / WA_BL /
 * WA_BR quarters (cells split at (size - gap) / 2, the remainder pixel to the right / bottom cell), WA_CENTER keeps the
 * window's size and centres it. Every size goes through win_fit. 1 when the box changed, 0 when not or arg is no zone. */
int win_snap(win_box *b, win_arg arg, int gap, const win_screen *s);

/* A limit of one dimension: v held to the window's Min / Max and to room (the screen's space from the window's edge), at least 1. */
int win_fit(int v, int min, int max, int room);

/* Each returns 1 when the box changed, 0 when it did not (a no-op is not an error). */
int win_move(win_box *b, win_arg dir, int pixels, const win_screen *s);   /* clamped inside the screen */
int win_size(win_box *b, win_arg dir, int pixels, const win_screen *s);   /* left/up shrink, right/down grow; min, max, screen */
int win_fullwidth(win_box *b, const win_screen *s);                       /* left 0, the screen's width */
int win_fullscreen(win_box *b, const win_screen *s);                      /* the area between the title bar and the bottom reserve */

/* 1 when a window is a full-screen terminal's: backdrop and borderless (the handler's FULLSCREEN window,
 * create_window in handler/vtcon_handler.c) and exactly the screen's size at 0,0. */
int win_is_fullscreen_terminal(int backdrop_borderless, int left, int top, int width, int height, const win_screen *s);

/* win:save / win:restore: a ring of the last WIN_RING_MAX windows, keyed by an opaque id (the window pointer). */
typedef struct win_ring {
    long id[WIN_RING_MAX];
    win_box box[WIN_RING_MAX];
    int n;                 /* used slots, oldest first */
} win_ring;

void win_ring_clear(win_ring *r);
void win_save(win_ring *r, long id, const win_box *b);          /* saving an id again replaces it and makes it the newest */
int win_restore(const win_ring *r, long id, win_box *out);      /* 1 and *out when id is in the ring (left kept there) */

/* win:focus: the index in boxes[0..n-1] of the nearest window in dir (WA_LEFT, WA_RIGHT, WA_UP, WA_DOWN), measured
 * between centres; WA_NEXT / WA_PREV step by array index and wrap. Never the target itself, never a box on another
 * screen than boxes[target]. -1 when there is none. */
/* K5a: a target ticket stands only while its window is still a usable target and its box (left, top, width,
 * height) is the one recorded when the menu opened; anything else and the verb must refuse. */
int win_ticket_valid(int usable, const win_box *taken, const win_box *now);

int win_pick(const win_box *boxes, int n, int target, win_arg dir);

#endif
