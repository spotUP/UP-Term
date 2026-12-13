/* vtcon-handler: a DOS console handler (XCON:) on the vtengine.
 *
 * One process per window, like the ROM CON: -- DOS starts a new process
 * for every Open() because the handler never sets dn_Task. The first
 * packet is the startup packet, then FINDINPUT/FINDOUTPUT/FINDUPDATE with
 * the full name (XCON:x/y/w/h/title/options). Open("*") from the shell
 * running in the window reaches the same process through pr_ConsoleTask.
 *
 * Packets: matrix section 7.1 (thoughts/shared/research/
 * 2026-09-28_console-conformance-matrix.md). Options, in addition to the
 * CON: ones (CLOSE, WAIT, AUTO, SCREEN name, BACKDROP, NODRAG, NOBORDER,
 * NOSIZE, INACTIVE, SIMPLE, SMART): XTERM, AMIGA, PCANSI pick the
 * personality (XTERM is the default of XCON:), LATIN1 / CP437 make XTERM
 * take Latin-1 bytes (ixemul programs) or CP437 (programs drawing for an
 * IBM font, like BitchX) instead of UTF-8, FONT name/size.
 *
 * Built without a C startup: handler/handler_start.s, linked first, jumps
 * to `handler_entry`, so the order of functions here does not matter.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <exec/interrupts.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/filehandler.h>
#include <dos/dostags.h>
#include <dos/notify.h>
#include <devices/console.h>
#include <devices/conunit.h>
#include <devices/timer.h>
#include <devices/inputevent.h>
#include <devices/input.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/displayinfo.h>
#include <graphics/layers.h>
#include <graphics/gfxbase.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/console.h>
#include <proto/diskfont.h>
#include <proto/gadtools.h>
#include <libraries/gadtools.h>
#include <proto/timer.h>
#include <proto/datatypes.h>
#include <datatypes/datatypes.h>
#include <datatypes/pictureclass.h>
#include <clib/alib_protos.h>

#include <string.h>
#include "../engine/vtengine.h"
#include "../render/amiga_render.h"
#include "../copper/ca.h"
#include "../render/vtwin.h"
#include "../render/painter.h"
#include "../render/vtinput.h"
#include "../render/own_pens.h"
#define PEN_ORDER 3 /* con.pen_opts: the OP_* pen-order bits */
#define PEN_EIGHT 4 /* con.pen_opts: eight-color-screen = on */
#include "../device/upc_public.h"
#include "../device/upc_core.h"
#define UPASSIGN_DOS
#include "../config/upassign.h"
#include "sbar_gad.h"
#include "clip.h"
#include "lineedit.h"
#include "complete.h"
#include "histfile.h"
#include "complete_core.h"
#include "menu_ids.h"
#include "menu_def.h"
#include "keymap_act.h"
#include "upreq.h"
#include "frontscr.h"
#include "pubscr.h"
#include "upactive.h"
#include "../config/keymap_load.h"
#include "slash.h"
#include "ripglue.h"
#include "dlsave.h"
#include "winspec.h"
#include "tabprog.h"
#include "tabslot.h"
#include "../config/amconf_dos.h"
#include "../demo/updemo.h"
#include "brk.h"
#include "ttyown.h"
#include "closeeof.h"
#include "waitset.h"
#include "vtcon_packets.h"
#include "../tty/ldisc.h"
#include "../config/splits_state.h"
#include "../config/termurl.h"
#include "../config/upconf.h"
#include "../prefs/prefs_core.h"
#include "../prefs/settings_def.h"
#include "upterm_version.h"
#include "screenreq.h"
#include "wbpark.h"
#include "screennotify.h"

/* rexx/rexxio.h: ARexx PUSH and QUEUE */
#ifndef ACTION_FORCE
#define ACTION_FORCE 2001L /* the V47 Shell: a command line into the console's input */
#endif
#ifndef ACTION_STACK
#define ACTION_STACK 2002L
#define ACTION_QUEUE 2003L
#endif

struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Device *ConsoleDevice;
struct Library *DiskfontBase;
struct Library *GadToolsBase; /* the window's menu (may be 0: no menu) */
struct Library *DataTypesBase; /* picture.datatype, opened by the picture worker per decode */
struct Library *LayersBase; /* LockLayer, for the renderer's planar path */
struct Library *ScreenNotifyBase; /* optional: the window leaves a closing Workbench (wb_msgs) */
struct Device *TimerBase; /* for ReadEClock in the debug profile */

static LONG handler_main(void);

/* The entry point (handler_start.s jumps here). */
LONG handler_entry(void)
{
    SysBase = *(struct ExecBase **)4L;
    return handler_main();
}

/* Build fingerprint, readable with `version L:vtcon-handler`: the base
 * version and build day (upterm_version.h, written by the Makefile). VTCON_BUILD
 * is the git revision, passed bare (vc drops quotes on its way to the
 * compiler) and turned into a string here. */
#ifndef VTCON_BUILD
#define VTCON_BUILD unknown
#endif
#define STR2(x) #x
#define STR(x) STR2(x)
static const char vers[] = "$VER: vtcon-handler " UPTERM_VERSION " (" UPTERM_DATE ") " STR(VTCON_BUILD);

/* ---- the console ----------------------------------------------------------- */

#define IN_MAX 4096
#define READ_Q 16

#define TAB_MAX 9 /* tabs in one window */

/* /theme with no name (W30): the themes drawer's list under the line
 * (lineedit's le_menu), the chosen entry's colours on the window once the
 * bar rests (le_menu_rested on the frame clock: a theme is a full repaint,
 * and holding Down put every theme passed on the window -- owner
 * 2026-10-05), Escape putting the window's own back at once. Allocated with
 * the names after it while the list is up and until the last theme read
 * is in. */
struct theme_menu {
    le_menu m;
    ULONG fg, bg, cur, sfg, sbg, pal[16]; /* the window's colours when it opened */
    int asked;                   /* the entry a read is out for (-1 none) */
    int last;                    /* the entry read and taken last, a theme or not (-1 none) */
    int shown;                   /* the entry whose colours the window has (-1: its own) */
    int end;                     /* LE_MENU_TAKE / _CANCEL once the list is closed */
    char shown_path[COMPLETE_MAX]; /* the file `shown` was read from */
};

/* A split tab built again at open from ENV:up-term/splits (split-restore
 * layout / programs): the file as read, the split steps lay_steps found
 * for it, and how far the build is. The host's pane is build pane 0 and
 * types dir0, the first pane's directory, itself; each split after it
 * spawns its shell in its own pane's directory. */
struct splits_rest {
    splits_state s;
    char dir0[SPLITS_CWD_MAX];      /* pane 0's AmigaDOS directory, "" none */
    int n, step, wait, started;     /* panes; the next step; its spawn serial (0 none) */
    int from[LAY_MAX_PANES], dir[LAY_MAX_PANES], leaf[LAY_MAX_PANES]; /* lay_steps' */
};

typedef struct con {
    struct MsgPort *port;
    vtwin w;                     /* the window: engine, renderer, fonts, frame clock (render/vtwin.h) */
    struct Screen *locked;       /* the public screen we opened on */
    int opens;
    int raw;
    int medium;                  /* V47 medium mode (SetMode 2): cooked, but TAB reports at once */
    int wait_close;              /* WAIT: keep the window after the last Close */
    int closing;                 /* close gadget clicked */
    int eof;                     /* Ctrl-\ or close gadget in cooked mode */
    brk brk;                     /* who gets Ctrl-C/D/E/F (brk.h) */
    /* termios mode (ACTION_VTCON_TCSETA): a Unix program's line discipline */
    ldisc ld;
    ttyown own;                  /* in termios mode, and whose (ttyown.h) */
    int tty_ocol;                /* output column, for OXTABS */
    struct timerequest *rtimer;  /* VTIME for the first waiting read */
    int rtimer_busy, rtimer_fired;
    struct timerequest *ztimer; /* once a second after a Workbench reopen: window back in front (wbpark_retry) */
    int ztimer_busy;
    vt_u8 obuf[2048];            /* OPOST output of one chunk */
    /* bytes ready for Read (complete lines in cooked mode) */
    vt_u8 in[IN_MAX];
    int in_len;
    le_line le;                  /* the line being edited (cooked mode) */
    le_ahead ahead;              /* keys typed while no reader asks (le_ahead_key) */
    struct DosPacket *reads[READ_Q];
    int nreads;
    struct Task *held[8];        /* ACTION_VTCON_HOLD: their reads wait */
    int nheld;
    waitset waitchar;                /* WAIT_CHAR, one per task (waitset.h) */
    struct MsgPort *timer_port;
    struct timerequest *timer;
    int timer_open, timer_busy;
    struct IOStdReq *rom_io;     /* ROM console unit for DISK_INFO callers */
    struct MsgPort *input_port;  /* input.device: size events for ixemul's SIGWINCH */
    struct IOStdReq *input_io;
    struct Interrupt winch_irq;  /* our input handler (priority 20), see post_sizewindow */
    struct InputEvent winch_ev;  /* the size event it adds to the chain */
    volatile UBYTE winch_pending;
    UBYTE winch_added;
    volatile UBYTE winch_closing; /* teardown started: name no window again */
    struct MsgPort *rom_port;
    /* window spec */
    WORD wx, wy, ww, wh;
    winspec_opts wopt; /* CELLS / CENTRE / FRONT / CLOSEINACTIVE (winspec.h) */
    char screen[64];
    ULONG wflags;
    /* a screen of its own (OWNSCREEN, FULLSCREEN, PUBSCREEN name; plan
     * 2026-10-03-screens-and-dctelnet.md P1): 0 none, 1 own, 2 full screen */
    int own_screen;
    char pubname[32];            /* PUBSCREEN name; "" = UP-Term, UP-Term.2 ... */
    ULONG mode_id;               /* SCREENMODE 0x...; INVALID_ID = the Workbench's */
    int depth;                   /* DEPTH n; 0 = 4 on a native screen, 8 on a card */
    struct Screen *myscreen;     /* the screen opened for this window */
    screenreq screen_want;       /* a move to another screen kind asked for: done after the IDCMP loop */
    wbpark wb;                   /* the window is closed while the Workbench closes (screennotify) */
    int tab_parked;              /* a tab: the host's window is closed for a Workbench close (TM_PARK) */
    struct MsgPort *sn_port;     /* screennotify.library's Workbench messages */
    APTR sn_handle;              /* our Workbench client; 0 = none */
    WORD wb_box[4];              /* the parked window's left, top, width, height */
    int wb_box_on;               /* create_window reopens at wb_box */
    struct Screen *screen_closing; /* ours, its close refused (a visitor still on it): tried again */
    int inactive;
    int auto_open;               /* AUTO: no window until the first read or write */
    int auto_held;               /* DISK_INFO holds an AUTO window open until UNDISK_INFO (V47) */
    int auto_shut;               /* the close gadget shut an AUTO window: close it after idcmp() */
    int spec_parsed;
    char profile[UC_NAME];       /* the config profile (spec's PROFILE; "default") */
    char term[32];               /* W46: TERM told to vsh's programs ("": vsh's own, vtcon) */
    char colors[8];              /* W46: rgb | 256 ("": not told) */
    char link_open[UC_MAX_VALUE]; /* the profile's link-open, or /link-open's ("": OpenURL %s) */
    int nerd_ttf;                /* FONTS:SymbolsNerdFontMono.ttf exists, found by a worker (no DOS call on the handler process) */
    char *theme_text;            /* ENV:up-term/theme-active as read (Patina theme), 0 none: beats the profile's colours */
    long theme_len;
    int font_spec;               /* the spec's FONT or a slash /font chose the font: the Patina theme's Shell Font does not replace it */
    int colours_spec;            /* the spec chose colours (DARK/FG/BG/LIGHT): it beats the profile */
    ULONG spec_fg, spec_bg;      /* the colours before any profile (a profile switch starts there) */
    upconf *save_work;           /* Save settings to profile: the table once the file is written
                                  * (while the worker writes it; then the window's c->conf) */
    /* tabs (plans/2026-10-03-tabs.md): a host owns the window, a tab is a
     * process drawing into it */
    struct Window *own_win;      /* the window this process opened and owns (0: a tab's) */
    char tab_host[48];           /* TAB name: become a tab of that host */
    int is_tab;                  /* a tab: the window is its host's */
    int hides;                   /* host: the HIDEs the old slot's panes have not answered yet */
    int drag;                    /* host: 1 + the divider (layout node) the pointer drags, 0 none */
    int drag_slot;               /* host: the slot that divider is in */
    int shown;                   /* a tab: in the active slot (draws) */
    int focused;                 /* a tab: shown and has the keys (its menus on the window) */
    int pane_serial;             /* a tab: PANE n, the split its host spawned it for (0: a tab) */
    struct MsgPort *tab_port;    /* host: its public port (tabs register); tab: from its host */
    struct MsgPort *tab_reply;   /* replies to the messages this process sent */
    struct MsgPort *host_pub;    /* a tab: its host's public port */
    struct RastPort tab_rp;      /* a tab: its own RastPort on the shared window */
    tab_slot slots[TAB_MAX];     /* host: its tabs in bar order, each its split panes, itself among them */
    int ntabs, active;
    struct {
        int serial, dir;         /* the spawn's serial (0: entry free), LAY_RIGHT / LAY_DOWN */
        struct con *from;        /* the pane split */
    } split_wait[LAY_MAX_PANES]; /* host: splits spawned, their pane not registered yet */
    int spawn_serial;            /* host: the last spawn's serial (the PANE number, the script's name) */
    slash_state st;              /* the action counters (slash.h): the host's own, a tab's copy of it */
    int host_only;               /* host: its own shell ended, it keeps the window for the tabs */
    char tab_name[32];           /* host: its public port's name */
    struct MsgPort *watch_port;  /* the live-update watcher's replies (watch_worker) */
    struct watch_msg *watch;
    struct Process *watch_task;
    int watch_held;              /* the window has the message (the watcher waits for it) */
    struct rip_state *rs;        /* RIP-7b: made when the profile's rip setting is not Off (rip_apply) */
    upconf *conf;                /* the user config, read at startup (config/upconf.h) */
    struct Window *foreign;      /* WINDOW 0xaddr: not ours to open or close */
    struct MsgPort *comp_port;   /* Tab completion and command lookups answer here */
    struct complete_req *comp;   /* Tab */
    struct complete_path *path;  /* s61: the opener's path, copied at the first Open (0: C: alone) */
    struct complete_req *check;  /* is the first word a command */
    struct complete_req *hist;   /* history file: load at open, append per line */
    int hist_busy;
    long hist_filesize;          /* HISTFILESIZE from the shell: lines kept in the file (0: HISTORY_KEEP) */
    char *hist_file;             /* the shell's HISTFILE (VTCON_HIST_FILE, AllocVec), 0 the console's default
                                  * (histfile.h); the history worker reads it, so it changes only when that is idle */
    char *hist_file_next;        /* hist_file_switch: the name to take when the worker is done (0 the default) */
    int hist_file_switch;
    int hist_reload;             /* the list was made bigger: read the file again when the worker is free */
    char hist_queue[512];        /* lines waiting for the file, '\n'-ended */
    int hist_queue_len;
    int comp_busy, check_busy;
    int cd_gated;                /* a read waits for a lookup's DupLock (comp_start) */
    int style_save;              /* STYLE_SAVE_*: a look chosen in the menu, for the profile (style_save_run) */
    /* W21: ghost text from completion candidates, looked up off the key
     * path: the request (its names stay as the directory's listing), the
     * directory it lists, and what the pending look-up is for */
    struct complete_req *ghost;
    int ghost_busy, gdir_ok, gkind;
    unsigned long gkey;
    char gdir[COMPLETE_MAX];
    char gword[COMPLETE_MAX];
    char checked[64];            /* the first word last sent to check */
    char *words[3];              /* ACTION_VTCON_WORDS lists by kind (1, 2), AllocVec'd */
    long words_len[3];
    struct Task *words_owner;    /* the shell that sent them: valid while it lives */
    struct Task *comp_armed;     /* V93: the shell whose prompt Read a Tab may answer with the marker */
    int marker_out;              /* V93: the marker went to it; its ACTION_VTCON_COMPLETE is awaited */
    int reader_shell;            /* the last ACTION_READ came from a shell (W31: colour its first word) */
    int tabs;                    /* Tabs in a row */
    int split_restore;           /* profile split-restore: PREFS_SPLIT_OFF / _LAYOUT / _PROGRAMS,
                                  * what a split tab keeps when the window opens again */
    struct splits_rest *rest;    /* the saved split being built again, 0 none */
    struct complete_req *splits; /* the worker's ENV:up-term/splits write */
    int splits_busy;
    int kingcon;                 /* profile completion = kingcon: KingCON's keys and
                                  * selection window (research/2026-10-02_kingcon-completion.md) */
    unsigned long edits;         /* keys that changed the line so far */
    unsigned long comp_edits;    /* edits when the running completion started */
    int comp_default;            /* V93: the shell said DEFAULT; the lookup waits for its next Read (cc_default_step) */
    int comp_partial;            /* W22: the last command completion was partial (1 unix,
                                  * 2 kingcon): asked again when the warm-up ends */
    unsigned long partial_edits; /* edits after its answer: a key since drops the refine */
    unsigned long partial_gen;   /* complete_warm_gen() its lookup saw */
    int next_cold;               /* the next completion may read a directory (the refine) */
    int partial_now;             /* no warm-up to wait for: refine at once */
    struct Menu *menustrip;     /* the window's menu (GadTools), 0 without one */
    /* the scroll bar (SB1): the window owner's gadget in its right border,
     * showing the active terminal's knob (a tab's arrives by TM_KNOB) */
    UBYTE sbar_on;               /* the setting: profile scrollbar = show | hide, the menu (UBYTE: packed with the border bytes under the con size bound) */
    UBYTE border_on;             /* the setting: profile window-border = on | off, Settings > Window border, /border */
    UBYTE title_on;              /* the setting: profile window-title = on | off (with the border off), Settings > Window title bar, /titlebar */
    UBYTE border_want;           /* screen_pending reopens the window with or without its border */
    UBYTE knob_last_valid;       /* knob_last holds a knob (packed here, see sbar_on) */
    UBYTE pen_opts;              /* bits 0-1 pen-order (theme or profile, OP_* in render/own_pens.h), PEN_EIGHT eight-color-screen = on; one byte: the con size bound has no room left */
    UWORD border_bits;           /* the gadget flags (all in the low word) the border took away, given back when it returns */
    sbar_gad sbar;
    sbar_knob knob_last;         /* the knob the window shows, for a scroll bar turned on */
    char *menu;                  /* the last completion's names (COMPLETE_NAMES, made at the first menu) */
    int menu_len, menu_n, menu_i, menu_start;
    struct theme_menu *tm;       /* /theme's list (W30), 0 when none */
    int line_held;               /* a typed /theme's empty line waits for its list to close */
    int km_user;                 /* this window counted itself in g_km_users (the shared keymap) */
    char *theme_file;            /* the theme file the window has (COMPLETE_MAX; 0: none yet):
                                  * the next theme requester and list start in its drawer */
    /* the find prompt (Right Amiga F): its own small window, open while the
     * console keeps running -- the program's output must not stop while a
     * query is typed */
    /* KingCON completion (completion = kingcon): the word the request was
     * for, and the "Select ..." window (see the KingCON section) */
    int kc_start, kc_quote;      /* le_kc_word's answer when the request went out */
    int kc_list;                 /* the request is Ctrl+D's directory listing */
    int kc_style;                /* LE_KC_* from the profile's kingcon-mode (FNCMODE) */
    int kc_info;                 /* kingcon-info = show: .info files listed */
    int kc_cache;                /* kingcon-cache (default on): command directories cached */
    int kc_cyc, kc_cyc_i;        /* an inline cycle (B, or C armed): its entry, -1 before the first */
    int kc_cyc_window;           /* C with W: the next Tab opens the window */
    int kc_cyc_n, kc_cyc_mode;
    char *kc_cyc_names;          /* the cycle's entries, NUL-separated */
    long kc_cyc_len;
    unsigned char *kc_snap;      /* the line before the cycle, LE_MAX bytes */
    int kc_snap_pos;
    struct MsgPort *sel_port;
    struct Window *sel_win;
    APTR sel_vi;
    struct Gadget *sel_glist, *sel_lv;
    struct List sel_list;
    struct Node *sel_nodes;
    char *sel_names;             /* the entries, NUL-separated, with their suffixes */
    int sel_n, sel_i, sel_click; /* entries, selected, last clicked (double-click) */
    ULONG sel_secs, sel_mics;
    struct MsgPort *find_port;
    struct Window *find_win;
    struct Gadget *find_gad;      /* reported back by AddGadget, for RefreshGadgets */
    struct Gadget find_gadget;    /* the gadget struct, filled by hand (see below) */
    struct StringInfo find_si;    /* its text; Intuition maintains find_buf through it */
    char find_buf[VT_FIND_QUERY_MAX]; /* the query */
    ULONG foreign_idcmp;         /* its IDCMP before we added ours, to restore */
    struct DeviceNode *node;     /* our DOS device node (from the startup packet) */
    int ever_opened;
    struct IOStdReq lib_io;      /* console.device CONU_LIBRARY, for RawKeyConvert */
#if defined(VTCON_DEBUG) || defined(VTCON_PROF)
    ULONG prof_out, prof_writes, prof_bytes;
#endif
#ifdef VTCON_PROF
    /* the phase profile (PROF=1; ledger S1): EClock ticks spent
     * waiting for work and in all, since the last stream closed; the
     * output and render phases are prof_out and the vtwin's prof_render.
     * Printed to the serial port when a stream closes, then reset. */
    ULONG prof_idle, prof_t0;
    ULONG prof_pk[3], prof_npk[3]; /* packet() time and count: writes, WAIT_CHAR, the rest */
#endif
    int ua_on;                  /* this window counted in UPTERM.active (upactive.h) */
    struct MsgPort *req_port;   /* the request port (upreq.h), made when the window first has focus */
    char req_name[UPREQ_NAMELEN];
} con;
static void ua_set(con *c, int on);
static void ua_focus(con *c);

/* What one window costs (research/2026-10-04_window-memory.md), held at
 * compile time in the 68k build itself: the build fails when one of
 * these climbs back past its bound. Measured 2026-10-04: con 66126 ->
 * 24402, upconf 56240 -> 17844, a request without lists 11084 -> 852. */
/* A PROF=1 build adds the phase-profile fields (prof_out, prof_writes,
 * prof_bytes, prof_idle, prof_t0, prof_pk[3], prof_npk[3] = 44 bytes,
 * measured 2026-11-03: con 25964 plain, 26008 with VTCON_PROF). They
 * are measurement scaffolding that never ships, so the release bound
 * stays 26000 and a PROF build gets exactly that allowance (48) on top:
 * a real window-memory regression still trips both builds. */
#ifdef VTCON_PROF
#define CON_PROF_ALLOWANCE 48
#else
#define CON_PROF_ALLOWANCE 0
#endif
typedef char con_size_bound[sizeof(con) <= 26000 + CON_PROF_ALLOWANCE ? 1 : -1];
/* the window's RIP state: one allocation, so a window with rip Off pays 4 bytes (the con size bound) */
typedef struct rip_state {
    int mode;                 /* the profile's rip setting: PREFS_RIP_OFF / _ON / _AUTO */
    ripglue rg;               /* the routing state of ACTION_WRITE (xfer: a transfer owns the stream) */
    struct rip_ctx *ctx;      /* the transfer worker (rip_start); 0 when none */
    struct MsgPort *port;     /* the worker's messages and the replies to the chunks we sent it */
    int cancel;               /* consecutive Ctrl-X typed during a transfer (5 cancel it) */
} rip_state;

static int rip_busy(const con *c)
{
    return c->rs && c->rs->rg.xfer;
}

/* The profile's setting to the engine (open_window, a live profile change). */
static int rip_mode_of(const con *c)
{
    return c->rs ? c->rs->mode : PREFS_RIP_OFF;
}

static void rip_apply(con *c, int mode)
{
    if (mode && !c->rs)
        c->rs = (rip_state *)AllocVec(sizeof(rip_state), MEMF_PUBLIC | MEMF_CLEAR);
    if (c->rs)
        c->rs->mode = mode;
    if (c->w.t)
        vt_set_rip(c->w.t, mode);
}

typedef char upconf_size_bound[sizeof(upconf) <= 18500 ? 1 : -1];
typedef char complete_req_size_bound[sizeof(struct complete_req) <= 1024 ? 1 : -1];

/* No mutable globals below this line except the library bases (the same
 * value in every process): every XCON: window is its own process running
 * this one loaded segment, so static state would be shared between them
 * (a second window zeroed the first one's state, 2026-09-29). Each process
 * allocates its con in handler_main. */

#if defined(VTCON_SERIAL) || defined(VTCON_PROF)
/* The serial port writer of the trace (SERIAL=1) and of the phase profile
 * (PROF=1), each on its own, through exec's RawPutChar
 * (LVO -516): no DOS call, so it cannot race the packets as the RAM: log's
 * Write can; safe anywhere. The rig writes the port to build/rig/serial.log. */
static void ser_putc(__reg("d0") char ch) =
    "\tmove.l\ta6,-(sp)\n\tmove.l\t4.w,a6\n\tjsr\t-516(a6)\n\tmove.l\t(sp)+,a6";
static void ser_dbg(const char *what, LONG a, LONG b)
{
    int i, k;
    LONG v[2];
    v[0] = a;
    v[1] = b;
    ser_putc('v');
    ser_putc(' ');
    for (i = 0; what[i] && i < 40; i++)
        ser_putc(what[i]);
    for (i = 0; i < 2; i++) {
        ser_putc(' ');
        for (k = 28; k >= 0; k -= 4)
            ser_putc("0123456789abcdef"[((ULONG)v[i] >> k) & 15]);
    }
    ser_putc('\n');
}
#endif

#ifdef VTCON_DEBUG
/* Debug trace (build with DEBUG=1) to RAM:vtcon.log. Lines collect in
 * memory and reach the file only from the main loop, between packets:
 * DOS holds the DosList lock while it waits for our reply to an Open, so
 * any DOS call made while handling one deadlocks. */
/* debug builds only: shared by all windows' processes, so trace one window */
static char dbg_buf[2048];
static int dbg_len;
static int dbg_open; /* the log was written once: later lines flush between packets */
static struct MsgPort *dbg_port;
static void dbg_flush(void);
static int file_write(const char *name, const void *buf, long len, int append);

static void dbg(const char *what, LONG a, LONG b)
{
    int i;
    LONG v[2];
    v[0] = a;
    v[1] = b;
    if (dbg_len > (int)sizeof(dbg_buf) - 80)
        return;
    for (i = 0; what[i] && i < 40; i++)
        dbg_buf[dbg_len++] = what[i];
    for (i = 0; i < 2; i++) {
        ULONG x = (ULONG)v[i];
        int k;
        dbg_buf[dbg_len++] = ' ';
        for (k = 28; k >= 0; k -= 4)
            dbg_buf[dbg_len++] = "0123456789abcdef"[(x >> k) & 15];
    }
    dbg_buf[dbg_len++] = '\n';
    if (dbg_open && dbg_port && IsListEmpty(&dbg_port->mp_MsgList))
        dbg_flush(); /* between packets; the file work itself runs on a worker (file_write) */
}

/* The log is appended on a worker process (file_write): a DOS call made by the handler itself
 * waits for its reply on our own port and would take a queued packet for it (that swallowed the
 * first Open, 2026-09-29; HANDLER-DOS-IN-PACKET-LOOP). */
static LONG dbg_total;

static void dbg_flush(void)
{
    if (!dbg_len)
        return;
    if (dbg_total > 32768) { /* a runaway trace must not fill RAM: */
        dbg_len = 0;
        return;
    }
    dbg_total += dbg_len;
    if (file_write("RAM:vtcon.log", dbg_buf, dbg_len, 1))
        dbg_open = 1;
    dbg_len = 0;
}
#define DBG(w, a, b) dbg(w, (LONG)(a), (LONG)(b))
#define DBG_FLUSH() dbg_flush()
#elif defined(VTCON_SERIAL)
#define DBG(w, a, b) ser_dbg(w, (LONG)(a), (LONG)(b))
#define DBG_FLUSH()
#else
#define DBG(w, a, b)
#define DBG_FLUSH()
#endif

#ifdef VTCON_PROF
/* The phase profile's lines: always to the serial port and never through DBG,
 * so a PROF=1 build measures without the per-packet trace (SERIAL=1 adds
 * that trace, about 5.4 ms a line on the 020, and it inflated the rest
 * phase; FP3.4, 2026-10-16). */
#define PROF_LOG(w, a, b) ser_dbg(w, (LONG)(a), (LONG)(b))
#endif

#if defined(VTCON_DEBUG) || defined(VTCON_SERIAL)
/* Which ixemul.library is loaded (the one that talks vtcon's packets to
 * this window): its version, or its revision when version is 0; -1 when
 * none is. Only the library list is read, nothing is opened (an OpenLibrary
 * would load from disk inside a packet). Logged once per window at its
 * first open, to the debug log, never to the window. */
static LONG ixemul_version(int version)
{
    struct Library *l;
    LONG v = -1;
    Forbid();
    l = (struct Library *)FindName(&SysBase->LibList, (STRPTR)"ixemul.library");
    if (l)
        v = version ? l->lib_Version : l->lib_Revision;
    Permit();
    return v;
}
#endif

static void reply(struct DosPacket *p, LONG r1, LONG r2)
{
    if (p->dp_Type != ACTION_WRITE && p->dp_Type != ACTION_READ)
        DBG("reply", p->dp_Type, r1);
    ReplyPkt(p, r1, r2);
}

/* ---- kitty graphics f=100 (PNG and the like): picture.datatype V43 ----------
 * Ported from CTerm's pics.c (MIT, Copyright (c) Tobias Karlsson): the file's
 * bytes go to a file in T: (datatypes read files; a memory source is not one
 * every class takes), NewDTObject lays it out, PDTM_READPIXELARRAY reads it as
 * ARGB. The classes want a deep stack and the handler's is small, so the work
 * runs in its own process (as the config and completion workers do) and the
 * caller waits for its signal. datatypes.library is opened for each decode
 * and closed after it: every window is a process on one segment, so no one
 * process can own a shared base to close at exit, and the library stays
 * resident anyway. DataTypesBase is one global for all windows, so png_sem
 * holds it from the open to the close: two windows decoding at once take
 * turns. kitty_decodes counts the decodes that gave a picture (a missing
 * picture.datatype gives none; the engine's own PNG decodes are counted by
 * vt_kitty_png_own): the rig's sentinel (the
 * PROF line "kitty decodes/placed"). */
ULONG kitty_decodes;
static struct SignalSemaphore png_sem;
static int png_ready;

/* DOS work the handler must not do itself: every window, tab and pane is a process serving packets on
 * its pr_MsgPort, and a DOS call made there does DoPkt on that same port and takes a client packet for
 * its reply (AN_AsyncPkt 87000004). worker_call runs entry on a worker process and waits for it on a
 * private signal. A job starts with a struct worker_job (the message PutMsg sends); the worker fetches it
 * with worker_job_get, does its work and ends with worker_done, which Signals the parent under Forbid so
 * the job (on the parent's stack) is not touched after. NP_CurrentDir / NP_HomeDir 0: the default
 * would DupLock on the handler process. */
struct worker_job {
    struct Message m;
    struct Task *parent;
    ULONG sigmask;
};

static int worker_call(void (*entry)(void), const char *name, ULONG stack, struct worker_job *j)
{
    struct Process *p;
    LONG sig = AllocSignal(-1);
    if (sig < 0)
        return 0;
    j->parent = FindTask(0);
    j->sigmask = 1UL << sig;
    p = CreateNewProcTags(NP_Entry, (ULONG)entry, NP_Name, (ULONG)name, NP_StackSize, stack, NP_Input, 0,
                          NP_Output, 0, NP_CloseInput, FALSE, NP_CloseOutput, FALSE, NP_ConsoleTask, 0,
                          NP_CurrentDir, 0, NP_HomeDir, 0, TAG_DONE);
    if (p) {
        j->m.mn_Node.ln_Name = (char *)j;
        j->m.mn_ReplyPort = 0;
        j->m.mn_Length = sizeof(j->m);
        PutMsg(&p->pr_MsgPort, &j->m);
        Wait(j->sigmask);
    }
    FreeSignal(sig);
    return p != 0;
}

/* the job a worker was started with (worker_call) */
static struct worker_job *worker_job_get(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    WaitPort(&me->pr_MsgPort);
    return (struct worker_job *)GetMsg(&me->pr_MsgPort)->mn_Node.ln_Name;
}

static void worker_done(struct worker_job *j)
{
    struct Task *parent = j->parent;
    ULONG sigmask = j->sigmask;
    Forbid();
    Signal(parent, sigmask); /* j is the parent's: not touched after this */
}

/* a whole file written on a worker: a new file, or appended to the end (the debug log) */
struct file_write_job {
    struct worker_job wj;
    const char *name;
    const void *buf;
    long len;
    int append;
    int ok;
};

static void file_write_worker(void)
{
    struct file_write_job *j = (struct file_write_job *)worker_job_get();
    struct Process *me = (struct Process *)FindTask(0);
    BPTR fh;
    me->pr_WindowPtr = (APTR)-1L; /* no "insert volume" requester */
    j->ok = 0;
    fh = Open((STRPTR)j->name, j->append ? MODE_READWRITE : MODE_NEWFILE);
    if (fh) {
        if (j->append)
            Seek(fh, 0, OFFSET_END);
        j->ok = Write(fh, (APTR)j->buf, j->len) == j->len;
        Close(fh);
    }
    worker_done(&j->wj);
}

static int file_write(const char *name, const void *buf, long len, int append)
{
    struct file_write_job j;
    j.name = name;
    j.buf = buf;
    j.len = len;
    j.append = append;
    j.ok = 0;
    return worker_call(file_write_worker, "vtcon file write", 8192, &j.wj) && j.ok;
}

struct png_job {
    struct worker_job wj;
    const vt_u8 *data;
    long n;
    vt_u32 *out;
    int w, h;
};

static void png_worker(void)
{
    struct png_job *j;
    char name[32];
    ULONG id = (ULONG)FindTask(0);
    BPTR fh;
    Object *o;
    struct BitMapHeader *bmh = 0;
    LONG y, i;
    int k;
    j = (struct png_job *)worker_job_get();
    j->out = 0;
    ObtainSemaphore(&png_sem);
    DataTypesBase = OpenLibrary((STRPTR)"datatypes.library", 39);
    if (DataTypesBase) {
        strcpy(name, "T:vtcon-pic.");
        for (k = 0; k < 8; k++)
            name[12 + k] = "0123456789abcdef"[(id >> (28 - 4 * k)) & 15];
        name[20] = 0;
        fh = Open((STRPTR)name, MODE_NEWFILE);
        if (fh) {
            i = Write(fh, (APTR)j->data, j->n);
            Close(fh);
            if (i == j->n) {
                o = NewDTObject((APTR)name, DTA_SourceType, DTST_FILE, DTA_GroupID, GID_PICTURE,
                                PDTA_DestMode, PMODE_V43, PDTA_Remap, FALSE, TAG_DONE);
                if (o) {
                    ULONG alpha = 0;
                    { struct gpLayout gl; gl.MethodID = DTM_PROCLAYOUT; gl.gpl_GInfo = 0; gl.gpl_Initial = 1; DoDTMethodA(o, 0, 0, (Msg)&gl); }
                    GetDTAttrs(o, PDTA_BitMapHeader, (ULONG)&bmh, TAG_DONE);
                    GetDTAttrs(o, PDTA_AlphaChannel, (ULONG)&alpha, TAG_DONE);
                    if (bmh && bmh->bmh_Width > 0 && bmh->bmh_Height > 0 && bmh->bmh_Width <= 8192 &&
                        bmh->bmh_Height <= 8192) {
                        j->w = bmh->bmh_Width;
                        j->h = bmh->bmh_Height;
                        if (bmh->bmh_Masking == mskHasAlpha)
                            alpha = 1;
                        j->out = (vt_u32 *)AllocVec((ULONG)j->w * j->h * 4, MEMF_ANY);
                        for (y = 0; j->out && y < j->h; y++) {
                            struct pdtBlitPixelArray pb;
                            pb.MethodID = PDTM_READPIXELARRAY;
                            pb.pbpa_PixelData = j->out + (long)y * j->w;
                            pb.pbpa_PixelFormat = PBPAFMT_ARGB;
                            pb.pbpa_PixelArrayMod = j->w * 4;
                            pb.pbpa_Left = 0;
                            pb.pbpa_Top = y;
                            pb.pbpa_Width = j->w;
                            pb.pbpa_Height = 1;
                            /* straight to the class (amiga.lib DoMethodA), as the picture.datatype autodoc does:
                             * through DoDTMethodA it never returned on OS 3.2.2 (rig 3, 2026-10-19) */
                            if (!DoMethodA(o, (Msg)&pb)) {
                                FreeVec(j->out);
                                j->out = 0;
                            }
                        }
                        /* a picture without an alpha channel is opaque; the engine blends the rest */
                        for (i = 0; j->out && !alpha && i < (LONG)j->w * j->h; i++)
                            j->out[i] |= 0xFF000000UL;
                    }
                    DisposeDTObject(o);
                }
            }
            DeleteFile((STRPTR)name);
        }
        CloseLibrary(DataTypesBase);
        DataTypesBase = 0;
    }
    if (j->out)
        kitty_decodes++;
    ReleaseSemaphore(&png_sem);
    worker_done(&j->wj);
}

static int png_decode(const vt_u8 *data, long n, vt_u32 **argb, int *w, int *h)
{
    struct png_job j;
    /* the semaphore, at first use */
    Forbid();
    if (!png_ready) {
        InitSemaphore(&png_sem);
        png_ready = 1;
    }
    Permit();
    j.data = data;
    j.n = n;
    j.out = 0;
    j.w = j.h = 0;
    if (!worker_call(png_worker, "vtcon picture", 32000, &j.wj) || !j.out)
        return 0;
    *argb = j.out;
    *w = j.w;
    *h = j.h;
    return 1;
}

static void png_release(vt_u32 *argb)
{
    if (argb)
        FreeVec(argb);
}

/* ---- kitty graphics t=f / t=t: files (K27) ----------------------------------
 * The engine has no OS calls; vt_set_file_reader gives it these two. The path
 * is an AmigaDOS path as given (T:x, RAM:x, Work:pics/x.png). One that starts
 * with '/' is an ixemul program's Unix path: /tmp/x is T:x (D11), /vol/rest is
 * vol:rest. Anything else without a volume is refused: the handler has no
 * notion of the client's current directory. Refusals all answer 0 (the engine
 * says EBADF): a volume that is not a file system (CON:, SER:, PIPE:, XCON:
 * itself: Open would block or read the user's keyboard), a name that is not a
 * plain file, a link that does not resolve, a short read. The read runs on the
 * handler's own process; the buffer is sized from the file and the request
 * (S=), nothing big sits on the stack. The buffer is freed by png_release
 * (the engine's release hook). kitty_files_read / kitty_files_deleted are the
 * rig's sentinel (PROF line "kitty files read/deleted"). */
ULONG kitty_files_read, kitty_files_deleted;
#define KFILE_PATH 300

/* in -> out (AmigaDOS); *tmp is set for the ixemul /tmp mapping. 0: refused. */
static int kfile_path(const char *in, char *out, int *tmp)
{
    int n = (int)strlen(in);
    *tmp = 0;
    if (n <= 0 || n >= KFILE_PATH - 8)
        return 0;
    if (in[0] == '/') {
        const char *rest = in + 1;
        const char *sl = strchr(rest, '/');
        if (!*rest)
            return 0;
        if (!strncmp(rest, "tmp/", 4) || !strncmp(rest, "tmp", 4)) {
            strcpy(out, "T:");
            strcat(out, rest[3] ? rest + 4 : "");
            *tmp = 1;
            return 1;
        }
        if (!sl) { /* /vol alone: a volume, not a file */
            return 0;
        }
        memcpy(out, rest, (size_t)(sl - rest));
        out[sl - rest] = ':';
        strcpy(out + (sl - rest) + 1, sl + 1);
        return 1;
    }
    if (!strchr(in, ':'))
        return 0;
    strcpy(out, in);
    return 1;
}

/* a lock on the file only when it is a plain file on a file system; *size set */
static BPTR kfile_lock(const char *ap, LONG *size)
{
    char vol[KFILE_PATH];
    struct FileInfoBlock *fib;
    BPTR lock = 0;
    int i;
    for (i = 0; ap[i] && ap[i] != ':'; i++)
        vol[i] = ap[i];
    vol[i] = ':';
    vol[i + 1] = 0;
    if (!ap[i] || !IsFileSystem((STRPTR)vol))
        return 0;
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, 0);
    if (!fib)
        return 0;
    lock = Lock((STRPTR)ap, SHARED_LOCK);
    if (lock && (!Examine(lock, fib) || fib->fib_DirEntryType >= 0)) {
        UnLock(lock);
        lock = 0;
    }
    if (lock)
        *size = fib->fib_Size;
    FreeDosObject(DOS_FIB, fib);
    return lock;
}

/* The two hooks the engine calls run on the handler process; their DOS work runs on a worker
 * (worker_call), whose pr_WindowPtr is -1 (a requester follows the calling process). */
struct kfile_job {
    struct worker_job wj;
    const char *path;
    long off, size;
    vt_u8 *buf;
    long n;
    int ok;
};

static void kfile_read_job(void)
{
    struct kfile_job *j = (struct kfile_job *)worker_job_get();
    struct Process *me = (struct Process *)FindTask(0);
    char ap[KFILE_PATH];
    int tmp;
    LONG fsize = 0;
    BPTR lock, fh;
    vt_u8 *b = 0;
    long off = j->off, size = j->size;
    me->pr_WindowPtr = (APTR)-1L; /* no "insert volume" requester */
    j->ok = 0;
    if (kfile_path(j->path, ap, &tmp)) {
        lock = kfile_lock(ap, &fsize);
        if (lock) {
            long want = size;
            if (off >= 0 && off < fsize) {
                if (want <= 0 || want > fsize - off)
                    want = fsize - off;
                b = (vt_u8 *)AllocVec((ULONG)want, MEMF_ANY);
                fh = b ? OpenFromLock(lock) : 0;
                lock = fh ? 0 : lock; /* OpenFromLock took the lock */
                if (fh) {
                    if (Seek(fh, off, OFFSET_BEGINNING) >= 0 && Read(fh, b, want) == want) {
                        j->buf = b;
                        j->n = want;
                        j->ok = 1;
                        kitty_files_read++;
                    }
                    Close(fh);
                }
            }
            if (lock)
                UnLock(lock);
            if (!j->ok && b)
                FreeVec(b);
        }
    }
    worker_done(&j->wj);
}

static int kfile_read(const char *path, long off, long size, vt_u8 **buf, long *n)
{
    struct kfile_job j;
    j.path = path;
    j.off = off;
    j.size = size;
    j.buf = 0;
    j.n = 0;
    j.ok = 0;
    if (!worker_call(kfile_read_job, "vtcon file read", 16000, &j.wj) || !j.ok)
        return 0;
    *buf = j.buf;
    *n = j.n;
    return 1;
}

/* t=t: only a file in T: (or the ixemul /tmp) is removed */
static void kfile_unlink_job(void)
{
    struct kfile_job *j = (struct kfile_job *)worker_job_get();
    struct Process *me = (struct Process *)FindTask(0);
    char ap[KFILE_PATH];
    int tmp, ok = 0;
    BPTR lock, par, tl;
    LONG fsize;
    me->pr_WindowPtr = (APTR)-1L;
    j->ok = 0;
    if (kfile_path(j->path, ap, &tmp)) {
        lock = kfile_lock(ap, &fsize);
        if (lock) {
            if (tmp) {
                ok = 1;
            } else {
                par = ParentDir(lock);
                tl = Lock((STRPTR)"T:", SHARED_LOCK);
                ok = par && tl && SameLock(par, tl) == LOCK_SAME;
                if (par)
                    UnLock(par);
                if (tl)
                    UnLock(tl);
            }
            UnLock(lock);
        }
        if (ok && DeleteFile((STRPTR)ap)) {
            kitty_files_deleted++;
            j->ok = 1;
        }
    }
    worker_done(&j->wj);
}

static int kfile_unlink(const char *path)
{
    struct kfile_job j;
    j.path = path;
    j.ok = 0;
    return worker_call(kfile_unlink_job, "vtcon file delete", 16000, &j.wj) && j.ok;
}

/* ---- engine callbacks ------------------------------------------------------ */

static void in_append(con *c, const vt_u8 *b, int n)
{
    if (c->in_len + n > IN_MAX)
        n = IN_MAX - c->in_len;
    if (n > 0) {
        CopyMem((APTR)b, c->in + c->in_len, n);
        c->in_len += n;
    }
}

static int tty_active(con *c);
static int answer_read(con *c);
static void service_reads(con *c);
static void rtimer_start(con *c, ULONG tenths);

/* In termios mode the read stream is the line discipline: everything for
 * the program -- a key, a report, a paste, a mouse or focus report -- goes
 * through it, as on a Unix tty. 0 when the window is not in termios mode.
 * Bytes put in the cooked buffer instead were never read there, yet made
 * WAIT_CHAR answer yes (tmux's select saw input, its read blocked until
 * the next key); and a paste or a mouse click in a termios program (Claude
 * Code over uptelnet, tmux) never arrived (ledger A1.3). */
static int to_tty(con *c, const vt_u8 *b, int n)
{
    if (!tty_active(c))
        return 0;
    ld_input(&c->ld, b, n);
    if (c->rtimer_busy && c->ld.t.c_cc[LD_VMIN] > 0)
        rtimer_start(c, c->ld.t.c_cc[LD_VTIME]); /* VTIME is between bytes */
    service_reads(c);
    return 1;
}

static void h_reply(void *u, const vt_u8 *b, long n)
{
    con *c = (con *)u;
    /* reports enter the read stream, as the console's do */
    if (to_tty(c, b, (int)n))
        return;
    in_append(c, b, (int)n);
}

/* bytes straight into the read stream (raw reports, mouse, paste marks) */
static void h_input(void *u, const vt_u8 *b, long n)
{
    con *c = (con *)u;
    if (to_tty(c, b, (int)n))
        return;
    in_append(c, b, (int)n);
    service_reads(c);
}

static void typed(con *c, const vt_u8 *out, int n, long key, int mods);
static void cooked_key(con *c, const vt_u8 *b, int n, long key, int mods);

static int ahead_hold(con *c, const vt_u8 *b, int n, long key, int mods);

static void h_key(void *u, const vt_u8 *b, int n, long key, int mods)
{
    typed((con *)u, b, n, key, mods);
}

static void h_pasted(void *u, const vt_u8 *b, int n, long key)
{
    con *c = (con *)u;
    if (rip_busy(c))
        return; /* a RIP transfer owns the stream */
    if (to_tty(c, b, n))
        return;
    if (c->raw)
        in_append(c, b, n);
    else if (!ahead_hold(c, b, n, key, 0))
        cooked_key(c, b, n, key, 0);
    service_reads(c);
}

/* the program reads bytes, not our line editor: Amiga raw mode, or
 * termios mode (paste marks and focus reports are for it) */
static int h_raw(void *u)
{
    con *c = (con *)u;
    return c->raw || tty_active(c);
}

static void sync_size(con *c);
static void post_sizewindow(con *c);

static void h_resized(void *u)
{
    con *c = (con *)u;
    sync_size(c);
    le_resized(&c->le); /* a reflow moved the line being edited */
    if (c->tm && c->tm->m.open)
        c->tm->m.drawn_top = -1; /* and /theme's list: whole at the next key */
    post_sizewindow(c);
}

static void h_titled(void *u);
static void h_open_link(void *u, const char *uri);
static void h_knob(void *u, const sbar_knob *k);
static void stat_note(con *c, int ev, long arg, const char *name);
static void slash_typed_note(con *c, const char *line, int len);
static void stat_fill(con *c);
/* a copy or a paste that did something (vtwin.c): one count per action, never per character */
static void h_clipped(void *u, int what)
{
    stat_note((con *)u, what == VTWIN_CLIP_COPY ? STATE_COPY : STATE_PASTE, 0, 0);
}

/* A level-9 RIP block command: take it when the glue accepts it (a BBS send), stop the engine at the command. */
static void h_rip_block(void *u, int mode, int proto, int type, const char *name)
{
    con *c = (con *)u;
    if (type < 0 || !c->rs)
        return; /* (a RIP number is never negative; no state: rip is Off) */
    if (ripglue_arm(&c->rs->rg, mode, proto, name))
        vt_feed_stop(c->w.t);
}

static const vtwin_host host = { h_reply, h_input, h_key, h_pasted, h_raw, h_resized, h_titled, h_open_link,
                                 h_knob, h_clipped, h_rip_block };

/* FONTS:<name>.ttf is there (NERD-FALLBACK-DEFAULT: the font-fallback default is used only when it is).
 * A DOS call: only config_worker and watch_worker call it. On the handler process a Lock does DoPkt on
 * pr_MsgPort, the handler's own packet port, and takes a client packet off it (CON-87000004, AN_AsyncPkt). */
static int fonts_ttf_exists(const char *name)
{
    char path[80];
    BPTR l;
    int n = 0;
    const char *pre = "FONTS:", *suf = ".ttf";
    while (*pre)
        path[n++] = *pre++;
    while (*name && n < 70)
        path[n++] = *name++;
    while (*suf)
        path[n++] = *suf++;
    path[n] = 0;
    l = Lock((STRPTR)path, SHARED_LOCK);
    if (l)
        UnLock(l);
    return l != 0;
}

/* ---- the window -------------------------------------------------------------- */

static int str_ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z')
            x -= 32;
        if (y >= 'a' && y <= 'z')
            y -= 32;
        if (x != y)
            return 0;
    }
    return *a == *b;
}

static int str_ipre(const char *s, const char *pre, const char **rest)
{
    while (*pre) {
        char x = *s, y = *pre;
        if (x >= 'a' && x <= 'z')
            x -= 32;
        if (x != y)
            return 0;
        s++;
        pre++;
    }
    if (*s && *s != ' ')
        return 0;
    while (*s == ' ')
        s++;
    *rest = s;
    return 1;
}

static void copy_str(char *d, const char *s, int max)
{
    int i;
    for (i = 0; s[i] && i < max - 1; i++)
        d[i] = s[i];
    d[i] = 0;
}

/* "rrggbb" (hex) or VR_KEEP when unreadable. */
static ULONG parse_rgb(const char *s)
{
    ULONG v = 0;
    int n = 0;
    if (*s == '#')
        s++;
    for (; *s && n < 6; s++, n++) {
        char h = *s;
        if (h >= '0' && h <= '9') v = v * 16 + (ULONG)(h - '0');
        else if (h >= 'a' && h <= 'f') v = v * 16 + (ULONG)(h - 'a' + 10);
        else if (h >= 'A' && h <= 'F') v = v * 16 + (ULONG)(h - 'A' + 10);
        else return VR_KEEP;
    }
    return n == 6 ? v : VR_KEEP;
}

/* FONT1..FONT9 give 1-9, FRAKTUR 10; 0 for any other option. */
static int alt_font_option(const char *field, const char **rest)
{
    char pre[6];
    int k;
    if (str_ipre(field, "FRAKTUR", rest))
        return 10;
    copy_str(pre, "FONT0", sizeof(pre));
    for (k = 1; k <= 9; k++) {
        pre[4] = (char)('0' + k);
        if (str_ipre(field, pre, rest))
            return k;
    }
    return 0;
}

/* "name.font size" of a font option; the name may hold blanks (winspec_font). */
static void parse_font(const char *rest, char *name, int max, WORD *size)
{
    int sz;
    winspec_font(rest, name, max, &sz);
    *size = (WORD)sz;
}

/* A config value "NAME:SIZE" (profile or Patina theme font line): the spec's "NAME SIZE" form, parsed by parse_font. */
static void parse_conf_font(const char *v, char *name, int max, WORD *size)
{
    char f[UC_MAX_VALUE];
    int i;
    copy_str(f, v, sizeof(f));
    for (i = 0; f[i]; i++)
        if (f[i] == ':')
            f[i] = ' ';
    parse_font(f, name, max, size);
}

/* Is our DOS device node named `want` (case-insensitive)? The CON:/RAW:
 * swap (console plan DD19, H5) points those entries at this handler; it
 * then serves them in the Amiga personality, RAW: starting raw. */
static int node_named(con *c, const char *want)
{
    const UBYTE *b;
    int i, n;
    if (!c->node || !c->node->dn_Name)
        return 0;
    b = (const UBYTE *)BADDR(c->node->dn_Name);
    n = b[0];
    for (i = 0; i < n; i++) {
        char x = (char)b[i + 1], y = want[i];
        if (!y)
            return 0;
        if (x >= 'a' && x <= 'z')
            x = (char)(x - 32);
        if (x != y)
            return 0;
    }
    return want[n] == 0;
}

/* ---- the user config (plan 2026-10-01) ---------------------------------------- */

/* /ENV/up-term/up-term, read once per process while it is idle -- before
 * the first Open, so no DOS call can race a packet (the handler's rule).
 * The kit's Install creates the directory; a missing or empty file is not
 * an error: every lookup then misses and the built-in defaults stand, so
 * a window with no config behaves exactly as before this feature. */
#define CONF_MAX UC_MAX_FILE

/* Reading the file is DOS work, and a handler must not do DOS work while DOS
 * is waiting for its reply: DOS holds the DosList lock for exactly that
 * period, so our own Open() blocks and the rig answers every NewShell XCON:
 * with "Software Failure - wait for disk activity to finish" (2026-10-02).
 * This process was started by the Open we just answered, so DOS is still
 * forwarding that reply. The same lock blocks OpenLibrary() here too.
 *
 * So the read runs in its own process, the way handler/complete.c's worker
 * already does its lookups: a task may block on DOS without blocking the
 * packet loop, and pr_WindowPtr = -1 keeps a requester off the screen. The
 * caller waits for the reply before it serves any packet, so the profile is
 * in place before the first Open is answered. */
struct config_msg {
    struct Message msg;
    upconf *conf;
    struct splits_rest *rest;    /* 0: no split file wanted */
    keymap *km; /* the shared keymap to fill, or 0 when it is already loaded */
    char *theme; /* the active Patina theme's text, read with the profile (0 none) */
    long theme_len;
    int nerd_ttf; /* FONTS:SymbolsNerdFontMono.ttf is there (read here: no DOS call on the handler process) */
};

#define SPLITS_FILE_MAX 2304 /* the split file: four panes' URLs and commands */

static char *read_active_theme(long *len);

/* The keymap (Left Amiga keys, plan 2026-10-22-patina-commodity): one table
 * for the whole handler, not one per window. The first window to open
 * claims it (g_km_claim) and has its config worker fill it; after that it is
 * read-only. A window that opens while it is still filling sees no keymap
 * (g_km_ready 0) and its keys go to the terminal as before. */
#include "keymap_default.inc" /* km_default_text, from dist/keymap (tools/gen_keymap_default.py) */
static keymap *g_km;
static volatile int g_km_claim, g_km_ready, g_km_users;

/* The shipped file, then keymap.user over it, then the flag (keymap_load.c, shared with Patina). */
static void read_keymap(keymap *km)
{
    keymap_load(km, km_default_text);
    g_km_ready = 1;
}

/* The profile file into conf, in a process that may make DOS calls (a
 * worker). ENV: first, as Amiga prefs do (the editor's Use writes there;
 * Install and Save copy to both), ENVARC: when ENV: has none (a fresh boot
 * before ENVARC: was copied). */
static void read_conf(upconf *conf)
{
    BPTR f = Open((STRPTR)"ENV:up-term/up-term", MODE_OLDFILE);
    char *buf;
    if (!f)
        f = Open((STRPTR)"ENVARC:up-term/up-term", MODE_OLDFILE);
    if (!f)
        return;
    /* Read straight up to the cap rather than Seek()ing to the end first:
     * on 3.1 that Seek answers 0 for this file, and the read is skipped. */
    buf = (char *)AllocVec(CONF_MAX + 2, MEMF_ANY);
    if (buf) {
        /* a byte more than the cap: a longer file is used as far as it
         * fits, and marked (overflow) so Save settings to profile does not
         * write it back cut (prefs_stage refuses it) */
        LONG got = Read(f, buf, CONF_MAX + 1);
        LONG use = got > CONF_MAX ? CONF_MAX : got > 0 ? got : 0;
        buf[use] = 0;
        upconf_parse(conf, buf, use);
        if (got > CONF_MAX)
            conf->overflow = 1;
        FreeVec(buf);
    }
    Close(f);
}

/* The saved split (ENV:, else ENVARC:) into r, in a worker as read_conf:
 * r->n stays 0 when there is none or it cannot be built. pane 0's URL is
 * turned into a directory here, where GetVar may run. */
static void read_splits(struct splits_rest *r)
{
    BPTR f = Open((STRPTR)"ENV:up-term/splits", MODE_OLDFILE);
    char *buf, host[64];
    if (!f)
        f = Open((STRPTR)"ENVARC:up-term/splits", MODE_OLDFILE);
    if (!f)
        return;
    buf = (char *)AllocVec(SPLITS_FILE_MAX + 1, MEMF_ANY);
    if (buf) {
        LONG got = Read(f, buf, SPLITS_FILE_MAX + 1); /* a longer file is not ours: left alone */
        if (got > 0 && got <= SPLITS_FILE_MAX && splits_state_parse(&r->s, buf, got) >= 2 &&
            lay_steps(r->s.layout, r->from, r->dir, r->leaf) == r->s.n)
            r->n = r->s.n;
        FreeVec(buf);
    }
    Close(f);
    if (r->n && r->s.cwd[r->leaf[0]][0]) {
        if (GetVar((STRPTR)"HOSTNAME", (STRPTR)host, sizeof(host), 0) <= 0)
            host[0] = 0;
        if (!termurl_cwd_dir(r->s.cwd[r->leaf[0]], host, r->dir0, sizeof(r->dir0)))
            r->dir0[0] = 0;
    }
}

static void config_worker(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    struct config_msg *m;

    WaitPort(&me->pr_MsgPort); /* the request, before any DOS call */
    m = (struct config_msg *)GetMsg(&me->pr_MsgPort);
    me->pr_WindowPtr = (APTR)-1; /* no requesters from a file that may be absent */
    read_conf(m->conf);
    m->nerd_ttf = fonts_ttf_exists(UC_FALLBACK_DEFAULT);
    if (m->rest)
        read_splits(m->rest);
    m->theme = read_active_theme(&m->theme_len);
    if (m->km)
        read_keymap(m->km);
    Forbid(); /* the opener frees m: end before it can run on */
    ReplyMsg((struct Message *)m);
}

/* Live updates (owner 2026-10-03: "make prefs update all open windows live
 * ... but per tab"): a watcher process per window holds a DOS notification
 * on ENV:up-term/up-term. When UP-Term Prefs (Use or Save), another
 * window's Save settings to profile or an editor writes it, the watcher
 * reads it into a table of its own (m->conf, allocated then) and hands m
 * over; the window keeps that table as its own, frees the one it had and,
 * when its own profile's section changed, applies it live (watch_take).
 * So a window holds one table, not a second one waiting for a change
 * that may never come (research/2026-10-04_window-memory.md). One message
 * goes back and forth, so the table is never read while the other side
 * writes it. Quitting: the window sends m back
 * with quit set, or signals CTRL_C while the watcher holds m; the watcher
 * answers with done set and ends. */
struct watch_msg {
    struct Message msg;
    upconf *conf;
    char *theme;      /* the text of the theme file (GT_TERM_FILE) when it changed, else 0: the window frees it */
    long theme_len;
    int theme_changed; /* the theme file was re-read for this message: theme 0 then means it is gone (upconf_theme_report) */
    int quit, done;
    int nerd_ttf; /* FONTS:SymbolsNerdFontMono.ttf is there, as of this table */
};

/* The file the Patina theme switch writes (render/gthemes_core.h GT_TERM_FILE): one profile section holding the new
 * theme's colours. The watcher is told about it as it is about the profile file; the window applies it (theme_apply), so a
 * switch recolours every open tab, a tab's hand-set theme included (owner 2026-10-29). */
#define ACTIVE_THEME_FILE "ENV:up-term/theme-active"

static char *read_active_theme(long *len)
{
    BPTR f = Open((STRPTR)ACTIVE_THEME_FILE, MODE_OLDFILE);
    char *buf;
    LONG got;
    *len = 0;
    if (!f)
        return 0;
    buf = (char *)AllocVec(UC_MAX_FILE + 1, MEMF_ANY);
    got = buf ? Read(f, buf, UC_MAX_FILE) : -1;
    Close(f);
    if (got <= 0) {
        if (buf)
            FreeVec(buf);
        return 0;
    }
    buf[got] = 0;
    *len = got;
    return buf;
}

static void watch_worker(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    struct watch_msg *m;
    struct NotifyRequest nr, nt;
    LONG sig, sigt;
    int have = 1, quitting = 0, watching, watching_t, theme_pend = 0;
    WaitPort(&me->pr_MsgPort);
    m = (struct watch_msg *)GetMsg(&me->pr_MsgPort);
    me->pr_WindowPtr = (APTR)-1;
    sig = AllocSignal(-1);
    memset(&nr, 0, sizeof(nr));
    nr.nr_Name = (STRPTR)"ENV:up-term/up-term";
    nr.nr_Flags = NRF_SEND_SIGNAL;
    nr.nr_stuff.nr_Signal.nr_Task = &me->pr_Task;
    nr.nr_stuff.nr_Signal.nr_SignalNum = (UBYTE)sig;
    watching = sig >= 0 && StartNotify(&nr);
    sigt = AllocSignal(-1);
    memset(&nt, 0, sizeof(nt));
    nt.nr_Name = (STRPTR)ACTIVE_THEME_FILE;
    nt.nr_Flags = NRF_SEND_SIGNAL;
    nt.nr_stuff.nr_Signal.nr_Task = &me->pr_Task;
    nt.nr_stuff.nr_Signal.nr_SignalNum = (UBYTE)sigt;
    watching_t = sigt >= 0 && StartNotify(&nt);
    for (;;) {
        ULONG got = Wait((watching ? 1UL << sig : 0) | (watching_t ? 1UL << sigt : 0) | SIGBREAKF_CTRL_C |
                         (1UL << me->pr_MsgPort.mp_SigBit));
        struct Message *back;
        while ((back = GetMsg(&me->pr_MsgPort)) != 0) {
            have = 1; /* the window is done with the last table */
            if (m->quit)
                quitting = 1;
        }
        if (got & SIGBREAKF_CTRL_C)
            quitting = 1;
        if (quitting && have)
            break;
        if (watching_t && (got & (1UL << sigt)))
            theme_pend = 1;
        if (have && ((watching && (got & (1UL << sig))) || theme_pend)) {
            Delay(5); /* a writer that renames its new file in: let it finish */
            if (m->theme) {
                FreeVec(m->theme);
                m->theme = 0;
            }
            m->theme_changed = 0;
            if (theme_pend) {
                m->theme = read_active_theme(&m->theme_len);
                m->theme_changed = 1;
                theme_pend = 0;
            }
            if (m->conf)
                FreeVec(m->conf); /* not taken (the window always takes it) */
            m->conf = (upconf *)AllocVec(sizeof(upconf), MEMF_ANY | MEMF_CLEAR);
            if (m->conf) { /* no memory: this change is missed, the window keeps its table */
                read_conf(m->conf);
                m->nerd_ttf = fonts_ttf_exists(UC_FALLBACK_DEFAULT);
                have = 0;
                ReplyMsg(&m->msg);
            }
        }
    }
    if (watching)
        EndNotify(&nr);
    if (watching_t)
        EndNotify(&nt);
    if (sig >= 0)
        FreeSignal(sig);
    if (sigt >= 0)
        FreeSignal(sigt);
    m->done = 1;
    Forbid(); /* the window frees m: end before it can run on */
    ReplyMsg(&m->msg);
}

static void config_load(con *c)
{
    struct MsgPort *port;
    struct config_msg *m;
    struct Process *w;

    if (!c->conf)
        return; /* out of memory: the built-in defaults stand */
    port = CreateMsgPort();
    m = (struct config_msg *)AllocVec(sizeof(*m), MEMF_CLEAR);
    if (!port || !m) {
        if (m)
            FreeVec(m);
        if (port)
            DeleteMsgPort(port);
        return;
    }
    m->msg.mn_ReplyPort = port;
    m->conf = c->conf;
    /* every window reads the split file: whether it is a tab, or the window
     * of a program rather than a shell, is known only later (rest_poll) */
    m->rest = c->rest = (struct splits_rest *)AllocVec(sizeof(struct splits_rest), MEMF_CLEAR);
    Forbid();
    c->km_user = 1;
    g_km_users++;
    if (!g_km_claim) {
        g_km_claim = 1;
        Permit();
        g_km = (keymap *)AllocVec(sizeof(keymap), MEMF_ANY | MEMF_CLEAR);
        m->km = g_km; /* 0 (no memory): no keymap, the keys stay the terminal's */
    } else
        Permit();
    w = CreateNewProcTags(NP_Entry, (ULONG)config_worker,
                          NP_Name, (ULONG)"vtcon config", NP_StackSize, 8192,
                          NP_Input, 0, NP_Output, 0,
                          NP_CloseInput, FALSE, NP_CloseOutput, FALSE,
                          NP_ConsoleTask, 0, TAG_DONE);
    if (!w) {
        FreeVec(m);
        DeleteMsgPort(port);
        if (c->rest) {
            FreeVec(c->rest);
            c->rest = 0;
        }
        return; /* no worker: the built-in defaults stand */
    }
    /* CreateMsgPort binds the port to us: the worker's reply sets its
     * signal whenever it comes, so WaitPort cannot miss it. The port stays
     * private -- AddPort put it on exec's public list, and deleting it
     * without RemPort left a freed node there (every window open corrupted
     * the system port list, 2026-10-02 review). The worker only reads a file:
     * waiting for it here is what the ROM con-handler does for its own
     * reads; DOS is not waiting on us any more, so it can answer the worker. */
    PutMsg(&w->pr_MsgPort, (struct Message *)m);
    WaitPort(port);
    GetMsg(port);
    c->nerd_ttf = m->nerd_ttf;
    c->theme_text = m->theme; /* a new tab starts in the active Patina theme (apply_profile) */
    c->theme_len = m->theme_len;
    FreeVec(m);
    DeleteMsgPort(port);
    if (c->rest && c->rest->n < 2) {
        FreeVec(c->rest); /* no saved split */
        c->rest = 0;
    }
}

static void watch_start(con *c)
{
    if (!c->conf)
        return;
    c->watch_port = CreateMsgPort();
    c->watch = (struct watch_msg *)AllocVec(sizeof(struct watch_msg), MEMF_PUBLIC | MEMF_CLEAR);
    if (!c->watch_port || !c->watch)
        goto fail; /* the watcher makes its table when the file changes */
    c->watch->msg.mn_ReplyPort = c->watch_port;
    c->watch->msg.mn_Length = sizeof(struct watch_msg);
    c->watch_task = CreateNewProcTags(NP_Entry, (ULONG)watch_worker, NP_Name, (ULONG)"vtcon watch",
                                      NP_StackSize, 8192, NP_Input, 0, NP_Output, 0,
                                      NP_CloseInput, FALSE, NP_CloseOutput, FALSE,
                                      NP_ConsoleTask, 0, TAG_DONE);
    if (!c->watch_task)
        goto fail;
    PutMsg(&c->watch_task->pr_MsgPort, &c->watch->msg);
    return;
fail:
    if (c->watch) {
        FreeVec(c->watch);
        c->watch = 0;
    }
    if (c->watch_port)
        DeleteMsgPort(c->watch_port);
    c->watch_port = 0;
}

static void watch_stop(con *c)
{
    struct watch_msg *m;
    if (!c->watch_task)
        return;
    if (c->watch_held) {
        c->watch->quit = 1;
        c->watch_held = 0;
        PutMsg(&c->watch_task->pr_MsgPort, &c->watch->msg);
    } else
        Signal(&c->watch_task->pr_Task, SIGBREAKF_CTRL_C);
    for (;;) {
        WaitPort(c->watch_port);
        m = (struct watch_msg *)GetMsg(c->watch_port);
        if (!m)
            continue;
        if (m->done)
            break;
        m->quit = 1; /* a table on its way when we asked: back, quitting */
        PutMsg(&c->watch_task->pr_MsgPort, &m->msg);
    }
    c->watch_task = 0;
    if (c->watch->conf)
        FreeVec(c->watch->conf); /* a table on its way when we quit */
    if (c->watch->theme)
        FreeVec(c->watch->theme);
    FreeVec(c->watch);
    c->watch = 0;
    DeleteMsgPort(c->watch_port);
    c->watch_port = 0;
}

static int profile_exists(const upconf *cf, const char *name)
{
    const char *names[UC_MAX_PROFILES + 1];
    int n = upconf_profiles(cf, names), i;
    for (i = 0; i < n; i++)
        if (str_ieq(names[i], name))
            return 1;
    return 0;
}

/* A profile's or a theme's colours other than fg/bg: cursor, selection,
 * palette. theme: what the section does not set goes back to the built-in
 * look (a theme replaces the colours, as UP-Term Prefs' Theme... does). */
static void apply_colours_rest(con *c, const upconf *cf, const char *p, int theme)
{
    const char *v = upconf_str(cf, p, "cursor-color", 0);
    int i;
    if (v && !str_ieq(v, "inverse"))
        c->w.cursor_rgb = upconf_rgb(cf, p, "cursor-color", VR_KEEP);
    else if (theme)
        c->w.cursor_rgb = VR_KEEP;
    /* either key alone is enough: whichever is unset keeps the swapped value */
    c->w.sel_fg_rgb = upconf_rgb(cf, p, "selection-fg", VR_KEEP);
    c->w.sel_bg_rgb = upconf_rgb(cf, p, "selection-bg", VR_KEEP);
    /* the own screen's pens 1-2 (own_pens.h): stock or text-first; unset follows the theme's darkness */
    v = upconf_str(cf, p, "pen-order", 0);
    if (v)
        c->pen_opts = (UBYTE)((c->pen_opts & PEN_EIGHT) | (str_ieq(v, "stock") ? OP_STOCK : str_ieq(v, "text-first") ? OP_TEXT : OP_AUTO));
    else if (theme)
        c->pen_opts &= PEN_EIGHT; /* OP_AUTO */
    v = upconf_str(cf, p, "palette", 0);
    if (theme)
        for (i = 0; i < 16; i++)
            c->w.pal16[i] = 0;
    if (v)
        upconf_palette_parse(v, c->w.pal16); /* 0x01RRGGBB, 0 = not remapped */
}

/* fg and bg, then the rest. */
static void apply_colours(con *c, const upconf *cf, const char *p, int theme)
{
    ULONG fg = upconf_rgb(cf, p, "fg", VR_KEEP);
    ULONG bg = upconf_rgb(cf, p, "bg", VR_KEEP);
    if (fg != VR_KEEP)
        c->w.fg_rgb = fg;
    if (bg != VR_KEEP)
        c->w.bg_rgb = bg;
    apply_colours_rest(c, cf, p, theme);
}

/* The colours: the active Patina theme beats the profile's (upconf_colour_source); the window spec beats both.
 * p is the profile section, 0 when the file has none: the theme still applies then. */
static void apply_profile_colours(con *c, const char *p, const upconf *t)
{
    const upconf *src = c->conf;
    const char *sec = p;
    int is_theme = 0;
    if (t)
        src = upconf_colour_source(c->conf, p, t, &sec, &is_theme);
    if (sec) {
        if (!c->colours_spec)
            apply_colours(c, src, sec, is_theme);
        else
            apply_colours_rest(c, src, sec, is_theme);
    }
}

/* The active Patina theme (c->theme_text) parsed once: 0 when there is none (or no memory). Free with FreeVec. */
static upconf *theme_table(con *c)
{
    upconf *t = c->theme_text ? (upconf *)AllocVec(sizeof(upconf), MEMF_ANY | MEMF_CLEAR) : 0;
    if (t)
        upconf_parse(t, c->theme_text, c->theme_len);
    return t;
}

/* The font of profile p under the theme (upconf_font_source), when the window has none yet. */
static void apply_profile_font(con *c, const char *p, const upconf *t)
{
    const char *v = upconf_font_source(c->conf, p, t);
    if (v && !c->w.fontname[0])
        parse_conf_font(v, c->w.fontname, sizeof(c->w.fontname), &c->w.fontsize);
}

/* The profile's values for every knob the spec did not set (precedence:
 * built-in defaults < profile < window spec; plan 2026-10-01). A profile
 * the file does not know falls back to "default". */
static void apply_profile(con *c)
{
    const char *p, *v;
    upconf *t;
    c->link_open[0] = 0; /* none: OpenURL %s (h_open_link) */
    c->term[0] = 0;
    c->colors[0] = 0;
    p = upconf_window_profile(c->conf, c->profile);
    /* glyphs the bitmap font lacks: an outline font's (F1); "" none. Before any return: a window with
     * no profile (no file, or the shipped sample whose sections are all comments) still gets the
     * SymbolsNerdFontMono default (R3C-UD6-NERD-QMARK: a fresh install drew the Nerd icons as '?') */
    upconf_font_fallback(c->conf, p, c->nerd_ttf, c->w.fallback, sizeof(c->w.fallback));
    t = theme_table(c); /* a null c->conf (no memory) is no profile: the theme still applies, the rest stays built-in */
    if (!p) {
        apply_profile_font(c, 0, t);
        apply_profile_colours(c, 0, t); /* no profile in the file: the active theme still colours the window */
        if (t)
            FreeVec(t);
        return;
    }
    /* OSC 8: the command a Ctrl + clicked link runs, %s the URL */
    copy_str(c->link_open, upconf_str(c->conf, p, "link-open", ""), sizeof(c->link_open));
    v = upconf_str(c->conf, p, "term", "");
    if (slash_term_ok(v))
        copy_str(c->term, v, sizeof(c->term));
    v = upconf_str(c->conf, p, "colors", "");
    if (slash_colors_ok(v))
        copy_str(c->colors, v, sizeof(c->colors));
    apply_profile_font(c, p, t); /* the theme's Shell Font beats the profile's; the spec's beats both */
    /* a screen of its own (P1): screen = workbench | own | fullscreen,
     * screen-mode = 0xID, screen-depth = n -- under the window's own
     * OWNSCREEN / FULLSCREEN / PUBSCREEN / SCREENMODE / DEPTH */
    if (!c->own_screen && !c->screen[0]) {
        v = upconf_str(c->conf, p, "screen", 0);
        if (v && str_ieq(v, "own"))
            c->own_screen = 1;
        else if (v && str_ieq(v, "fullscreen"))
            c->own_screen = 2;
    }
    if (c->mode_id == (ULONG)INVALID_ID && (v = upconf_str(c->conf, p, "screen-mode", 0)) != 0) {
        ULONG m = 0;
        if (v[0] == '0' && (v[1] == 'x' || v[1] == 'X'))
            v += 2;
        for (; *v; v++) {
            char h = *v;
            if (h >= '0' && h <= '9') m = m * 16 + (ULONG)(h - '0');
            else if (h >= 'a' && h <= 'f') m = m * 16 + (ULONG)(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') m = m * 16 + (ULONG)(h - 'A' + 10);
            else break;
        }
        c->mode_id = m;
    }
    if (!c->depth && upconf_get(c->conf, p, "screen-depth"))
        c->depth = (int)upconf_int(c->conf, p, "screen-depth", 0);
    /* font-aspect = off: the font as asked on every screen (P2) */
    v = upconf_str(c->conf, p, "font-aspect", 0);
    c->w.aspect_off = v && str_ieq(v, "off");
    v = upconf_str(c->conf, p, "eight-color-screen", 0);
    c->pen_opts = (UBYTE)((c->pen_opts & PEN_ORDER) | (v && str_ieq(v, "on") ? PEN_EIGHT : 0));
    apply_profile_colours(c, p, t);
    if (t)
        FreeVec(t);
    /* no key: the built-in 500 (sb_lines 0); "scrollback = 0": none (-1),
     * as Settings > Scrollback > None saves it */
    if (upconf_get(c->conf, p, "scrollback")) {
        long n = upconf_int(c->conf, p, "scrollback", 0);
        c->w.sb_lines = n > 0 ? (int)n : -1;
    } else
        c->w.sb_lines = 0;
    /* the steady DECSCUSR shapes (2, 4, 6): blinking is cursor-blink's
     * (1, 3, 5 blink by themselves -- every shape blinked once the frame
     * clock ran, whatever Blinking said) */
    v = upconf_str(c->conf, p, "cursor", 0);
    if (v) {
        if (str_ieq(v, "block"))
            c->w.cursor_style = 2;
        else if (str_ieq(v, "underline"))
            c->w.cursor_style = 4;
        else if (str_ieq(v, "bar"))
            c->w.cursor_style = 6;
    }
    if (upconf_get(c->conf, p, "cursor-blink"))
        c->w.cursor_blink = sd_conf_key_index("cursor-blink", c->conf, p);
    /* K36: kitty animations play on the frame clock (D14: on); off keeps the image on its current frame */
    v = upconf_str(c->conf, p, "image-animation", 0);
    c->w.image_animation = !(v && str_ieq(v, "off"));
    v = upconf_str(c->conf, p, "bell", 0);
    if (v) {
        if (str_ieq(v, "none"))
            c->w.bell = 0;
        else if (str_ieq(v, "visual"))
            c->w.bell = 2;
        else if (str_ieq(v, "beep"))
            c->w.bell = 1;
    }
    if (upconf_get(c->conf, p, "bold-bright"))
        c->w.bold_bright = sd_conf_key_index("bold-bright", c->conf, p);
    if (upconf_get(c->conf, p, "meta"))
        c->w.meta_alt = sd_conf_key_index("meta", c->conf, p); /* index 1 is alt (vtwin reset: the default); 0 moves Meta to Left Amiga */
    v = upconf_str(c->conf, p, "program-clipboard", 0);
    if (v) /* OSC 52: write (default) | read-write | off */
        c->w.clip_access = str_ieq(v, "off") ? 0 : str_ieq(v, "read-write") ? VT_CLIP_WRITE | VT_CLIP_READ
                         : VT_CLIP_WRITE;
    if (upconf_get(c->conf, p, "copy-on-select"))
        c->w.copy_on_select = sd_conf_key_index("copy-on-select", c->conf, p);
    if (upconf_get(c->conf, p, "wheel"))
        c->w.wheel_scroll = sd_conf_key_index("wheel", c->conf, p);
    if (upconf_get(c->conf, p, "reflow"))
        c->w.reflow = sd_conf_key_index("reflow", c->conf, p);
    if (upconf_get(c->conf, p, "ansi-music"))
        c->w.music = sd_conf_key_index("ansi-music", c->conf, p);
    if (upconf_get(c->conf, p, "backspace"))
        c->w.backspace_bs = sd_conf_key_index("backspace", c->conf, p); /* del (^?, the default) or bs (^H) */
    if (upconf_get(c->conf, p, "amiga-keys"))
        c->w.amiga_keys = sd_conf_key_index("amiga-keys", c->conf, p); /* Shift+Left / Right as Home / End */
    if (upconf_get(c->conf, p, "dither"))
        c->w.dither = sd_conf_key_index("dither", c->conf, p); /* few-pen screens dither */
    if (upconf_get(c->conf, p, "copper-colours"))
        c->w.copper = sd_conf_key_index("copper-colours", c->conf, p);
    if (upconf_get(c->conf, p, "copper-pens"))
        c->w.copper_pens = sd_conf_key_index("copper-pens", c->conf, p);
    if (upconf_get(c->conf, p, "outline-antialias"))
        c->w.outline_aa = sd_conf_key_index("outline-antialias", c->conf, p); /* outline glyphs drawn smoothed */
    if (upconf_get(c->conf, p, "outline-blend-dest")) /* R6.A: Prefs > Advanced row (D6) and the profile key */
        c->w.blend_dest = strcmp(upconf_str(c->conf, p, "outline-blend-dest", "on"), "off") != 0;
    if (upconf_get(c->conf, p, "padding-color"))
        c->w.pad_extend = sd_conf_key_index("padding-color", c->conf, p); /* the strips beside the grid: background or extend */
    if (upconf_get(c->conf, p, "scroll-mode"))
        c->w.scroll_pages = sd_conf_key_index("scroll-mode", c->conf, p); /* a flood: every line scrolls through, or page jumps */
    if (upconf_get(c->conf, p, "scrollbar"))
        c->sbar_on = sd_conf_key_index("scrollbar", c->conf, p);
    if (upconf_get(c->conf, p, "window-border"))
        c->border_on = sd_conf_key_index("window-border", c->conf, p);
    if (upconf_get(c->conf, p, "window-title"))
        c->title_on = sd_conf_key_index("window-title", c->conf, p);
    v = upconf_str(c->conf, p, "completion", 0);
    c->kingcon = v && str_ieq(v, "kingcon");
    rip_apply(c, sd_conf_key_index("rip", c->conf, p));
    v = upconf_str(c->conf, p, "split-restore", 0);
    c->split_restore = !v ? PREFS_SPLIT_OFF : str_ieq(v, "programs") ? PREFS_SPLIT_PROGRAMS
                     : str_ieq(v, "layout") ? PREFS_SPLIT_LAYOUT : PREFS_SPLIT_OFF;
    c->kc_style = le_kc_fncmode(upconf_str(c->conf, p, "kingcon-mode", ""));
    c->kc_info = sd_conf_key_index("kingcon-info", c->conf, p);
    c->kc_cache = sd_conf_key_index("kingcon-cache", c->conf, p);
}

/* "x/y/w/h/title/OPT/OPT..." after the colon. A w or h of 0 is the screen's
 * width or height (winspec.h), resolved when the window opens. */
/* The window flags with or without the border (window-border, Settings > Window border): off is NOBORDER's
 * set, no drag bar, depth or size gadget (no scroll bar either: sbar_gad_fits), so the text gets the whole
 * window; with window-title = off the close gadget goes too: a close gadget alone makes Intuition draw a
 * title bar (borderless windows get no WA_Title, winspec_wa_title), so the bare window's text starts at
 * row 0. On gives back everything it took. Always from the on state, so a title bar change while the
 * border is off takes or gives the close gadget. Flags only: create_window opens with them. */
static void border_flags(con *c, int on)
{
    const ULONG gads = WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_SIZEGADGET | (c->title_on ? 0 : WFLG_CLOSEGADGET);
    c->wflags = (c->wflags | c->border_bits) & ~WFLG_BORDERLESS;
    c->border_bits = (UWORD)(on ? 0 : c->wflags & gads);
    if (!on)
        c->wflags = (c->wflags & ~gads) | WFLG_BORDERLESS;
}

static void parse_spec(con *c, const char *s)
{
    char field[128];
    int fno = 0, k, colours = 0;
    c->wx = 0;
    c->wy = 0;
    /* a re-parse after a failed open (FIRST-NEWSHELL) must not keep the old spec's options */
    c->wait_close = c->auto_open = c->font_spec = c->pane_serial = 0;
    c->foreign = 0;
    c->tab_host[0] = 0;
    memset(&c->wopt, 0, sizeof(c->wopt));
    c->ww = 640;
    c->wh = 200;
    copy_str(c->w.title, "vtcon", sizeof(c->w.title));
    c->w.pers = VT_XTERM;
    if (node_named(c, "CON") || node_named(c, "RAW"))
        c->w.pers = VT_AMIGA; /* options below may still choose another */
    if (node_named(c, "RAW"))
        c->raw = 1;
    c->w.fg_rgb = c->w.bg_rgb = VR_KEEP;
    vtwin_profile_defaults(&c->w); /* a profile may change them */
    copy_str(c->profile, "default", sizeof(c->profile));
    c->own_screen = 0;
    screenreq_clear(&c->screen_want);
    c->pubname[0] = 0;
    c->mode_id = (ULONG)INVALID_ID;
    c->depth = 0;
    c->wflags = WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_SIZEGADGET | WFLG_SIZEBRIGHT |
                WFLG_ACTIVATE | WFLG_SMART_REFRESH;
    c->sbar_on = 1; /* a sizable window shows its scroll bar unless the profile hides it */
    c->border_on = 1;
    c->title_on = 0; /* window-title default off: with the border off, a bare window */
    for (;;) {
        int n = 0;
        const char *rest;
        while (*s && *s != '/' && n < (int)sizeof(field) - 1) {
            if (*s == '\\' && s[1])
                s++;
            field[n++] = *s++;
        }
        field[n] = 0;
        if (fno < 4) {
            LONG v = 0;
            const char *p = field;
            int any = 0;
            while (*p >= '0' && *p <= '9') {
                v = v * 10 + (*p++ - '0');
                any = 1;
            }
            if (any) {
                if (fno == 0)
                    c->wx = (WORD)v;
                else if (fno == 1)
                    c->wy = (WORD)v;
                else if (fno == 2)
                    c->ww = (WORD)v;
                else
                    c->wh = (WORD)v;
            }
        } else if (fno == 4) {
            if (n)
                copy_str(c->w.title, field, sizeof(c->w.title));
        } else if (winspec_option(field, &c->wopt)) {
            /* CELLS cxr, CENTRE, FRONT, CLOSEINACTIVE: winspec.c parses them */
        } else if (str_ieq(field, "CLOSE")) {
            c->wflags |= WFLG_CLOSEGADGET;
        } else if (str_ieq(field, "WAIT")) {
            c->wait_close = 1;
        } else if (str_ieq(field, "BACKDROP")) {
            c->wflags |= WFLG_BACKDROP | WFLG_BORDERLESS;
            c->wflags &= ~(WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_SIZEGADGET);
        } else if (str_ieq(field, "NODRAG")) {
            c->wflags &= ~WFLG_DRAGBAR;
        } else if (str_ieq(field, "NOBORDER")) {
            /* borderless and bare: no drag bar, depth or size gadget (AM-OSD); no spec in the
             * repo relied on them. No size gadget and no border also means no scroll bar
             * (sbar_gad_fits), as the owner decided. CLOSE after it still adds the close gadget. */
            c->wflags |= WFLG_BORDERLESS;
            c->wflags &= ~(WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_SIZEGADGET);
        } else if (str_ieq(field, "NOSIZE")) {
            c->wflags &= ~(WFLG_SIZEGADGET | WFLG_SIZEBRIGHT);
        } else if (str_ieq(field, "NODEPTH")) {
            c->wflags &= ~WFLG_DEPTHGADGET;
        } else if (str_ieq(field, "INACTIVE")) {
            c->wflags &= ~WFLG_ACTIVATE;
        } else if (str_ieq(field, "AUTO")) {
            c->auto_open = 1; /* the window opens on the first read or write */
        } else if (str_ipre(field, "WINDOW", &rest)) {
            /* WINDOW 0xaddr: draw into a window someone else opened */
            ULONG v = 0;
            if (rest[0] == '0' && (rest[1] == 'x' || rest[1] == 'X'))
                rest += 2;
            for (; *rest; rest++) {
                char h = *rest;
                if (h >= '0' && h <= '9') v = v * 16 + (ULONG)(h - '0');
                else if (h >= 'a' && h <= 'f') v = v * 16 + (ULONG)(h - 'a' + 10);
                else if (h >= 'A' && h <= 'F') v = v * 16 + (ULONG)(h - 'A' + 10);
                else break;
            }
            c->foreign = (struct Window *)v;
        } else if (str_ieq(field, "SIMPLE") || str_ieq(field, "SMART")) {
            /* SMART refresh always: the cell grid redraws on refresh anyway */
        } else if (str_ieq(field, "XTERM")) {
            c->w.pers = VT_XTERM;
        } else if (str_ieq(field, "AMIGA")) {
            c->w.pers = VT_AMIGA;
        } else if (str_ieq(field, "PCANSI")) {
            c->w.pers = VT_PCANSI;
        } else if (str_ieq(field, "LATIN1")) {
            c->w.latin1 = 1;
        } else if (str_ieq(field, "DARK")) {
            c->w.fg_rgb = 0xC0C0C0UL; /* light grey on black */
            c->w.bg_rgb = 0x000000UL;
            colours = 1;
        } else if (str_ieq(field, "LIGHT")) {
            colours = 1; /* the screen's text and background pens */
        } else if (str_ipre(field, "FG", &rest)) {
            c->w.fg_rgb = parse_rgb(rest);
            colours = 1;
        } else if (str_ipre(field, "BG", &rest)) {
            c->w.bg_rgb = parse_rgb(rest);
            colours = 1;
        } else if (str_ieq(field, "CP437")) {
            c->w.cp437 = 1;
        } else if (str_ieq(field, "OWNSCREEN")) {
            c->own_screen = c->own_screen ? c->own_screen : 1;
        } else if (str_ieq(field, "FULLSCREEN")) {
            c->own_screen = 2;
        } else if (str_ipre(field, "PUBSCREEN", &rest)) {
            /* a screen of its own, public under this name */
            copy_str(c->pubname, rest, sizeof(c->pubname));
            c->own_screen = c->own_screen ? c->own_screen : 1;
        } else if (str_ipre(field, "SCREENMODE", &rest)) {
            ULONG v = 0;
            if (rest[0] == '0' && (rest[1] == 'x' || rest[1] == 'X'))
                rest += 2;
            for (; *rest; rest++) {
                char h = *rest;
                if (h >= '0' && h <= '9') v = v * 16 + (ULONG)(h - '0');
                else if (h >= 'a' && h <= 'f') v = v * 16 + (ULONG)(h - 'a' + 10);
                else if (h >= 'A' && h <= 'F') v = v * 16 + (ULONG)(h - 'A' + 10);
                else break;
            }
            c->mode_id = v;
        } else if (str_ipre(field, "DEPTH", &rest)) {
            c->depth = 0;
            for (; *rest >= '0' && *rest <= '9'; rest++)
                c->depth = c->depth * 10 + (*rest - '0');
        } else if (str_ipre(field, "SCREEN", &rest)) {
            copy_str(c->screen, rest, sizeof(c->screen));
        } else if ((k = alt_font_option(field, &rest)) != 0) {
            /* FONT1..FONT9 name.font size: SGR 11-19; FRAKTUR: SGR 20 */
            parse_font(rest, c->w.altname[k], sizeof(c->w.altname[k]), &c->w.altsize[k]);
        } else if (str_ipre(field, "FONT", &rest)) {
            /* FONT name.font size */
            parse_font(rest, c->w.fontname, sizeof(c->w.fontname), &c->w.fontsize);
            c->font_spec = 1;
        } else if (str_ipre(field, "TAB", &rest)) {
            /* TAB port: a tab in that host's window (UP-Term > New tab) */
            copy_str(c->tab_host, rest, sizeof(c->tab_host));
        } else if (str_ipre(field, "PANE", &rest)) {
            /* PANE n: the split the host spawned this tab for (UP-Term > Split right) */
            c->pane_serial = 0;
            for (; *rest >= '0' && *rest <= '9'; rest++)
                c->pane_serial = c->pane_serial * 10 + (*rest - '0');
        } else if (str_ipre(field, "PROFILE", &rest)) {
            /* PROFILE name: the config profile (the file's, else "default") */
            while (*rest == ' ')
                rest++;
            copy_str(c->profile, rest, sizeof(c->profile));
        }
        fno++;
        if (*s != '/')
            break;
        s++;
    }
    c->colours_spec = colours;
    /* Black background unless the options chose colours (owner, 2026-09-29:
     * program colours sat on the Workbench's grey). Every personality: a CON:
     * window speaks the amiga escape dialect but looks like an XCON: one
     * (owner, 2026-10-21); pens 0 and 1 draw with this ground, pens 2-7
     * stay screen pens (vt_resolve_colors). LIGHT asks for the screen's pens
     * anywhere. */
    {
        unsigned long gfg, gbg;
        if (winspec_ground(colours, &gfg, &gbg)) {
            c->w.fg_rgb = gfg;
            c->w.bg_rgb = gbg;
        }
    }
    c->spec_fg = c->w.fg_rgb;
    c->spec_bg = c->w.bg_rgb;
    apply_profile(c); /* the profile's values, under the spec's own options */
    if (!c->border_on && !(c->wflags & WFLG_BORDERLESS))
        border_flags(c, 0); /* window-border = off: as NOBORDER; a spec's NOBORDER (and its CLOSE) stays either way */
}

static void le_out(void *u, const unsigned char *b, long n);
static void history_load(con *c);
static void close_window(con *c);

static void find_close(con *c); /* the find prompt (see the find prompt section) */
static void sel_close(con *c);  /* KingCON's selection window (see the KingCON section) */
static void sel_idcmp(con *c);
static void kc_tab(con *c, int mode);
static void kc_finish(con *c, struct complete_req *q);
static void kc_cyc_end(con *c);
static int sb_size(const con *c);
static void watch_take(con *c);
static void tab_command(con *c, int what);
static void slot_font_share(con *c);
static void tab_command_arg(con *c, int what, const char *arg);
static void sbar_apply(con *c);
static int kc_cyc_key(con *c, const vt_u8 *b, int n, long key, int mods);
static void kc_menu(con *c, int mode);
static int slash_run(con *c, const char *line, int len, char *ans, int cap, int typed);
static void answer_print(con *c, const char *ans);
static long output(con *c, const vt_u8 *b, long n);
static int find_open(con *c);
static void close_gadget(con *c);

/* ---- the window's menu -------------------------------------------------------- */

/* the items' ids: handler/menu_ids.h (the slash commands name them too) */

/* The items' command keys are not here: menu_add sets them from the keymap
 * (kact_comm_key), so the menu shows the keys the keymap file binds. Intuition
 * hands such a key in as MENUPICK (either Amiga key), which picks the same
 * action. */
#define MD_ROW(type, label, key, id) { type, (STRPTR)(label), (STRPTR)(key), 0, 0, (APTR)(id) },
static const struct NewMenu menu_def[] = {
    MENU_DEF_ROWS
};
#undef MD_ROW

/* With completion = kingcon, KingCON's Complete menu follows (its items
 * are the keys', and the window's switches; a switch here is this window's
 * only -- Prefs keeps the profile). Checkmarks are set in menu_add. */
#define MENU_KC_ITEMS 10
static const struct NewMenu menu_kc[MENU_KC_ITEMS] = {
    { NM_TITLE, (STRPTR)"Complete", 0, 0, 0, 0 },
    { NM_ITEM, (STRPTR)"Filename", 0, 0, 0, (APTR)MENU_KC_FILE },
    { NM_ITEM, (STRPTR)"Command", 0, 0, 0, (APTR)MENU_KC_COMMAND },
    { NM_ITEM, (STRPTR)"Device", 0, 0, 0, (APTR)MENU_KC_DEVICE },
    { NM_ITEM, NM_BARLABEL, 0, 0, 0, 0 },
    { NM_ITEM, (STRPTR)"Enable cache", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_KC_CACHE },
    { NM_ITEM, (STRPTR)"Reset cache", 0, 0, 0, (APTR)MENU_KC_RESET },
    { NM_ITEM, (STRPTR)"Purge cache", 0, 0, 0, (APTR)MENU_KC_PURGE },
    { NM_ITEM, NM_BARLABEL, 0, 0, 0, 0 },
    { NM_ITEM, (STRPTR)"Show .info", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_KC_INFO }
};

/* Help, the strip's last menu: the tour of what the terminal does
 * (UPDemo, in a new tab; /demo too), the slash commands (/help too) and the
 * shell tutorial (a tab; /tutorial too) */
#define MENU_HELP_ITEMS 4
static const struct NewMenu menu_help[MENU_HELP_ITEMS] = {
    { NM_TITLE, (STRPTR)"Help", 0, 0, 0, 0 },
    { NM_ITEM, (STRPTR)"Demo tour", 0, 0, 0, (APTR)MENU_DEMO },
    { NM_ITEM, (STRPTR)"Slash commands", 0, 0, 0, (APTR)MENU_HELP_SLASH },
    { NM_ITEM, (STRPTR)"Shell tutorial", 0, 0, 0, (APTR)MENU_TUTORIAL }
};

/* Settings: what UP-Term Prefs sets for a profile, for this window, live
 * (plan H9). The checkmarks show the window's settings (menu_checked); a
 * pick changes the window only -- Prefs keeps the profile. MutualExclude
 * bits are the item's place in its submenu. KingCON's .info and cache
 * switches are in its Complete menu. */
#define MENU_SET_ITEMS 74
static const struct NewMenu menu_set[MENU_SET_ITEMS] = {
    { NM_TITLE, (STRPTR)"Settings", 0, 0, 0, 0 },
    { NM_ITEM, (STRPTR)"Font...", 0, 0, 0, (APTR)MENU_SET_FONT },
    { NM_ITEM, (STRPTR)"Theme...", 0, 0, 0, (APTR)MENU_SET_THEME },
    { NM_ITEM, (STRPTR)"Screen", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Workbench", 0, CHECKIT, 6, (APTR)MENU_SCREEN_WB },
    { NM_SUB, (STRPTR)"Own screen", 0, CHECKIT, 5, (APTR)MENU_SCREEN_OWN },
    { NM_SUB, (STRPTR)"Full screen", 0, CHECKIT, 3, (APTR)MENU_SCREEN_FULL },
    { NM_ITEM, NM_BARLABEL, 0, 0, 0, 0 },
    { NM_ITEM, (STRPTR)"Cursor", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Block", 0, CHECKIT, 6, (APTR)MENU_SET_BLOCK },
    { NM_SUB, (STRPTR)"Underline", 0, CHECKIT, 5, (APTR)MENU_SET_UNDERLINE },
    { NM_SUB, (STRPTR)"Bar", 0, CHECKIT, 3, (APTR)MENU_SET_BAR },
    { NM_SUB, NM_BARLABEL, 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Blinking", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_BLINK },
    { NM_ITEM, (STRPTR)"Bell", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"None", 0, CHECKIT, 6, (APTR)MENU_SET_BELL_NONE },
    { NM_SUB, (STRPTR)"Beep", 0, CHECKIT, 5, (APTR)MENU_SET_BELL_BEEP },
    { NM_SUB, (STRPTR)"Visual", 0, CHECKIT, 3, (APTR)MENU_SET_BELL_VISUAL },
    { NM_ITEM, (STRPTR)"Scrollback", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"None", 0, CHECKIT, 30, (APTR)MENU_SET_SB_NONE },
    { NM_SUB, (STRPTR)"500 lines", 0, CHECKIT, 29, (APTR)MENU_SET_SB_500 },
    { NM_SUB, (STRPTR)"1000 lines", 0, CHECKIT, 27, (APTR)MENU_SET_SB_1000 },
    { NM_SUB, (STRPTR)"2000 lines", 0, CHECKIT, 23, (APTR)MENU_SET_SB_2000 },
    { NM_SUB, (STRPTR)"5000 lines", 0, CHECKIT, 15, (APTR)MENU_SET_SB_5000 },
    { NM_ITEM, (STRPTR)"Bold is bright", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_BOLD },
    { NM_ITEM, (STRPTR)"Meta key", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Left Amiga", 0, CHECKIT, 2, (APTR)MENU_SET_META_AMIGA },
    { NM_SUB, (STRPTR)"Alt", 0, CHECKIT, 1, (APTR)MENU_SET_META_ALT },
    { NM_ITEM, (STRPTR)"Terminal type", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"vtcon", 0, CHECKIT, 14, (APTR)MENU_SET_TERM_VTCON },
    { NM_SUB, (STRPTR)"xterm-256color", 0, CHECKIT, 13, (APTR)MENU_SET_TERM_XTERM },
    { NM_SUB, (STRPTR)"screen-256color", 0, CHECKIT, 11, (APTR)MENU_SET_TERM_SCREEN },
    { NM_SUB, (STRPTR)"Not set", 0, CHECKIT, 7, (APTR)MENU_SET_TERM_NONE },
    { NM_ITEM, (STRPTR)"Colour mode", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Full colour (RGB)", 0, CHECKIT, 14, (APTR)MENU_SET_COLORS_RGB },
    { NM_SUB, (STRPTR)"256 colours", 0, CHECKIT, 13, (APTR)MENU_SET_COLORS_256 },
    { NM_SUB, (STRPTR)"16 colours", 0, CHECKIT, 11, (APTR)MENU_SET_COLORS_16 },
    { NM_SUB, (STRPTR)"Not told", 0, CHECKIT, 7, (APTR)MENU_SET_COLORS_NONE },
    { NM_ITEM, (STRPTR)"Copy on select", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_COPY },
    { NM_ITEM, (STRPTR)"Wheel scrolls", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_WHEEL },
    { NM_ITEM, (STRPTR)"Reflow text", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_REFLOW },
    { NM_ITEM, (STRPTR)"Scroll bar", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_SCROLLBAR },
    { NM_ITEM, (STRPTR)"Window border", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_BORDER },
    { NM_ITEM, (STRPTR)"Window title bar", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_TITLEBAR },
    { NM_ITEM, (STRPTR)"Backspace key sends", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Delete", 0, CHECKIT, 2, (APTR)MENU_SET_BS_DEL },
    { NM_SUB, (STRPTR)"Backspace", 0, CHECKIT, 1, (APTR)MENU_SET_BS_BS },
    { NM_ITEM, (STRPTR)"AmigaShell keys", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_AMIGA_KEYS },
    { NM_ITEM, (STRPTR)"Dither on few colours", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_DITHER },
    { NM_ITEM, (STRPTR)"Outline Antialias", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_OUTLINE_AA },
    { NM_ITEM, (STRPTR)"Padding colour", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Background", 0, CHECKIT, 2, (APTR)MENU_SET_PAD_BG },
    { NM_SUB, (STRPTR)"Extend the edge cells", 0, CHECKIT, 1, (APTR)MENU_SET_PAD_EXTEND },
    { NM_ITEM, (STRPTR)"Scroll mode", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Line by line", 0, CHECKIT, 2, (APTR)MENU_SET_SCROLL_LINES },
    { NM_SUB, (STRPTR)"Page jumps", 0, CHECKIT, 1, (APTR)MENU_SET_SCROLL_PAGES },
    { NM_ITEM, (STRPTR)"Programs may", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Set the clipboard", 0, CHECKIT, 6, (APTR)MENU_SET_CLIP_WRITE },
    { NM_SUB, (STRPTR)"Set and read the clipboard", 0, CHECKIT, 5, (APTR)MENU_SET_CLIP_READ_WRITE },
    { NM_SUB, (STRPTR)"Not use the clipboard", 0, CHECKIT, 3, (APTR)MENU_SET_CLIP_OFF },
    { NM_ITEM, (STRPTR)"Keep splits", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Off", 0, CHECKIT, 6, (APTR)MENU_SET_SPLIT_OFF },
    { NM_SUB, (STRPTR)"Layout", 0, CHECKIT, 5, (APTR)MENU_SET_SPLIT_LAYOUT },
    { NM_SUB, (STRPTR)"Layout and programs", 0, CHECKIT, 3, (APTR)MENU_SET_SPLIT_PROGRAMS },
    { NM_ITEM, NM_BARLABEL, 0, 0, 0, 0 },
    { NM_ITEM, (STRPTR)"Tab completion", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Unix", 0, CHECKIT, 2, (APTR)MENU_SET_UNIX },
    { NM_SUB, (STRPTR)"KingCON", 0, CHECKIT, 1, (APTR)MENU_SET_KINGCON },
    { NM_ITEM, (STRPTR)"KingCON style", 0, 0, 0, 0 },
    { NM_SUB, (STRPTR)"Window", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_KC_W },
    { NM_SUB, (STRPTR)"List", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_KC_L },
    { NM_SUB, (STRPTR)"Cycle", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_KC_B },
    { NM_SUB, (STRPTR)"Common part first", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_KC_C },
    { NM_SUB, (STRPTR)"Silent", 0, CHECKIT | MENUTOGGLE, 0, (APTR)MENU_SET_KC_S }
};

/* the window's scrollback in lines (the spec's -1 none, 0 the built-in 500) */
static int sb_size(const con *c)
{
    return c->w.sb_lines < 0 ? 0 : c->w.sb_lines ? c->w.sb_lines : 500;
}

/* Is the setting behind a checkmark item on in this window? */
static int menu_checked(const con *c, LONG id)
{
    int cs = c->w.cursor_style;
    int tc = slash_menu_checked(id, c->term, c->colors);
    if (tc >= 0)
        return tc;
    switch (id) {
    case MENU_SCREEN_WB: return c->own_screen == 0;
    case MENU_SCREEN_OWN: return c->own_screen == 1;
    case MENU_SCREEN_FULL: return c->own_screen == 2;
    case MENU_SET_BLOCK: return cs <= 2;
    case MENU_SET_UNDERLINE: return cs == 3 || cs == 4;
    case MENU_SET_BAR: return cs >= 5;
    case MENU_SET_BLINK: return c->w.cursor_blink;
    case MENU_SET_BELL_NONE: return c->w.bell == 0;
    case MENU_SET_BELL_BEEP: return c->w.bell == 1;
    case MENU_SET_BELL_VISUAL: return c->w.bell == 2;
    case MENU_SET_BOLD: return c->w.bold_bright;
    case MENU_SET_META_AMIGA: return !c->w.meta_alt;
    case MENU_SET_META_ALT: return c->w.meta_alt;
    case MENU_SET_COPY: return c->w.copy_on_select;
    case MENU_SET_WHEEL: return c->w.wheel_scroll;
    case MENU_SET_REFLOW: return c->w.reflow;
    case MENU_SET_SCROLLBAR: return c->sbar_on;
    case MENU_SET_BORDER: return !(c->wflags & WFLG_BORDERLESS);
    case MENU_SET_TITLEBAR: return c->title_on;
    case MENU_SET_BS_DEL: return !c->w.backspace_bs;
    case MENU_SET_BS_BS: return c->w.backspace_bs;
    case MENU_SET_AMIGA_KEYS: return c->w.amiga_keys;
    case MENU_SET_DITHER: return c->w.dither;
    case MENU_SET_OUTLINE_AA: return c->w.outline_aa;
    case MENU_SET_PAD_BG: return !c->w.pad_extend;
    case MENU_SET_PAD_EXTEND: return c->w.pad_extend;
    case MENU_SET_SCROLL_LINES: return !c->w.scroll_pages;
    case MENU_SET_SCROLL_PAGES: return c->w.scroll_pages;
    case MENU_SET_CLIP_WRITE: return c->w.clip_access == VT_CLIP_WRITE;
    case MENU_SET_CLIP_READ_WRITE: return c->w.clip_access == (VT_CLIP_WRITE | VT_CLIP_READ);
    case MENU_SET_CLIP_OFF: return c->w.clip_access == 0;
    case MENU_SET_SPLIT_OFF: return c->split_restore == PREFS_SPLIT_OFF;
    case MENU_SET_SPLIT_LAYOUT: return c->split_restore == PREFS_SPLIT_LAYOUT;
    case MENU_SET_SPLIT_PROGRAMS: return c->split_restore == PREFS_SPLIT_PROGRAMS;
    case MENU_SET_UNIX: return !c->kingcon;
    case MENU_SET_KINGCON: return c->kingcon;
    case MENU_SET_KC_W: return (c->kc_style & LE_KC_WINDOW) != 0;
    case MENU_SET_KC_L: return (c->kc_style & LE_KC_LIST) != 0;
    case MENU_SET_KC_B: return (c->kc_style & LE_KC_CYCLE) != 0;
    case MENU_SET_KC_C: return (c->kc_style & LE_KC_COMMON) != 0;
    case MENU_SET_KC_S: return (c->kc_style & LE_KC_SILENT) != 0;
    case MENU_KC_CACHE: return c->kc_cache;
    case MENU_KC_INFO: return c->kc_info;
    case MENU_SET_SB_NONE: return sb_size(c) == 0;
    case MENU_SET_SB_500: return sb_size(c) == 500;
    case MENU_SET_SB_1000: return sb_size(c) == 1000;
    case MENU_SET_SB_2000: return sb_size(c) == 2000;
    case MENU_SET_SB_5000: return sb_size(c) == 5000;
    }
    return 0;
}

static void menu_add(con *c, struct Window *win)
{
    APTR vi;
    if (!GadToolsBase || win == c->foreign)
        return; /* a window someone else opened keeps its own menus */
    {
        /* UP-Term, Settings, the Complete menu under KingCON completion, Help */
        struct NewMenu nm[sizeof(menu_def) / sizeof(menu_def[0]) + MENU_SET_ITEMS + 2 + UC_MAX_PROFILES +
                          MENU_KC_ITEMS + MENU_HELP_ITEMS];
        int n = sizeof(menu_def) / sizeof(menu_def[0]) - 1, i; /* without the NM_END */
        CopyMem((APTR)menu_def, nm, n * sizeof(struct NewMenu));
        CopyMem((APTR)menu_set, nm + n, sizeof(menu_set));
        for (i = n; i < n + MENU_SET_ITEMS; i++)
            if (!c->kingcon && (LONG)nm[i].nm_UserData == 0 && nm[i].nm_Label &&
                nm[i].nm_Label != NM_BARLABEL && !strcmp((const char *)nm[i].nm_Label, "KingCON style"))
                nm[i].nm_Flags |= NM_ITEMDISABLED; /* Unix completion has no styles */
        n += MENU_SET_ITEMS;
        {
            /* Profile: the file's profiles, the window's checked; picking
             * one switches the window to it (profile_switch) */
            const char *names[UC_MAX_PROFILES + 1];
            int np = c->conf ? upconf_profiles(c->conf, names) : 0, k;
            memset(&nm[n], 0, sizeof(struct NewMenu) * 2);
            nm[n].nm_Type = NM_ITEM;
            nm[n].nm_Label = (STRPTR)"Profile";
            n++;
            if (!np) {
                nm[n].nm_Type = NM_SUB;
                nm[n].nm_Label = (STRPTR)"default";
                nm[n].nm_Flags = CHECKIT | CHECKED | NM_ITEMDISABLED;
                n++;
            }
            for (k = 0; k < np && k < UC_MAX_PROFILES; k++, n++) {
                memset(&nm[n], 0, sizeof(struct NewMenu));
                nm[n].nm_Type = NM_SUB;
                nm[n].nm_Label = (STRPTR)names[k];
                nm[n].nm_Flags = CHECKIT | (str_ieq(names[k], c->profile) ? CHECKED : 0);
                nm[n].nm_MutualExclude = ~(1L << k) & ((1L << np) - 1);
                nm[n].nm_UserData = (APTR)(LONG)(MENU_SET_PROFILE0 + k);
            }
            memset(&nm[n], 0, sizeof(struct NewMenu));
            nm[n].nm_Type = NM_ITEM;
            nm[n].nm_Label = (STRPTR)"Save settings to profile";
            nm[n].nm_UserData = (APTR)(LONG)MENU_SET_SAVE;
            if (!c->conf)
                nm[n].nm_Flags = NM_ITEMDISABLED;
            n++;
        }
        if (c->kingcon) {
            CopyMem((APTR)menu_kc, nm + n, sizeof(menu_kc));
            n += MENU_KC_ITEMS;
        }
        CopyMem((APTR)menu_help, nm + n, sizeof(menu_help));
        n += MENU_HELP_ITEMS;
        for (i = 0; i < n; i++)
            if ((nm[i].nm_Flags & CHECKIT) && menu_checked(c, (LONG)nm[i].nm_UserData))
                nm[i].nm_Flags |= CHECKED;
        if (g_km && g_km_ready) {
            /* the keymap's one-letter Super keys as the items' command keys */
            char ck[sizeof(nm) / sizeof(nm[0])][2];
            for (i = 0; i < n; i++)
                if (nm[i].nm_Type == NM_ITEM && nm[i].nm_Label != NM_BARLABEL && (LONG)nm[i].nm_UserData > 0 &&
                    kact_comm_key(g_km, (LONG)nm[i].nm_UserData, ck[i]))
                    nm[i].nm_CommKey = (STRPTR)ck[i];
        }
        CopyMem((APTR)&menu_def[sizeof(menu_def) / sizeof(menu_def[0]) - 1], nm + n,
                sizeof(struct NewMenu));
        c->menustrip = CreateMenusA(nm, 0);
    }
    vi = c->menustrip ? GetVisualInfoA(win->WScreen, 0) : 0;
    if (!vi || !LayoutMenus(c->menustrip, vi, GTMN_NewLookMenus, TRUE, TAG_DONE) ||
        ((!c->is_tab || c->focused) && !SetMenuStrip(win, c->menustrip))) {
        FreeMenus(c->menustrip);
        c->menustrip = 0;
    }
    if (vi)
        FreeVisualInfo(vi);
}

static void menu_remove(con *c, struct Window *win)
{
    if (!c->menustrip)
        return;
    if (win && (!c->is_tab || c->focused))
        ClearMenuStrip(win); /* a hidden or unfocused tab's strip is not on the window */
    FreeMenus(c->menustrip);
    c->menustrip = 0;
}

static char prefs_cmd[160]; /* the editor's command line, built by prefs_launch for the launcher */

/* The Prefs editor, started by a process of its own: the handler makes no
 * DOS call on its own port (a reply waiting there can swallow a packet),
 * and SystemTags is all DOS. The worker starts the editor asynchronously
 * and ends. */
static void launcher(void)
{
    static struct EasyStruct missing = {
        sizeof(struct EasyStruct), 0, (UBYTE *)"UP-Term",
        (UBYTE *)"The preferences editor is not installed:\nC:UP-Term-Prefs was not found.\n\n"
                 "Install UP-Term from its archive to get it.",
        (UBYTE *)"OK"
    };
    BPTR in, out, lock;
    /* the editor's errors would go to NIL: below: say here that it is not
     * there, instead of a menu item that does nothing */
    if (!(lock = Lock((STRPTR)"C:UP-Term-Prefs", SHARED_LOCK))) {
        EasyRequestArgs(0, &missing, 0, 0);
        return;
    }
    UnLock(lock);
    in = Open((STRPTR)"NIL:", MODE_OLDFILE);
    out = Open((STRPTR)"NIL:", MODE_NEWFILE);
    if (in && out &&
        SystemTags((STRPTR)prefs_cmd, SYS_Input, in, SYS_Output, out, SYS_Asynch, TRUE,
                   TAG_DONE) != -1)
        return; /* the streams are the editor's now */
    if (in)
        Close(in);
    if (out)
        Close(out);
}


static void prefs_launch(const char *why)
{
    /* the refusal words go in as COPPER="..." (upprefs has no other channel to the window) */
    copy_str(prefs_cmd, "C:UP-Term-Prefs", sizeof(prefs_cmd));
    if (why && why[0]) {
        strncat(prefs_cmd, " COPPER=\"", sizeof(prefs_cmd) - strlen(prefs_cmd) - 1);
        strncat(prefs_cmd, why, sizeof(prefs_cmd) - strlen(prefs_cmd) - 1);
        strncat(prefs_cmd, "\"", sizeof(prefs_cmd) - strlen(prefs_cmd) - 1);
    }
    CreateNewProcTags(NP_Entry, (ULONG)launcher, NP_Name, (ULONG)"UP-Term Prefs launcher",
                      NP_StackSize, 8192, NP_Input, 0, NP_Output, 0, NP_CloseInput, FALSE,
                      NP_CloseOutput, FALSE, NP_ConsoleTask, 0, TAG_DONE);
}

#define WORK_COMP 1  /* the completion request (Tab, ASL, font, theme, save) */
#define WORK_CHECK 2 /* is the first word a command */
#define WORK_HIST 4  /* the history file */
#define WORK_GHOST 8 /* ghost text from a completion candidate (11 KB, made at the first look-up) */
#define WORK_SPLITS 16 /* the split file's write (splits_write) */
static int ensure_worker(con *c, int want);
static struct Process *opener(con *c);
static int comp_start(con *c, struct complete_req *q);
static void splits_write(con *c, char *buf, int len);

/* Settings > Font...: the ASL font requester, in the completion worker (it
 * reads FONTS:, DOS calls the handler must not make); the answer arrives
 * in finish_completion. */
static void font_ask(con *c)
{
    if (c->comp_busy || !ensure_worker(c, WORK_COMP) || !c->w.win)
        return;
    copy_str(c->comp->word, c->w.fontname[0] ? c->w.fontname : "", COMPLETE_MAX);
    c->comp->font_size = c->w.font ? c->w.font->tf_YSize : 8;
    c->comp->mode = COMPLETE_FONT;
    c->comp->kingcon = 0;
    c->comp->screen = c->w.win->WScreen;
    if (comp_start(c, c->comp))
        c->comp_busy = 1;
}

static void rgb_hex(ULONG rgb, char *out)
{
    static const char d[] = "0123456789ABCDEF";
    int i;
    if (rgb == VR_KEEP) {
        out[0] = 0;
        return;
    }
    for (i = 5; i >= 0; i--, rgb >>= 4)
        out[i] = d[rgb & 15];
    out[6] = 0;
}

static void window_style_fields(con *c, prefs_fields *f);

/* The window's settings now, as UP-Term Prefs' fields for its profile:
 * the profile's own values first (what no menu sets, the scrollback),
 * then everything the window has changed. */
static void window_fields(con *c, prefs_fields *f)
{
    int cs = c->w.cursor_style, k = 0;
    prefs_from_conf(f, c->conf, c->profile);
    f->cursor = cs == 3 || cs == 4 ? PREFS_CURSOR_UNDERLINE : cs >= 5 ? PREFS_CURSOR_BAR
              : PREFS_CURSOR_BLOCK;
    f->blink = c->w.cursor_blink != 0;
    f->bell = c->w.bell == 0 ? PREFS_BELL_NONE : c->w.bell == 2 ? PREFS_BELL_VISUAL : PREFS_BELL_BEEP;
    f->bold = c->w.bold_bright != 0;
    f->meta_alt = c->w.meta_alt != 0;
    f->copy_sel = c->w.copy_on_select != 0;
    f->wheel = c->w.wheel_scroll != 0;
    f->reflow = c->w.reflow != 0;
    f->music = c->w.music != 0;
    f->scrollbar = c->sbar_on != 0;
    f->win_border = c->border_on != 0;
    f->win_title = c->title_on != 0;
    f->completion = c->kingcon ? PREFS_COMPLETE_KINGCON : PREFS_COMPLETE_UNIX;
    f->backspace_bs = c->w.backspace_bs != 0;
    f->amiga_keys = c->w.amiga_keys != 0;
    f->dither = c->w.dither != 0;
    f->copper = c->w.copper;
    f->copper_pens = c->w.copper_pens;
    f->outline_aa = c->w.outline_aa != 0;
    f->blend_dest = c->w.blend_dest != 0;
    f->pad_extend = c->w.pad_extend != 0;
    f->scroll_pages = c->w.scroll_pages != 0;
    f->split_restore = c->split_restore;
    f->rip = rip_mode_of(c);
    f->clipboard = c->w.clip_access == 0 ? PREFS_CLIP_OFF
                 : (c->w.clip_access & VT_CLIP_READ) ? PREFS_CLIP_READ_WRITE : PREFS_CLIP_WRITE;
    copy_str(f->linkopen, c->link_open, sizeof(f->linkopen));
    copy_str(f->term, c->term, sizeof(f->term));
    copy_str(f->colors, c->colors, sizeof(f->colors));
    k = 0;
    if (c->kc_style & LE_KC_WINDOW) f->kcmode[k++] = 'W';
    if (c->kc_style & LE_KC_LIST) f->kcmode[k++] = 'L';
    if (c->kc_style & LE_KC_CYCLE) f->kcmode[k++] = 'B';
    if (c->kc_style & LE_KC_COMMON) f->kcmode[k++] = 'C';
    if (c->kc_style & LE_KC_SILENT) f->kcmode[k++] = 'S';
    f->kcmode[k] = 0;
    f->kcinfo = c->kc_info != 0;
    f->kccache = c->kc_cache != 0;
    {
        /* the scrollback, as the profile's "scrollback = n" (0: none) */
        char n[12];
        int m = 0, v = sb_size(c);
        k = 0;
        do
            n[m++] = (char)('0' + v % 10);
        while ((v /= 10) != 0);
        while (m)
            f->sb[k++] = n[--m];
        f->sb[k] = 0;
    }
    window_style_fields(c, f);
}

/* The window's look over f: its font and colours, as the profile holds
 * them (apply_profile reads them back). */
static void window_style_fields(con *c, prefs_fields *f)
{
    int i, k;
    if (c->w.fontname[0]) {
        /* "NAME SIZE", as apply_profile reads it */
        char n[12];
        int m = 0, sz = c->w.fontsize;
        copy_str(f->font, c->w.fontname, sizeof(f->font) - 8);
        do
            n[m++] = (char)('0' + sz % 10);
        while ((sz /= 10) != 0);
        k = (int)strlen(f->font);
        f->font[k++] = ' ';
        while (m)
            f->font[k++] = n[--m];
        f->font[k] = 0;
    }
    rgb_hex(c->w.fg_rgb, f->fg);
    rgb_hex(c->w.bg_rgb, f->bg);
    rgb_hex(c->w.cursor_rgb, f->curcol);
    rgb_hex(c->w.sel_fg_rgb, f->selfg);
    rgb_hex(c->w.sel_bg_rgb, f->selbg);
    for (i = 0; i < 16; i++)
        rgb_hex((c->w.pal16[i] & 0x01000000UL) ? (c->w.pal16[i] & 0xFFFFFFUL) : VR_KEEP, f->pal[i]);
}

/* The file buffer of a save or a theme and the staged table: they live
 * while the worker has them, not for the rest of the window (16 KB and
 * 18 KB; research/2026-10-04_window-memory.md). */
static void comp_data_done(con *c)
{
    if (c->comp->data) {
        FreeVec(c->comp->data);
        c->comp->data = 0;
    }
    if (c->save_work) {
        FreeVec(c->save_work);
        c->save_work = 0;
    }
}

/* Settings > Save settings to profile: the file staged here (prefs_core,
 * as UP-Term Prefs does it), written by the worker (DOS) into ENV: and
 * ENVARC:; the window's table follows once both are in place. style: the
 * look alone (style_save_run) -- font and colours, every other key of the
 * file as it is. */
static void profile_save(con *c, int style)
{
    prefs_fields f;
    long len;
    if (c->comp_busy || !ensure_worker(c, WORK_COMP) || !c->conf)
        return;
    if (!c->comp->data && !(c->comp->data = (char *)AllocVec(UC_MAX_FILE + 1, MEMF_ANY)))
        return;
    if (!c->save_work && !(c->save_work = (upconf *)AllocVec(sizeof(upconf), MEMF_ANY))) {
        comp_data_done(c);
        return;
    }
    if (style) {
        prefs_from_conf(&f, c->conf, c->profile);
        window_style_fields(c, &f);
    } else
        window_fields(c, &f);
    len = prefs_validate(&f) ? -1
        : style ? prefs_stage_style(c->save_work, c->conf, c->profile, &f, c->comp->data, UC_MAX_FILE + 1)
        : prefs_stage(c->save_work, c->conf, c->profile, &f, c->comp->data, UC_MAX_FILE + 1);
    if (len < 0) {
        comp_data_done(c);
        DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* no room for it, or the file was not read whole */
        return;
    }
    c->comp->data_len = len;
    c->comp->mode = CONFIG_SAVE;
    c->comp->hlcat = f.hlcat;
    c->comp->kingcon = 0;
    if (comp_start(c, c->comp))
        c->comp_busy = 1;
    else
        comp_data_done(c);
}

/* STYLE-SAVED-DEFAULT: a Theme, Font or Background chosen in the window's
 * menu (or its keys: the request port) is the profile's too, so the next
 * window opens in it. A typed /bg, /font or /theme stays this window's.
 * WAIT: the menu's change is out (a requester, the worker); DUE: it is on
 * the window, the save starts when the worker is free. */
enum { STYLE_SAVE_NONE, STYLE_SAVE_WAIT, STYLE_SAVE_DUE };

/* The menu's request went out (the worker took it): its answer decides. */
static void style_save_wait(con *c, int was_busy)
{
    c->style_save = !was_busy && c->comp_busy ? STYLE_SAVE_WAIT : STYLE_SAVE_NONE;
}

/* The change the menu asked for came (ok), or was cancelled or refused. */
static void style_save_got(con *c, int ok)
{
    if (c->style_save == STYLE_SAVE_WAIT)
        c->style_save = ok ? STYLE_SAVE_DUE : STYLE_SAVE_NONE;
}

static void style_save_run(con *c)
{
    if (c->style_save == STYLE_SAVE_DUE && !c->comp_busy) {
        c->style_save = STYLE_SAVE_NONE;
        profile_save(c, 1);
    }
}

/* A theme request for the worker (DOS): COMPLETE_THEME -- name a theme's
 * name or path, "" the requester; the file read, its colours put on the
 * window in finish_completion -- or COMPLETE_THEMES, /theme's list. Both
 * look in the drawer prefs_dos_theme_drawer picks from the window's theme
 * and the handler's own file (W30). 1 when it went out. */
static int theme_req(con *c, int mode, const char *name)
{
    struct complete_req *q;
    if (c->comp_busy || !ensure_worker(c, WORK_COMP) || !c->w.win)
        return 0;
    q = c->comp;
    if (mode == COMPLETE_THEME && !q->data && !(q->data = (char *)AllocVec(UC_MAX_FILE + 1, MEMF_ANY)))
        return 0;
    copy_str(q->word, name, COMPLETE_MAX); /* a name: that theme, no requester */
    /* extra: the window's theme file, then the file DOS loaded us from
     * (L:vtcon-handler, the rig's VTC:vtcon-handler): the worker takes
     * its drawer (complete.h) */
    copy_str(q->extra, c->theme_file ? c->theme_file : "", COMPLETE_MAX);
    q->extra_len = (long)strlen(q->extra) + 1;
    q->extra[q->extra_len] = 0;
    if (c->node && c->node->dn_Handler) {
        const UBYTE *b = (const UBYTE *)BADDR(c->node->dn_Handler);
        if (b[0] < COMPLETE_MAX) {
            CopyMem((APTR)(b + 1), q->extra + q->extra_len, b[0]);
            q->extra[q->extra_len + b[0]] = 0;
        }
    }
    q->extra_len += (long)strlen(q->extra + q->extra_len) + 1;
    q->data_max = UC_MAX_FILE + 1;
    q->mode = mode;
    q->kingcon = 0;
    q->screen = c->w.win->WScreen;
    if (comp_start(c, q)) {
        c->comp_busy = 1;
        return 1;
    }
    comp_data_done(c);
    return 0;
}

/* Settings > Theme..., /theme NAME */
static void theme_ask(con *c, const char *name)
{
    theme_req(c, COMPLETE_THEME, name);
}

/* The window has the theme read from path: the next requester and list
 * start in its drawer, the list marks it. */
static void theme_keep(con *c, const char *path)
{
    if (!c->theme_file && !(c->theme_file = (char *)AllocVec(COMPLETE_MAX, MEMF_ANY)))
        return;
    copy_str(c->theme_file, path, COMPLETE_MAX);
}

/* The theme's colours on the window, live: one profile section, read as
 * a profile's are (apply_colours); what it does not set goes back to the
 * built-in look. 1 when the text was a theme. */
static int theme_apply(con *c, const char *text, long len)
{
    upconf *t = (upconf *)AllocVec(sizeof(upconf), MEMF_ANY | MEMF_CLEAR);
    const char *names[UC_MAX_PROFILES + 1];
    int ok = 0;
    if (t) {
        upconf_parse(t, text, len);
        if (upconf_profiles(t, names) > 0 && upconf_has(t, names[0], "fg")) {
            apply_colours(c, t, names[0], 1);
            vtwin_apply_settings(&c->w);
            ok = 1;
        }
        FreeVec(t);
    }
    if (!ok)
        DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* not a theme file */
    return ok;
}

/* ---- /theme's list (W30) ------------------------------------------------------ */

static long output(con *c, const vt_u8 *b, long n);

/* The reader's empty line, held while the list was up: a shell shows its
 * prompt where the list was. */
static void theme_line_release(con *c)
{
    if (c->line_held) {
        c->line_held = 0;
        in_append(c, (const vt_u8 *)"\n", 1);
    }
}

/* Entry i's file read for its colours -- unless a read is out (the answer
 * asks again for the entry chosen by then), or i was the last read. */
static void theme_menu_read(con *c, int i)
{
    struct theme_menu *tm = c->tm;
    if (tm->asked >= 0 || i == tm->last || i == tm->shown)
        return;
    if (theme_req(c, COMPLETE_THEME, le_menu_name(&tm->m, i)))
        tm->asked = i;
}

/* The window's own colours back, if an entry's are on it. */
static void theme_menu_restore(con *c)
{
    struct theme_menu *tm = c->tm;
    int i;
    if (tm->shown < 0 || !c->w.t)
        return;
    c->w.fg_rgb = tm->fg;
    c->w.bg_rgb = tm->bg;
    c->w.cursor_rgb = tm->cur;
    c->w.sel_fg_rgb = tm->sfg;
    c->w.sel_bg_rgb = tm->sbg;
    for (i = 0; i < 16; i++)
        c->w.pal16[i] = tm->pal[i];
    vtwin_apply_settings(&c->w);
    tm->shown = -1;
}

/* The list is closed. Taken: the chosen theme is read now if it is not on
 * the window yet (a preview still waiting for the rest is not waited for),
 * and stays -- the window's theme from now on. Cancelled: the window's own
 * colours come back at once, a read still out is dropped when it comes. */
static void theme_menu_settle(con *c)
{
    struct theme_menu *tm = c->tm;
    int sel = tm->m.sel;
    if (tm->end == LE_MENU_TAKE)
        theme_menu_read(c, sel); /* not on the window yet */
    else
        theme_menu_restore(c);
    if (tm->asked >= 0)
        return; /* finish_completion comes back here */
    if (tm->end == LE_MENU_TAKE && tm->shown == sel) {
        theme_keep(c, tm->shown_path);
    } else {
        if (tm->end == LE_MENU_TAKE)
            DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* that file is no theme */
        theme_menu_restore(c);
    }
    FreeVec(tm);
    c->tm = 0;
}

/* The worker's listing of the themes drawer: the list under the line, on
 * the window's theme (marked) or the first. */
static void theme_menu_open(con *c, struct complete_req *q)
{
    struct theme_menu *tm;
    char *names;
    int i;
    if (!c->w.t || c->raw || c->edits != c->comp_edits) {
        theme_line_release(c); /* gone, or typed on meanwhile: no list */
        return;
    }
    if (!q->matches) {
        static const char none[] = "theme: no themes in ", nodir[] =
            "theme: no themes drawer (the kit installs them in " PREFS_THEMES_DIR ")";
        if (q->add[0]) {
            output(c, (const vt_u8 *)none, (long)sizeof(none) - 1);
            output(c, (const vt_u8 *)q->add, (long)strlen(q->add));
        } else
            output(c, (const vt_u8 *)nodir, (long)sizeof(nodir) - 1);
        output(c, (const vt_u8 *)"\r\n", 2);
        theme_line_release(c);
        return;
    }
    tm = (struct theme_menu *)AllocVec(sizeof(*tm) + q->names_len + 1, MEMF_ANY | MEMF_CLEAR);
    if (!tm) {
        DisplayBeep(c->w.win ? c->w.win->WScreen : 0);
        theme_line_release(c);
        return;
    }
    names = (char *)(tm + 1);
    CopyMem(q->names, names, q->names_len);
    tm->fg = c->w.fg_rgb;
    tm->bg = c->w.bg_rgb;
    tm->cur = c->w.cursor_rgb;
    tm->sfg = c->w.sel_fg_rgb;
    tm->sbg = c->w.sel_bg_rgb;
    for (i = 0; i < 16; i++)
        tm->pal[i] = c->w.pal16[i];
    tm->asked = tm->last = tm->shown = -1;
    c->tm = tm;
    i = prefs_theme_index(names, q->matches, c->theme_file);
    le_menu_open(&c->le, &tm->m, names, q->matches, i, i);
}

/* A key while the list is up: move (the rows that changed drawn, the
 * entry's colours on the window once the bar rests), take, or cancel. */
static void theme_menu_key(con *c, const vt_u8 *b, int n, long key, int mods)
{
    struct theme_menu *tm = c->tm;
    int r = le_menu_key(&tm->m, key ? key : (n ? (long)b[0] : 0), mods, b, n);
    if (r == LE_MENU_MOVED) {
        le_menu_draw(&c->le, &tm->m);
        if (c->w.frame_open)
            vtwin_clock(&c->w); /* the rest is counted on the frame clock (theme_menu_wait) */
        else
            theme_menu_read(c, tm->m.sel); /* no clock to wait on: at once */
    } else if (r == LE_MENU_TAKE || r == LE_MENU_CANCEL) {
        tm->end = r;
        le_menu_close(&c->le, &tm->m);
        theme_line_release(c);
        theme_menu_settle(c);
    }
}

/* The frame clock waited us: once the bar has rested, the chosen entry's
 * colours go on the window -- one full repaint where the bar stops, not
 * one for every theme it passed. */
static void theme_menu_wait(con *c, ULONG us)
{
    struct theme_menu *tm = c->tm;
    if (!tm || !tm->m.open)
        return;
    if (le_menu_rested(&tm->m, (long)us))
        theme_menu_read(c, tm->m.sel);
    else if (tm->m.rest_us > 0)
        vtwin_clock(&c->w); /* still counting: the clock keeps running */
}

/* The font apply_profile left in c->w.fontname goes on the window, live (vtwin_set_font re-measures the cell and the grid
 * follows); oldname/oldsize are the font the window has. Unchanged or not there (DisplayBeep): the old one stays. */
static void font_live(con *c, const char *oldname, WORD oldsize)
{
    int how = upconf_font_change(oldname, oldsize, c->w.fontname, c->w.fontsize, c->font_spec);
    if (how) {
        char want[40];
        WORD wsize = c->w.fontsize;
        copy_str(want, how == 2 ? "" : c->w.fontname, sizeof(want)); /* 2: no layer names a font: the built-in one */
        if (how == 2)
            wsize = 0;
        copy_str(c->w.fontname, oldname, sizeof(c->w.fontname));
        c->w.fontsize = oldsize;
        if (!vtwin_set_font(&c->w, want, wsize))
            DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* the profile's or theme's font is not there */
        else
            slot_font_share(c);
    } else {
        copy_str(c->w.fontname, oldname, sizeof(c->w.fontname));
        c->w.fontsize = oldsize;
    }
}

/* A new Patina theme text is in c->theme_text: its Shell Font (else the profile's) on the window, live. Not when the spec's
 * FONT or a slash /font owns the font. */
static void theme_font_live(con *c)
{
    char oldname[40];
    WORD oldsize = c->w.fontsize;
    upconf *t;
    if (c->font_spec || !c->w.t)
        return;
    copy_str(oldname, c->w.fontname, sizeof(oldname));
    c->w.fontname[0] = 0;
    t = theme_table(c);
    apply_profile_font(c, upconf_window_profile(c->conf, c->profile), t);
    if (t)
        FreeVec(t);
    font_live(c, oldname, oldsize);
}

/* Settings > Profile: the window takes the file's k-th profile, live --
 * the built-in look first, then the profile, as a window opening with it
 * gets (what the window's own spec set, its colours, still wins); its font
 * when it names one. */
static void profile_switch(con *c, int k)
{
    const char *names[UC_MAX_PROFILES + 1];
    char oldname[40];
    WORD oldsize = c->w.fontsize;
    int sb_was;
    if (!c->conf || k >= upconf_profiles(c->conf, names) || !c->w.t)
        return;
    copy_str(c->profile, names[k], sizeof(c->profile));
    copy_str(oldname, c->w.fontname, sizeof(oldname));
    sel_close(c);
    kc_cyc_end(c);
    sb_was = sb_size(c);
    vtwin_profile_defaults(&c->w);
    c->w.fg_rgb = c->spec_fg;
    c->w.bg_rgb = c->spec_bg;
    c->w.fontname[0] = 0; /* apply_profile sets it only when empty */
    c->sbar_on = 1;
    c->border_on = !(c->wflags & WFLG_BORDERLESS); /* no window-border key: the window keeps what it has */
    c->title_on = !c->border_on && (c->wflags & WFLG_CLOSEGADGET); /* likewise its title bar */
    apply_profile(c);
    if (!c->is_tab)
        c->border_want |= BORDER_TRY; /* the profile's border, live: screen_pending reopens only on a change */
    if (!c->is_tab)
        sbar_apply(c); /* the profile's scroll bar, live (a tab's window is its host's) */
    font_live(c, oldname, oldsize);
    if (sb_size(c) != sb_was)
        vtwin_set_scrollback(&c->w, sb_size(c)); /* the profile's scrollback, live too */
    vtwin_apply_settings(&c->w);
}

/* The watcher's new table: the window takes it, and when its own
 * profile's section changed puts it on live (profile_switch); the menus
 * follow either way (a profile may have come or gone). */
static void watch_take(con *c)
{
    struct watch_msg *m;
    while (c->watch_port && (m = (struct watch_msg *)GetMsg(c->watch_port)) != 0) {
        int changed = !upconf_profile_equal(c->conf, m->conf, c->profile);
        FreeVec(c->conf); /* the new table is the window's now: no copy, no second table */
        c->conf = m->conf;
        m->conf = 0;
        c->nerd_ttf = m->nerd_ttf;
        if (c->w.t && c->w.win) {
            if (changed) {
                const char *names[UC_MAX_PROFILES + 1];
                int n = upconf_profiles(c->conf, names), k;
                for (k = 0; k < n && !str_ieq(names[k], c->profile); k++)
                    ;
                if (k < n)
                    profile_switch(c, k);
            }
            menu_remove(c, c->w.win);
            menu_add(c, c->w.win);
        }
        switch (upconf_theme_report(m->theme_changed, m->theme)) {
        case 1:
            if (c->w.t && c->w.win)
                theme_apply(c, m->theme, m->theme_len);
            if (c->theme_text)
                FreeVec(c->theme_text);
            c->theme_text = m->theme; /* kept: a profile switch or a later tab-profile reload stays in the theme */
            c->theme_len = m->theme_len;
            m->theme = 0;
            theme_font_live(c);
            break;
        case 2: /* the file is gone: no theme, the window shows its profile's colours and font (a profile switch to its own profile) */
            if (c->theme_text) {
                const char *names[UC_MAX_PROFILES + 1];
                int n, k;
                FreeVec(c->theme_text);
                c->theme_text = 0;
                c->theme_len = 0;
                n = c->conf ? upconf_profiles(c->conf, names) : 0;
                for (k = 0; k < n && !str_ieq(names[k], c->profile); k++)
                    ;
                if (k < n)
                    profile_switch(c, k);
                else
                    theme_font_live(c);
            }
            break;
        }
        c->watch_held = 0;
        PutMsg(&c->watch_task->pr_MsgPort, &m->msg); /* back: the next change */
    }
}

/* A Settings (or Complete) checkmark picked: the window's setting, live.
 * on is the item's checkmark after the pick. 1 when it was one. */
static int menu_setting(con *c, LONG id, int on)
{
    int restyle = 0, bit = 0;
    switch (id) {
    case MENU_SET_BLOCK: c->w.cursor_style = 2; restyle = 1; break; /* steady: Blinking blinks it */
    case MENU_SET_UNDERLINE: c->w.cursor_style = 4; restyle = 1; break;
    case MENU_SET_BAR: c->w.cursor_style = 6; restyle = 1; break;
    case MENU_SET_BLINK: c->w.cursor_blink = on; restyle = 1; break;
    case MENU_SET_BELL_NONE: c->w.bell = 0; break;
    case MENU_SET_BELL_BEEP: c->w.bell = 1; break;
    case MENU_SET_BELL_VISUAL: c->w.bell = 2; break;
    case MENU_SET_BOLD: c->w.bold_bright = on; restyle = 1; break;
    case MENU_SET_META_AMIGA: c->w.meta_alt = 0; break;
    case MENU_SET_META_ALT: c->w.meta_alt = 1; break;
    case MENU_SET_COPY: c->w.copy_on_select = on; break;
    case MENU_SET_WHEEL: c->w.wheel_scroll = on; break;
    case MENU_SET_REFLOW: c->w.reflow = on; restyle = 1; break;
    case MENU_SET_SCROLLBAR:
        c->sbar_on = on;
        tab_command(c, MENU_SET_SCROLLBAR); /* the window's: its owner shows or hides it */
        break;
    case MENU_SET_BORDER:
    case MENU_SET_TITLEBAR:
        if (id == MENU_SET_BORDER)
            c->border_on = on;
        else
            c->title_on = on;
        c->border_want |= BORDER_TRY; /* after the IDCMP loop has replied its messages (the window goes) */
        break;
    case MENU_SET_BS_DEL: c->w.backspace_bs = 0; restyle = 1; break;
    case MENU_SET_BS_BS: c->w.backspace_bs = 1; restyle = 1; break;
    case MENU_SET_AMIGA_KEYS: c->w.amiga_keys = on; restyle = 1; break;
    case MENU_SET_DITHER: c->w.dither = on; restyle = 1; break;
    case MENU_SET_OUTLINE_AA: c->w.outline_aa = on; restyle = 1; break;
    case MENU_SET_PAD_BG: c->w.pad_extend = 0; restyle = 1; break;
    case MENU_SET_PAD_EXTEND: c->w.pad_extend = 1; restyle = 1; break;
    case MENU_SET_SCROLL_LINES: c->w.scroll_pages = 0; break;
    case MENU_SET_SCROLL_PAGES: c->w.scroll_pages = 1; break;
    case MENU_SET_CLIP_WRITE: c->w.clip_access = VT_CLIP_WRITE; restyle = 1; break;
    case MENU_SET_CLIP_READ_WRITE: c->w.clip_access = VT_CLIP_WRITE | VT_CLIP_READ; restyle = 1; break;
    case MENU_SET_CLIP_OFF: c->w.clip_access = 0; restyle = 1; break;
    case MENU_SET_SPLIT_OFF:
        c->split_restore = PREFS_SPLIT_OFF;
        splits_write(c, 0, 0); /* off: no saved split waits for the next window */
        break;
    case MENU_SET_RIP_OFF: rip_apply(c, PREFS_RIP_OFF); break;
    case MENU_SET_RIP_ON: rip_apply(c, PREFS_RIP_ON); break;
    case MENU_SET_RIP_AUTO: rip_apply(c, PREFS_RIP_AUTO); break;
    case MENU_SET_SPLIT_LAYOUT: c->split_restore = PREFS_SPLIT_LAYOUT; break;
    case MENU_SET_SPLIT_PROGRAMS: c->split_restore = PREFS_SPLIT_PROGRAMS; break;
    case MENU_SET_UNIX:
    case MENU_SET_KINGCON:
        sel_close(c);
        kc_cyc_end(c);
        c->tabs = 0;
        c->menu_n = 0;
        c->kingcon = id == MENU_SET_KINGCON;
        break;
    case MENU_SET_KC_W: bit = LE_KC_WINDOW; break;
    case MENU_SET_KC_L: bit = LE_KC_LIST; break;
    case MENU_SET_KC_B: bit = LE_KC_CYCLE; break;
    case MENU_SET_KC_C: bit = LE_KC_COMMON; break;
    case MENU_SET_KC_S: bit = LE_KC_SILENT; break;
    case MENU_KC_CACHE: c->kc_cache = on; break;
    case MENU_KC_INFO: c->kc_info = on; break;
    case MENU_SET_SB_NONE: case MENU_SET_SB_500: case MENU_SET_SB_1000: case MENU_SET_SB_2000:
    case MENU_SET_SB_5000:
        {
            static const int lines[] = { 0, 500, 1000, 2000, 5000 };
            if (!vtwin_set_scrollback(&c->w, lines[id - MENU_SET_SB_NONE]))
                DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* no memory for it */
            restyle = 1;
        }
        break;
    default: return 0;
    }
    if (bit) {
        /* KingCON's rules: W and L/B exclude each other; no style at all is W */
        kc_cyc_end(c);
        if (on)
            c->kc_style |= bit;
        else
            c->kc_style &= ~bit;
        if (on && bit == LE_KC_WINDOW)
            c->kc_style &= ~(LE_KC_LIST | LE_KC_CYCLE);
        if (on && (bit == LE_KC_LIST || bit == LE_KC_CYCLE))
            c->kc_style &= ~LE_KC_WINDOW;
        if (!(c->kc_style & (LE_KC_WINDOW | LE_KC_LIST | LE_KC_CYCLE | LE_KC_COMMON)))
            c->kc_style |= LE_KC_WINDOW;
    }
    if (restyle)
        vtwin_apply_settings(&c->w); /* the cursor and colours drawn anew */
    return 1;
}

/* Edit > Clear screen: in the Shell's line, as Ctrl-L does there (the
 * prompt and the line drawn again at the top); for a program, the screen
 * cleared and the cursor home. */
static void clear_screen(con *c)
{
    static const vt_u8 ff = 0x0C;
    static const vt_u8 home_clear[] = "\033[H\033[2J";
    if (!c->raw && !tty_active(c)) {
        cooked_key(c, &ff, 1, 0, 0);
        return;
    }
    vtwin_write(&c->w, home_clear, sizeof(home_clear) - 1);
}

/* UP-Term > About: the build, in a requester on the window's screen */
static void about(con *c)
{
    struct EasyStruct es;
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)"About UP-Term";
    es.es_TextFormat = (UBYTE *)"UP-Term\n\nA terminal for AmigaOS 3: xterm, Amiga and PC-ANSI,\n"
                                "tabs, profiles, outline fonts, slash commands.\n\nBuild %s\n"
                                "Type /help in a window for the commands.\n\n"
                                "Colour emoji: Twemoji by Twitter and contributors, CC-BY 4.0.";
    es.es_GadgetFormat = (UBYTE *)"OK";
    if (c->w.win)
        EasyRequest(c->w.win, &es, 0, (ULONG)STR(VTCON_BUILD));
}

/* Help > Slash commands while a program has the screen: no text into it,
 * a requester instead (about()'s pattern) */
static void help_slash_ask(con *c)
{
    struct EasyStruct es;
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)"Slash commands";
    es.es_TextFormat = (UBYTE *)"Slash commands work at a shell prompt.\n"
                                "Leave the program, then type /help\n"
                                "or pick this item again.";
    es.es_GadgetFormat = (UBYTE *)"OK";
    if (c->w.win)
        EasyRequest(c->w.win, &es, 0);
}

/* One menu item's action by its id, from a pick or a typed /command
 * (handler/slash.c names the same ids). 0: not an item; 1: done; 2: done,
 * a checkmark may have moved (the caller builds the strip again); 3: done,
 * and the strip or the window may be gone. */
static int menu_run(con *c, LONG id, int on)
{
    switch (id) {
    case MENU_COPY: vtwin_copy(&c->w); return 1;
    case MENU_PASTE: vtwin_paste(&c->w); service_reads(c); return 1;
    case MENU_FIND: find_open(c); return 1;
    case MENU_PREFS:
        prefs_launch(c->w.copper && vr_copper_why(&c->w.r) ? ca_why_text(vr_copper_why(&c->w.r)) : 0);
        return 1;
    case MENU_CLOSE: close_gadget(c); return 3; /* as the close gadget */
    case MENU_TAB_NEW: case MENU_TAB_NEXT: case MENU_TAB_PREV: case MENU_TAB_CLOSE: case MENU_DEMO: case MENU_CLAUDE: case MENU_PI: case MENU_AGENT: case MENU_SET_AGENT_CLAUDE: case MENU_SET_AGENT_PI: case MENU_TUTORIAL:
    case MENU_SPLIT_RIGHT: case MENU_SPLIT_DOWN: case MENU_PANE_CLOSE: case MENU_PANE_CLOSE_OTHER: case MENU_PANE_PREV: case MENU_PANE_NEXT: case MENU_PANE_FOCUS: case MENU_PANE_ZOOM:
        tab_command(c, (int)id);
        return 3;
    case MENU_TAB_GOTO0 + 1: case MENU_TAB_GOTO0 + 2: case MENU_TAB_GOTO0 + 3: case MENU_TAB_GOTO0 + 4:
    case MENU_TAB_GOTO0 + 5: case MENU_TAB_GOTO0 + 6: case MENU_TAB_GOTO0 + 7: case MENU_TAB_GOTO0 + 8:
    case MENU_TAB_GOTO0 + 9: /* the keymap's tab:goto N (not a menu item) */
        tab_command(c, (int)id);
        return 3;
    case MENU_KC_FILE: kc_menu(c, COMPLETE_FILES); return 1;
    case MENU_KC_COMMAND: kc_menu(c, COMPLETE_COMMANDS); return 1;
    case MENU_KC_DEVICE: kc_menu(c, COMPLETE_DEVICES); return 1;
    case MENU_KC_RESET: complete_cache_reset(); return 1;
    case MENU_KC_PURGE: complete_cache_purge(); return 1;
    case MENU_SET_FONT: { int b = c->comp_busy; font_ask(c); style_save_wait(c, b); return 1; }
    case MENU_SET_THEME: { int b = c->comp_busy; theme_ask(c, ""); style_save_wait(c, b); return 1; }
    case MENU_SET_SAVE: profile_save(c, 0); return 1;
    case MENU_ABOUT: about(c); return 1;
    case MENU_SCREEN_WB: case MENU_SCREEN_OWN: case MENU_SCREEN_FULL:
        /* after the IDCMP loop has replied its messages (the window goes) */
        screenreq_ask(&c->screen_want, (int)(id - MENU_SCREEN_WB));
        return 3;
    case MENU_SELECT_ALL: vtwin_select_all(&c->w); return 1;
    case MENU_FIND_NEXT:
        if (!vtwin_find(&c->w, 0))
            DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* no more, or no query yet */
        return 1;
    case MENU_CLEAR_SCREEN: clear_screen(c); return 1;
    case MENU_CLEAR_SB: vtwin_clear_scrollback(&c->w); return 1;
    case MENU_RESET: vtwin_reset(&c->w); return 1;
    case MENU_FONT_BIGGER: case MENU_FONT_SMALLER:
        if (!vtwin_font_step(&c->w, id == MENU_FONT_BIGGER ? 1 : -1))
            DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* no designed size that way */
        else
            slot_font_share(c);
        return 1;
    case MENU_SIZE_80X24: case MENU_SIZE_132X43:
        if (vtwin_set_size(&c->w, id == MENU_SIZE_80X24 ? 80 : 132, id == MENU_SIZE_80X24 ? 24 : 43) <= 0)
            DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* the screen is too small (or no font size gives it) */
        return 1;
    default:
        break;
    }
    if (id >= MENU_SET_PROFILE0 && id < MENU_SET_PROFILE0 + UC_MAX_PROFILES) {
        profile_switch(c, (int)(id - MENU_SET_PROFILE0));
        return 2;
    }
    {
        /* Terminal type and Colour mode: the command each stands for */
        char line[40], ans[160];
        if (id == MENU_HELP_SLASH) {
            char *text;
            if (slash_menu_help_where(c->raw, tty_active(c)) == SLASH_HELP_REQUESTER) {
                help_slash_ask(c);
                return 1;
            }
            /* the typed /help, through slash_run, its answer on the window:
             * off the prompt's line, a partly typed line dropped (as Ctrl-C
             * would), and an empty line for the reader's fresh prompt */
            text = (char *)AllocVec(4096, MEMF_ANY);
            if (text && slash_menu_line(id, line, sizeof(line)) &&
                slash_run(c, line, (int)strlen(line), text, 4096, 1)) {
                output(c, (const vt_u8 *)"\r\n", 2);
                le_reset(&c->le);
                answer_print(c, text);
                if (!c->line_held)
                    in_append(c, (const vt_u8 *)"\n", 1);
                c->checked[0] = 0;
                c->gdir_ok = 0;
            }
            if (text)
                FreeVec(text);
            return 1;
        }
        if (slash_menu_line(id, line, sizeof(line))) {
            slash_run(c, line, (int)strlen(line), ans, sizeof(ans), 0);
            return 2;
        }
    }
    return menu_setting(c, id, on) ? 2 : 0;
}

/* One id, run as a menu pick runs it: menu_run, and the strip built again when a
 * checkmark may have moved (every checkmark from the settings: one pick can move
 * others, KingCON's W clears L and B). Returns menu_run's answer; at 2 and over the
 * old strip is gone. The menu bar and the keymap's keys both come through here. */
static int menu_do(con *c, LONG id, int on)
{
    int r = menu_run(c, id, on);
    if (r == 2 && c->w.win) {
        menu_remove(c, c->w.win);
        menu_add(c, c->w.win);
    }
    return r;
}

static void menu_pick(con *c, UWORD code, UWORD qual)
{
    while (code != MENUNULL && c->menustrip && c->w.win) {
        struct MenuItem *it = ItemAddress(c->menustrip, code);
        LONG id;
        int r;
        if (!it)
            break;
        id = (LONG)GTMENUITEM_USERDATA(it);
        /* Right Amiga Shift D: Intuition picks the D item for it too */
        if (id == MENU_SPLIT_RIGHT && (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)))
            id = MENU_SPLIT_DOWN;
        stat_note(c, STATE_MENU, id, 0);
        r = menu_do(c, id, (it->Flags & CHECKED) != 0);
        if (r >= 2)
            return; /* the old strip, and its NextSelect chain, are gone */
        code = it->NextSelect;
    }
}

static struct Window *tab_register(con *c);
static void tab_unregister(con *c);

/* ---- a screen of its own (P1) ------------------------------------------------ */

/* The screen's pen count for XTGETTCAP colors (UPDemo picks its 16-colour
 * version from it): 2 to the depth, 256 for a deeper (chunky) screen. */
static void pens_tell(con *c)
{
    struct Screen *scr = c->w.win ? c->w.win->WScreen : 0;
    ULONG depth;
    if (!scr || !c->w.t)
        return;
    depth = GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH);
    vt_set_screen_colors(c->w.t, depth >= 8 ? 256 : 1 << depth);
}

/* The pen of the own screen's i-th colour: past 4 planes 17-19 are the
 * pointer's sprite colours (pointer prefs), so the colours past 16 go
 * from 20 (THEME-PENS-VTCON e). */
#define OWN_PEN(i, depth) ((depth) > 4 && (i) > 16 ? (i) + 3 : (i))

/* Intuition's pens for a screen of our own, from the Workbench's: each of
 * its DrawInfo pens with the colour it has there (the unthemed look: no
 * fg/bg set). rgb holds the 16 ANSI colours (0xRRGGBB); with room past them
 * (more than 4 planes) each Workbench colour gets a pen of its own after
 * them, else the nearest ANSI pen (pm_dist). pens: the SA_Pens array
 * (NUMDRIPENS + 1), ~0-ended.
 * The number of colours added past the 16; without a Workbench, a grey look
 * from the ANSI colours. */
static int wb_pens(struct Screen *wb, int depth, ULONG *rgb, UWORD *pens)
{
    static const UWORD grey[] = { 0, 7, 0, 15, 0, 7, 0, 8, 15, 0, 7, 0, (UWORD)~0 };
    struct DrawInfo *di = wb ? GetScreenDrawInfo(wb) : 0;
    UWORD from[NUMDRIPENS];
    int i, j, n = 0, np;
    if (!di) {
        for (i = 0; i < (int)(sizeof(grey) / sizeof(grey[0])); i++)
            pens[i] = grey[i];
        return 0;
    }
    np = di->dri_NumPens < NUMDRIPENS ? di->dri_NumPens : NUMDRIPENS;
    for (i = 0; i < np; i++) {
        ULONG c3[3], col;
        UWORD wp = di->dri_Pens[i];
        for (j = 0; j < i; j++)
            if (from[j] == wp)
                break;
        from[i] = wp;
        if (j < i) {
            pens[i] = pens[j]; /* the same Workbench pen: the same one here */
            continue;
        }
        GetRGB32(wb->ViewPort.ColorMap, wp, 1, c3);
        col = ((c3[0] >> 24) << 16) | ((c3[1] >> 24) << 8) | (c3[2] >> 24);
        if (depth > 4) {
            rgb[16 + n] = col;
            pens[i] = (UWORD)OWN_PEN(16 + n, depth);
            n++;
        } else {
            /* 16 pens, all ANSI: the one that looks nearest */
            pm_target t;
            long best = -1, d;
            int k;
            pm_aim(col, &t);
            for (k = 0; k < 16; k++)
                if ((d = pm_dist(&t, rgb[k])) < best || best < 0) {
                    best = d;
                    pens[i] = (UWORD)k;
                }
        }
    }
    pens[np] = (UWORD)~0; /* the pens this Intuition knows; it fills the rest */
    FreeScreenDrawInfo(wb, di);
    return n;
}

/* A themed own screen (fg and bg set): its palette from the theme
 * (own_pens.h: background, foreground, the ANSI colours, merged to what
 * the depth holds, pens 0-3 ordered by pen-order) and the frames in the
 * theme's colours (owner 2026-12-02, over the 2026-10-03 Workbench-colours
 * rule, on the own screen only). The number of colours in rgb. */
static int theme_pens(con *c, int depth, const ULONG *ansi, ULONG *rgb, UWORD *pens)
{
    op_roles r;
    int n = op_build(c->w.bg_rgb & 0xFFFFFFUL, c->w.fg_rgb & 0xFFFFFFUL, ansi, c->pen_opts & PEN_ORDER,
                     depth >= 5 ? OP_MAX : 1 << depth, rgb, &r);
    pens[DETAILPEN] = pens[BACKGROUNDPEN] = pens[BARBLOCKPEN] = (UWORD)OWN_PEN(r.bg, depth);
    pens[BLOCKPEN] = pens[TEXTPEN] = pens[FILLTEXTPEN] = pens[BARDETAILPEN] = (UWORD)OWN_PEN(r.fg, depth);
    pens[SHINEPEN] = pens[HIGHLIGHTTEXTPEN] = (UWORD)OWN_PEN(r.shine, depth);
    pens[SHADOWPEN] = pens[BARTRIMPEN] = (UWORD)OWN_PEN(r.shadow, depth);
    pens[FILLPEN] = (UWORD)OWN_PEN(r.fill, depth);
    pens[BARTRIMPEN + 1] = (UWORD)~0; /* Intuition fills the rest */
    return n;
}

/* SA_Colors32 of n colours (0xRRGGBB) at OWN_PEN(0..n-1): one run per
 * stretch of pens in a row, then the end. */
static void own_cols(const ULONG *rgb, int n, int depth, ULONG *cols)
{
    int i, h = 0, k = 0;
    for (i = 0; i < n; i++) {
        ULONG pen = (ULONG)OWN_PEN(i, depth);
        if (!i || pen != (ULONG)OWN_PEN(i - 1, depth) + 1) {
            h = k;
            cols[k++] = pen;
        }
        cols[h] += 1UL << 16;
        cols[k++] = ((rgb[i] >> 16) & 0xFF) * 0x01010101UL;
        cols[k++] = ((rgb[i] >> 8) & 0xFF) * 0x01010101UL;
        cols[k++] = (rgb[i] & 0xFF) * 0x01010101UL;
    }
    cols[k] = 0;
}

/* The screen for OWNSCREEN / FULLSCREEN / PUBSCREEN: the Workbench's mode
 * and size unless SCREENMODE says otherwise, 32 colours on an AGA screen
 * (16 on ECS, 8 planes on a graphics card, 8 colours with
 * eight-color-screen). Themed (fg and bg set): the theme's colours
 * (theme_pens, pen 0 the background) and frames in them; else the 16 ANSI
 * colours and the Workbench's for Intuition's frames and bars (wb_pens).
 * Past 4 planes pens 17-19 stay the pointer's. Public, so programs can
 * open on it: the name given, else "UP-Term", "UP-Term.2" ... Locked for
 * the window as a public screen is (c->locked). */
static struct Screen *own_screen_open(con *c)
{
    ULONG cols[2 + (16 + NUMDRIPENS) * 3 + 1], ansi[16], rgb[16 + NUMDRIPENS];
    UWORD pens[NUMDRIPENS + 1];
    struct TagItem t[20];
    struct Screen *wb, *scr = 0;
    ULONG mode = c->mode_id, err = 0;
    int depth = c->depth, i, n, k, ncol;
    int themed = c->w.fg_rgb != VR_KEEP && c->w.bg_rgb != VR_KEEP;
    char name[32];
    wb = ipd_lock_pub_screen("Workbench"); /* FRONTSCR-PUB-LOCK: guarded, a closed or still private Workbench is 0 */
    if (wb && mode == (ULONG)INVALID_ID)
        mode = GetVPModeID(&wb->ViewPort);
    if (mode == (ULONG)INVALID_ID)
        mode = HIRES_KEY;
    if (!depth) {
        /* the mode's own kind decides: a graphics card's mode (foreign to
         * the chipset) is chunky, 8 bits at least; a native one gets the 4
         * planes the 16 colours need, 5 where the chipset has them (a
         * Workbench on a card asking for a PAL mode got 8 planes before) */
        struct DisplayInfo di;
        struct DimensionInfo dims;
        depth = 4;
        if (GetDisplayInfoData(0, (UBYTE *)&di, sizeof(di), DTAG_DISP, mode) &&
            (di.PropertyFlags & DIPF_IS_FOREIGN))
            depth = 8;
        /* a P96 mode is not marked foreign (rig 2026-10-03: 0x50041303 got
         * 4 planes asked and 24 bits given); its depth says it */
        if (GetDisplayInfoData(0, (UBYTE *)&dims, sizeof(dims), DTAG_DIMS, mode)) {
            if (dims.MaxDepth > 8)
                depth = 8;
            else if (depth == 4 && dims.MaxDepth >= 5)
                depth = 5; /* AGA: the Workbench's own colours past the 16 (wb_pens) */
        }
    }
    if (themed && (c->pen_opts & PEN_EIGHT) && depth <= 5)
        depth = 3; /* eight-color-screen: bg, fg and the 6 nearest, the dither covers the rest */
    else if (depth < 4)
        depth = 4; /* 16 pens: the ANSI colours */
    if (depth > 8)
        depth = 8;
    for (i = 0; i < 16; i++)
        ansi[i] = (c->w.pal16[i] & 0x01000000UL) ? (c->w.pal16[i] & 0xFFFFFFUL) : vt_palette_rgb(0, i);
    if (themed) {
        ncol = theme_pens(c, depth, ansi, rgb, pens);
    } else {
        /* no theme: the frames, title bars and menus in the user's Workbench
         * colours (owner 2026-10-03: "they should use the colors from the
         * users wb settings") */
        for (i = 0; i < 16; i++)
            rgb[i] = ansi[i];
        ncol = 16 + wb_pens(wb, depth, rgb, pens);
    }
    if (wb)
        UnlockPubScreen(0, wb);
    own_cols(rgb, ncol, depth, cols);
    for (k = 1; k <= 9 && !scr; k++) {
        if (c->pubname[0])
            copy_str(name, c->pubname, sizeof(name));
        else
            copy_str(name, "UP-Term", sizeof(name));
        if (k > 1 && !c->pubname[0]) {
            n = (int)strlen(name);
            name[n] = '.';
            name[n + 1] = (char)('0' + k);
            name[n + 2] = 0;
        }
        n = 0;
        t[n].ti_Tag = SA_DisplayID;  t[n++].ti_Data = mode;
        t[n].ti_Tag = SA_Depth;      t[n++].ti_Data = (ULONG)depth;
        t[n].ti_Tag = SA_Width;      t[n++].ti_Data = (ULONG)STDSCREENWIDTH;
        t[n].ti_Tag = SA_Height;     t[n++].ti_Data = (ULONG)STDSCREENHEIGHT;
        t[n].ti_Tag = SA_Overscan;   t[n++].ti_Data = OSCAN_TEXT;
        t[n].ti_Tag = SA_Title;      t[n++].ti_Data = (ULONG)"UP-Term";
        t[n].ti_Tag = SA_PubName;    t[n++].ti_Data = (ULONG)name;
        t[n].ti_Tag = SA_Pens;       t[n++].ti_Data = (ULONG)pens;
        t[n].ti_Tag = SA_Colors32;   t[n++].ti_Data = (ULONG)cols;
        t[n].ti_Tag = SA_SharePens;  t[n++].ti_Data = TRUE;
        t[n].ti_Tag = SA_Interleaved; t[n++].ti_Data = TRUE;
        t[n].ti_Tag = SA_AutoScroll; t[n++].ti_Data = TRUE;
        t[n].ti_Tag = SA_ShowTitle;  t[n++].ti_Data = c->own_screen == 2 ? FALSE : TRUE;
        t[n].ti_Tag = SA_ErrorCode;  t[n++].ti_Data = (ULONG)&err;
        t[n].ti_Tag = TAG_DONE;      t[n].ti_Data = 0;
        err = 0;
        scr = OpenScreenTagList(0, t);
        DBG("own screen mode/depth", mode, depth);
        DBG("own screen scr/err", scr, err);
        if (!scr && (err != OSERR_PUBNOTUNIQUE || c->pubname[0]))
            break; /* not a name clash, or the name was the user's: no other try */
    }
    if (!scr)
        return 0;
    /* the 16 ANSI pens shared, with their colours: ObtainBestPen matches
     * only allocated pens and otherwise takes a free one and sets ITS
     * colour -- the first requests overwrote the palette (rig, PAL hires
     * 4 planes: 9 of the 16 colours moved) */
    for (i = 0; i < ncol; i++)
        ObtainPen(scr->ViewPort.ColorMap, (ULONG)OWN_PEN(i, depth), ((rgb[i] >> 16) & 0xFF) * 0x01010101UL,
                  ((rgb[i] >> 8) & 0xFF) * 0x01010101UL, (rgb[i] & 0xFF) * 0x01010101UL, 0);
    /* the pointer's colours (17-19) kept from any pen request that would set them */
    if (depth > 4)
        for (i = 17; i <= 19; i++)
            ObtainPen(scr->ViewPort.ColorMap, (ULONG)i, 0, 0, 0, PEN_EXCLUSIVE | PEN_NO_SETCOLOR);
    PubScreenStatus(scr, 0); /* public now: programs may open on it */
    copy_str(c->pubname, name, sizeof(c->pubname));
    c->myscreen = scr;
    return scr;
}

/* The screen goes with its last window: private again (no new visitors),
 * then closed -- a visitor still open (another program's window) keeps it
 * a little longer, and then it stays until that program closes. */
static void own_screen_close(con *c)
{
    int tries;
    if (!c->myscreen)
        return;
    PubScreenStatus(c->myscreen, PSNF_PRIVATE);
    for (tries = 0; tries < 10; tries++) {
        if (CloseScreen(c->myscreen)) {
            c->myscreen = 0;
            return;
        }
        WaitTOF(); /* a visitor's window closing */
    }
    /* another program's window is still on it: closed when that goes
     * (own_screen_retry, from the main loop, and before the handler ends) */
    c->screen_closing = c->myscreen;
    c->myscreen = 0;
}

/* A screen whose close was refused: again; 1 while it is still open. */
static int own_screen_retry(con *c)
{
    if (c->screen_closing && CloseScreen(c->screen_closing))
        c->screen_closing = 0;
    return c->screen_closing != 0;
}

/* The screen the window opens on, locked: its own (OWNSCREEN /
 * FULLSCREEN / PUBSCREEN, opened now if need be), the named public screen,
 * the default one. 0 when none can be locked. */
static struct Screen *lock_screen(con *c)
{
    struct Screen *scr = 0;
    DBG("own_screen", c->own_screen, c->myscreen);
    if (c->own_screen && !c->tab_host[0] && !c->foreign && (c->myscreen || own_screen_open(c)))
        scr = ipd_lock_pub_screen(c->pubname); /* ours, locked as any public screen */
    if (!scr && c->wopt.front && !c->screen[0])
        scr = lock_front_screen();
    if (!scr && c->screen[0])
        scr = ipd_lock_pub_screen(c->screen);
    if (!scr)
        scr = ipd_lock_default_pub_screen(); /* 0 while the default screen is closed or opening: no screen, never a Workbench reopen */
    return scr;
}

/* The window on scr: the spec's place and flags, or the whole screen,
 * borderless, for FULLSCREEN on its own screen. */
static struct Window *create_window(con *c, struct Screen *scr)
{
    struct TagItem tags[18];
    struct Window *win;
    int n = 0;
    if (c->myscreen && scr == c->myscreen && c->own_screen == 2) {
        /* FULLSCREEN: the whole screen, no borders, behind everything */
        tags[n].ti_Tag = WA_Left;    tags[n++].ti_Data = 0;
        tags[n].ti_Tag = WA_Top;     tags[n++].ti_Data = 0;
        tags[n].ti_Tag = WA_Width;   tags[n++].ti_Data = scr->Width;
        tags[n].ti_Tag = WA_Height;  tags[n++].ti_Data = scr->Height;
        tags[n].ti_Tag = WA_Flags;   tags[n++].ti_Data = WFLG_BACKDROP | WFLG_BORDERLESS | WFLG_ACTIVATE |
                                                           WFLG_SMART_REFRESH;
        /* no window title (it would draw a title bar over the text): the
         * screen's title bar, shown with the menus, says it */
        tags[n].ti_Tag = WA_ScreenTitle; tags[n++].ti_Data = (ULONG)c->w.title;
        c->w.title_on_screen = 1;
    } else {
        int bx = c->wx, by = c->wy;
        int bw = winspec_size(c->ww, c->wx, scr->Width);
        int bh = winspec_size(c->wh, c->wy, scr->Height);
        int borderless = (c->wflags & WFLG_BORDERLESS) != 0;
        c->w.title_on_screen = 0;
        if (c->wopt.cols || c->wopt.centre) {
            /* CELLS / CENTRE: the box worked out once, here (winspec_box); the
             * window opens at its place and size and never moves after. A
             * borderless window has no borders; others the screen's. */
            int bl = borderless ? 0 : scr->WBorLeft;
            int br = borderless ? 0 : scr->WBorRight;
            int bb = borderless ? 0 : scr->WBorBottom;
            int bt = borderless ? 0 : scr->WBorTop + scr->Font->ta_YSize + 1;
            winspec_box(&c->wopt, c->w.font->tf_XSize, c->w.font->tf_YSize, bl, bt, br, bb,
                        scr->Width, scr->Height, &bx, &by, &bw, &bh);
        }
        if (c->wb_box_on) {
            /* back from a Workbench close (wb_msgs): where the user left it;
             * WA_AutoAdjust fits it to a smaller new Workbench */
            bx = c->wb_box[0];
            by = c->wb_box[1];
            bw = c->wb_box[2];
            bh = c->wb_box[3];
        }
        if (wbpark_flag_window(ScreenNotifyBase != 0, (scr->Flags & SCREENTYPE) == WBENCHSCREEN)) {
            /* IPrefs 3.1 counts windows without this flag and refuses the reset (wbpark.h) */
            tags[n].ti_Tag = WA_WBenchWindow; tags[n++].ti_Data = TRUE;
        }
        tags[n].ti_Tag = WA_Left;    tags[n++].ti_Data = bx;
        tags[n].ti_Tag = WA_Top;     tags[n++].ti_Data = by;
        tags[n].ti_Tag = WA_Width;   tags[n++].ti_Data = bw;
        tags[n].ti_Tag = WA_Height;  tags[n++].ti_Data = bh;
        tags[n].ti_Tag = WA_Flags;   tags[n++].ti_Data = c->wflags;
        tags[n].ti_Tag = WA_Title;   tags[n++].ti_Data = (ULONG)winspec_wa_title(borderless, c->w.title);
    }
    tags[n].ti_Tag = WA_IDCMP;       tags[n++].ti_Data = IDCMP_RAWKEY | IDCMP_NEWSIZE |
        IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
        IDCMP_EXTENDEDMOUSE | IDCMP_ACTIVEWINDOW | IDCMP_INACTIVEWINDOW | IDCMP_MENUPICK;
    tags[n].ti_Tag = WA_PubScreen;   tags[n++].ti_Data = (ULONG)scr;
    tags[n].ti_Tag = WA_MinWidth;    tags[n++].ti_Data = 80;
    tags[n].ti_Tag = WA_MinHeight;   tags[n++].ti_Data = 40;
    tags[n].ti_Tag = WA_MaxWidth;    tags[n++].ti_Data = (ULONG)~0;
    tags[n].ti_Tag = WA_MaxHeight;   tags[n++].ti_Data = (ULONG)~0;
    tags[n].ti_Tag = WA_AutoAdjust;  tags[n++].ti_Data = TRUE;
    /* the 3.x menu look (screen-coloured, not the 1.3 black and white);
     * LayoutMenus asks for it too (menu_add) */
    tags[n].ti_Tag = WA_NewLookMenus; tags[n++].ti_Data = TRUE;
    tags[n].ti_Tag = TAG_DONE;       tags[n].ti_Data = 0;
    DBG("openwindow", scr, c->w.font);
    win = OpenWindowTagList(0, tags);
    DBG("window", win, 0);
    return win;
}

static int open_window(con *c)
{
    struct Screen *scr;
    struct Window *win;

    c->winch_closing = 0; /* read/write retry the open: arm the handler again */
    DBG("lockpub", 0, 0);
    scr = lock_screen(c);
    if (!scr)
        return 0;
    c->locked = scr;
    vtwin_set_screen(&c->w, scr); /* square pixels or tall: the font pair's choice */
    vtwin_open_font(&c->w);
    if (c->tab_host[0] && (win = tab_register(c)) != 0)
        goto have_window; /* a tab: the host's window, its RastPort ours */
    if (c->foreign) {
        /* WINDOW 0xaddr: use it as it is; add the IDCMP we need */
        win = c->foreign;
        c->foreign_idcmp = win->IDCMPFlags;
        if (!ModifyIDCMP(win, c->foreign_idcmp | IDCMP_RAWKEY | IDCMP_NEWSIZE |
                         IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                         IDCMP_MOUSEMOVE | IDCMP_EXTENDEDMOUSE))
            return 0;
        SetFont(win->RPort, c->w.font);
        goto have_window;
    }
    win = create_window(c, scr);
    if (!win)
        return 0;
have_window:
    if (!c->is_tab)
        c->own_win = win; /* ours: its IDCMP is read here (a foreign one's too) */
    if (!vtwin_attach(&c->w, win)) {
        c->w.win = win; /* close_window closes it */
        close_window(c); /* no window without its grid: read/write retry the open */
        return 0;
    }
    DBG("vt_new", c->w.t, 0);
    vt_set_image_decoder(c->w.t, png_decode, png_release);
    vt_set_file_reader(c->w.t, kfile_read, kfile_unlink);
    vt_set_download_sink(c->w.t, dl_save, "local");
    rip_apply(c, rip_mode_of(c));
    pens_tell(c);
    menu_add(c, win);
    sbar_apply(c); /* our own sizable window: the scroll bar in its border */
    le_free(&c->le); /* an AUTO window opening again: the last one's history (reloaded below) */
    le_ahead_clear(&c->ahead);
    le_init(&c->le, c->w.t, le_out, c);
    c->le.utf8 = c->w.pers == VT_XTERM && !c->w.latin1 && !c->w.cp437;
    history_load(c); /* the saved history, read by a worker */
    DBG("vr_init", c->w.r.cols, c->w.r.rows);
    return 1;
}

/* The "vtcon SIGWINCH" input handler (post_sizewindow) out of input.device's chain, and the
 * request that added it closed. Every path that frees a con, or ends its session, runs this
 * first: a node left in the chain points into freed memory and the next input event jumps
 * through it (RIG9-INSTALLER-CRASH). Safe to call twice. */
static void winch_remove(con *c)
{
    c->winch_closing = 1; /* stop naming a window before the node goes */
    if (c->input_io) {
        if (c->winch_added) {
            c->input_io->io_Command = IND_REMHANDLER;
            c->input_io->io_Data = &c->winch_irq;
            DoIO((struct IORequest *)c->input_io);
            c->winch_added = 0;
        }
        CloseDevice((struct IORequest *)c->input_io);
        DeleteIORequest((struct IORequest *)c->input_io);
        c->input_io = 0;
    }
    if (c->input_port) {
        DeleteMsgPort(c->input_port);
        c->input_port = 0;
    }
}

/* What belongs to the window and not to the terminal: the Find prompt,
 * the selection window, menus, the input handler, the ROM console unit.
 * close_window, and a move to another screen, take these down first. */
static void window_parts_close(con *c)
{
    find_close(c); /* the prompt belongs to the window */
    sel_close(c);  /* so does the selection window */
    if (c->tm && c->tm->m.open) {
        /* and /theme's list: cancelled, the reader gets its line */
        c->tm->m.open = 0;
        c->tm->end = LE_MENU_CANCEL;
        theme_line_release(c);
        theme_menu_settle(c);
    }
    sbar_gad_close(&c->sbar); /* and the scroll bar in its border */
    kc_cyc_end(c);
    menu_remove(c, c->w.win);
    winch_remove(c);
    if (c->rom_io) {
        CloseDevice((struct IORequest *)c->rom_io);
        DeleteIORequest((struct IORequest *)c->rom_io);
        c->rom_io = 0;
    }
    if (c->rom_port) {
        DeleteMsgPort(c->rom_port);
        c->rom_port = 0;
    }
}

static void close_window(con *c)
{
    struct Window *win = c->w.win;
    c->winch_closing = 1; /* stop naming this window before we dismantle it */
    DBG("close_window", win, c->w.t);
    window_parts_close(c);
    if (c->is_tab)
        tab_unregister(c); /* the host stops sending before the grid goes */
    ua_set(c, 0);
    vtwin_detach(&c->w); /* engine, renderer, fonts; the frame clock stops */
    le_unbind(&c->le); /* its engine is gone: the next window's attach must not reach it */
    if (win && !c->is_tab) {
        if (win == c->foreign)
            ModifyIDCMP(win, c->foreign_idcmp); /* hand it back as we found it */
        else
            CloseWindow(win);
    }
    c->own_win = 0;
    c->is_tab = 0;
    if (c->locked) {
        UnlockPubScreen(0, c->locked);
        c->locked = 0;
    }
    own_screen_close(c); /* its screen goes with it */
}

/* The terminal leaves its window, which closes; the grid, scrollback and
 * the line being edited stay (screen_switch, wb_msgs). Only our own window. */
static void window_unbind(con *c)
{
    window_parts_close(c);
    ua_set(c, 0);
    vtwin_unbind(&c->w);
    CloseWindow(c->own_win);
    c->own_win = 0;
    if (c->locked) {
        UnlockPubScreen(0, c->locked);
        c->locked = 0;
    }
}

/* The terminal into a new window on `scr` (locked by the caller) and redrawn. */
static void window_rebind(con *c, struct Screen *scr, struct Window *win)
{
    c->locked = scr;
    c->own_win = win;
    vtwin_set_screen(&c->w, scr);
    vtwin_rebind(&c->w, win);
    pens_tell(c);
    vtwin_fit_aspect(&c->w); /* topaz <-> Topaz Pro for the new screen's pixels */
    menu_add(c, win);
    sbar_apply(c); /* none on the borderless full-screen window: it has no border */
}

/* The window to another screen, its terminal with it (Settings > Screen,
 * /screen; P1.3): 0 the Workbench (or the SCREEN the spec named), 1 a
 * screen of its own, 2 full screen. The terminal is unbound from the old
 * window and bound to the new one -- text, scrollback, modes, the line
 * being edited stay. Not with tabs (they share the window) or someone
 * else's window. 1 when it moved. */
static int screen_switch(con *c, int mode)
{
    struct Screen *scr;
    struct Window *win;
    if (!c->w.t || !c->own_win || c->is_tab || c->foreign || tabslot_all(c->slots, c->ntabs) >= 2 || mode < 0 || mode > 2)
        return 0;
    if (mode == c->own_screen)
        return 1;
    window_unbind(c);
    own_screen_close(c); /* own -> full opens a fresh one: borderless, no title bar */
    c->own_screen = mode;
    scr = lock_screen(c);
    win = scr ? create_window(c, scr) : 0;
    if (!win && mode) {
        /* no screen of its own (no memory, a bad mode): back where it was */
        if (scr)
            UnlockPubScreen(0, scr);
        own_screen_close(c);
        c->own_screen = 0;
        scr = lock_screen(c);
        win = scr ? create_window(c, scr) : 0;
    }
    if (!win) {
        if (scr)
            UnlockPubScreen(0, scr);
        c->auto_shut = 0;
        c->eof = 1; /* nowhere to show the terminal: the reader sees the end */
        return 0;
    }
    window_rebind(c, scr, win);
    return c->own_screen == mode;
}

/* The window reopened with or without its border (c->border_on), at the place and size it has, the
 * terminal with it as screen_switch does: without the border the text gets the whole window (640 wide:
 * 80 columns of an 8 pixel font). Not with tabs, someone else's window or full screen (no border there).
 * 1 when the window has the asked border. */
static int border_switch(con *c)
{
    struct Screen *scr;
    struct Window *win, *old = c->own_win;
    ULONG of = c->wflags;
    UWORD ob = c->border_bits;
    if (!old || !c->w.t)
        return 0;
    border_flags(c, c->border_on);
    if (!((c->wflags ^ old->Flags) & (WFLG_BORDERLESS | WFLG_CLOSEGADGET)))
        return 1;
    if (c->is_tab || c->foreign || tabslot_all(c->slots, c->ntabs) >= 2 || c->own_screen == 2) {
        c->wflags = of;
        c->border_bits = ob;
        return 0;
    }
    c->wb_box[0] = old->LeftEdge; /* create_window reopens at the box the user left it in */
    c->wb_box[1] = old->TopEdge;
    c->wb_box[2] = old->Width;
    c->wb_box[3] = old->Height;
    c->wb_box_on = 1;
    window_unbind(c);
    scr = lock_screen(c);
    win = scr ? create_window(c, scr) : 0;
    if (!win) {
        c->wflags = of; /* back as it was */
        c->border_bits = ob;
        c->border_on = !(of & WFLG_BORDERLESS);
        win = scr ? create_window(c, scr) : 0;
    }
    if (!win) {
        if (scr)
            UnlockPubScreen(0, scr);
        c->auto_shut = 0;
        c->eof = 1; /* nowhere to show the terminal: the reader sees the end */
        return 0;
    }
    window_rebind(c, scr, win);
    return 1;
}

static void screen_pending(con *c)
{
    int m = screenreq_take(&c->screen_want);
    int panes = tabslot_all(c->slots, c->ntabs);
    int held = tabslot_border_held(c->is_tab, c->foreign != 0, panes, c->own_screen);
    if (tabslot_border_due(c->border_want, held)) {
        int told = c->border_want & BORDER_HELD;
        c->border_want = 0;
        if (!border_switch(c)) {
            DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* tabs, full screen, or no window */
            if (held)
                c->border_want = BORDER_HELD; /* comes when one tab is left or the full screen goes */
            if (c->w.win && !told && (c->is_tab || panes >= 2)) {
                /* a beep alone left the frame on with no reason given (RA-15e) */
                struct EasyStruct es;
                es.es_StructSize = sizeof(es);
                es.es_Flags = 0;
                es.es_Title = (UBYTE *)"Window border";
                es.es_TextFormat = (UBYTE *)(held ? "A window with tabs keeps its border and title bar.\n"
                                                    "The change comes when one tab is left."
                                                  : "A window with tabs keeps its border and title bar.");
                es.es_GadgetFormat = (UBYTE *)"OK";
                EasyRequest(c->w.win, &es, 0);
            }
        }
    }
    if (m != SCREENREQ_NONE) {
        if (!screen_switch(c, m))
            DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* tabs, or no such screen */
    }
}

/* ---- the Workbench closes (screennotify.library) ---------------------------- */

/* Our own plain window on the Workbench screen: one we may close and reopen
 * with the terminal kept (not tabs, not our own screen, not a foreign window). */
static int wb_eligible(con *c)
{
    return wbpark_eligible(c->own_win != 0, c->w.t != 0, c->is_tab, c->foreign != 0, c->own_screen,
                           c->locked && (c->locked->Flags & SCREENTYPE) == WBENCHSCREEN);
}

static int wb_tabs_park(con *c);
static void wb_tabs_abort(con *c);
static void wb_tabs_unpark(con *c);

/* No window now: a parked console (the host, or a tab of a parked host) must not open one. */
static int wb_is_parked(const con *c)
{
    return c->wb.parked || c->tab_parked;
}

/* Become a Workbench client when the library is there; without it the
 * handler works as before (the reset of the Workbench fails while our
 * window is open and Intuition asks Retry/Cancel). */
static void wb_client_add(con *c)
{
    if (!ScreenNotifyBase)
        return;
    c->sn_port = CreateMsgPort();
    if (c->sn_port)
        c->sn_handle = AddWorkbenchClient(c->sn_port, 0);
}

static void wb_client_remove(con *c)
{
    struct Message *m;
    if (c->sn_handle) {
        /* FALSE while the library is sending to its clients: it waits for
         * our reply, so answer what came in and try again */
        while (!RemWorkbenchClient(c->sn_handle)) {
            while ((m = GetMsg(c->sn_port)) != 0)
                ReplyMsg(m);
            Delay(10);
        }
        c->sn_handle = 0;
    }
    if (c->sn_port) {
        while ((m = GetMsg(c->sn_port)) != 0)
            ReplyMsg(m);
        DeleteMsgPort(c->sn_port);
        c->sn_port = 0;
    }
}

/* The library's messages: before CloseWorkBench (value FALSE) the window
 * closes, the terminal kept, and the reply follows; after OpenWorkBench or
 * a failed close (TRUE) the reply goes first -- the library holds its
 * semaphore until every client replied, and our LockPubScreen/OpenWindow
 * may call OpenWorkBench, which waits for that semaphore -- then the
 * window reopens where it was. */
static void ztimer_start(con *c)
{
    if (!c->ztimer || c->ztimer_busy)
        return;
    c->ztimer->tr_node.io_Command = TR_ADDREQUEST;
    c->ztimer->tr_time.tv_secs = 1;
    c->ztimer->tr_time.tv_micro = 0;
    SendIO((struct IORequest *)c->ztimer);
    c->ztimer_busy = 1;
}

/* Window layers lying in front of the window's own (depth order; the screen's title bar layer does not count). */
static const void *wb_layer_next(const void *l)
{
    return ((const struct Layer *)l)->front;
}

static int wb_layers_in_front(const struct Window *win)
{
    if (!win || !win->WLayer)
        return 0;
    return wbpark_layers_in_front(win->WLayer, win->WScreen ? win->WScreen->BarLayer : 0, wb_layer_next);
}

static int wb_in_front(const struct Window *win)
{
    return wbpark_in_front(wb_layers_in_front(win));
}

/* The user picked another window: it is active, not ours, and not a Workbench drawer window (wbpark_user_other). */
static int wb_user_other(const con *c)
{
    const struct Window *a = IntuitionBase->ActiveWindow;
    return wbpark_user_other(a != 0, a == c->own_win, a && (a->Flags & WFLG_WBENCHWINDOW));
}

static void wb_raise(con *c, int bits)
{
    if (!c->own_win)
        return;
    if (bits & WBPARK_TO_FRONT)
        WindowToFront(c->own_win);
    if (bits & WBPARK_ACTIVATE)
        ActivateWindow(c->own_win);
}

static void wb_msgs(con *c)
{
    struct ScreenNotifyMessage *m;
    if (!c->sn_port)
        return;
    while ((m = (struct ScreenNotifyMessage *)GetMsg(c->sn_port)) != 0) {
        int act = WBPARK_NONE;
        if (m->snm_Type == SCREENNOTIFY_TYPE_WORKBENCH)
            act = wbpark_note(&c->wb, m->snm_Value != 0, wb_eligible(c));
        if (act == WBPARK_HIDE) {
            struct Window *win = c->own_win;
            c->wb_box[0] = win->LeftEdge;
            c->wb_box[1] = win->TopEdge;
            c->wb_box[2] = win->Width;
            c->wb_box[3] = win->Height;
            c->wb_box_on = 1;
            wbpark_remember(&c->wb, wb_in_front(win),
                            IntuitionBase->ActiveWindow == win);
            if (wb_tabs_park(c)) { /* the tabs let go of the window first: it closes under them */
                window_unbind(c);
            } else {
                /* a hung tab: the window stays, CloseWorkBench fails (IPrefs reports it) and screennotify
                 * sends "opened" again, which finds nothing parked */
                wb_tabs_abort(c);
                c->wb_box_on = 0;
                c->wb.parked = 0;
                act = WBPARK_NONE;
            }
        }
        ReplyMsg(&m->snm_Message);
        if (act == WBPARK_SHOW) {
            struct Screen *scr = lock_screen(c);
            struct Window *win = scr ? create_window(c, scr) : 0;
            c->wb_box_on = 0;
            if (win) {
                int back = wbpark_restore(&c->wb);
                window_rebind(c, scr, win);
                wb_tabs_unpark(c);
                wb_raise(c, back);
                ztimer_start(c);
            } else {
                if (scr)
                    UnlockPubScreen(0, scr);
                wbpark_failed(&c->wb); /* the next "opened" tries again */
                c->wb_box_on = 1;
            }
        }
    }
}

/* ---- output ---------------------------------------------------------------- */

static long output(con *c, const vt_u8 *b, long n)
{
#if defined(VTCON_DEBUG) || defined(VTCON_PROF)
    struct EClockVal e0, e1;
    ReadEClock(&e0);
#endif
    long fed;
    if (!c->w.t)
        return n;
    if (!c->le.len)
        c->le.started = 0; /* the next line starts wherever this output ends */
    fed = vtwin_write(&c->w, b, n);
#if defined(VTCON_DEBUG) || defined(VTCON_PROF)
    ReadEClock(&e1);
    c->prof_out += e1.ev_lo - e0.ev_lo;
    c->prof_writes++;
    c->prof_bytes += n;
#endif
    return fed;
}

/* ---- RIP-7b: a block transfer inside the output stream ----------------------
 * A level-9 RIP command (rip_block) stops the engine at the command; the bytes that follow are a
 * ZMODEM stream. ripglue_write (host-tested) decides per ACTION_WRITE buffer: draw it, hold it for
 * the worker, or start the worker. The worker ("vtcon rip receive") runs ripglue_run (ripxfer_receive)
 * on a zm_line: it reads the held packets as chunks and sends its answers back as messages, which
 * the window puts in the console input (h_input). A packet is replied to the client when the worker
 * has used its bytes up (the chunk comes back replied), so the sender is held back as the transfer
 * runs. The worker owns its own message port and timer; it ends with ReplyMsg of the start message,
 * after which the window frees the context. */

enum { RM_START = 1, RM_READY, RM_CHUNK, RM_SEND, RM_DONE, RM_QUIT };

struct rip_msg {
    struct Message msg;
    int kind;
    struct DosPacket *pkt;     /* RM_CHUNK: the packet replied when the chunk is used up (0: none) */
    const unsigned char *p;    /* RM_CHUNK: the bytes */
    long n;                    /* RM_CHUNK / RM_SEND: how many */
    unsigned char data[1];     /* RM_SEND: the bytes to send to the BBS (n of them) */
};

typedef struct rip_ctx {
    struct rip_msg start, ready, done, quit; /* embedded: the context outlives them all */
    struct MsgPort *hport;     /* the window's rip_state port */
    struct MsgPort *wport;     /* the worker's: made by the worker, 0 when it could not */
    struct Process *task;
    struct MsgPort *tport;
    struct timerequest *tio;
    int tbusy, broke, got_quit;
    struct rip_msg *cur;       /* the chunk being read (replied when the next is wanted) */
    ripglue g;
    char host[DL_LEAF_MAX + 8];
    int result, delivered;
    int is_ready;              /* window side: the READY message came */
} rip_ctx;

static void rw_release(rip_ctx *x)
{
    if (x->cur) {
        ReplyMsg(&x->cur->msg);
        x->cur = 0;
    }
}

static void rw_stop_timer(rip_ctx *x)
{
    if (x->tbusy) {
        AbortIO((struct IORequest *)x->tio);
        WaitIO((struct IORequest *)x->tio);
        x->tbusy = 0;
    }
}

static int rw_next(void *u, int ms, const unsigned char **p, long *n)
{
    rip_ctx *x = (rip_ctx *)u;
    ULONG wsig = 1UL << x->wport->mp_SigBit, tsig = 1UL << x->tport->mp_SigBit, got;
    struct rip_msg *m;
    rw_release(x);
    for (;;) {
        while ((m = (struct rip_msg *)GetMsg(x->wport)) != 0) {
            if (m->kind == RM_CHUNK) {
                if (m->n <= 0) {
                    ReplyMsg(&m->msg);
                    continue;
                }
                rw_stop_timer(x);
                x->cur = m;
                *p = m->p;
                *n = m->n;
                return 1;
            }
            if (m->kind == RM_QUIT)
                x->got_quit = 1;
        }
        if (x->broke || x->got_quit) {
            rw_stop_timer(x);
            return -1;
        }
        if (!x->tbusy && ms > 0) {
            x->tio->tr_node.io_Command = TR_ADDREQUEST;
            x->tio->tr_time.tv_secs = (ULONG)ms / 1000;
            x->tio->tr_time.tv_micro = ((ULONG)ms % 1000) * 1000;
            SendIO((struct IORequest *)x->tio);
            x->tbusy = 1;
        }
        got = Wait(wsig | tsig | SIGBREAKF_CTRL_C);
        if (got & SIGBREAKF_CTRL_C)
            x->broke = 1;
        if ((got & tsig) && GetMsg(x->tport)) {
            x->tbusy = 0;
            return 0;
        }
    }
}

static int rw_send(void *u, const unsigned char *b, long n)
{
    rip_ctx *x = (rip_ctx *)u;
    struct rip_msg *m = (struct rip_msg *)AllocVec(sizeof(*m) + (ULONG)n, MEMF_PUBLIC | MEMF_CLEAR);
    if (!m)
        return -1;
    m->kind = RM_SEND;
    m->n = n;
    m->msg.mn_Length = (UWORD)sizeof(*m);
    memcpy(m->data, b, (size_t)n);
    PutMsg(x->hport, &m->msg);
    return 0;
}

static void rip_worker(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    rip_ctx *x;
    struct rip_msg *st;
    ripglue_io io;
    struct rip_msg *m;

    WaitPort(&me->pr_MsgPort);
    st = (struct rip_msg *)GetMsg(&me->pr_MsgPort);
    x = (rip_ctx *)st->p; /* the start message carries the context */
    x->wport = CreateMsgPort();
    x->tport = CreateMsgPort();
    if (x->tport)
        x->tio = (struct timerequest *)CreateIORequest(x->tport, sizeof(struct timerequest));
    if (x->tio && OpenDevice((STRPTR)"timer.device", UNIT_VBLANK, (struct IORequest *)x->tio, 0) != 0) {
        DeleteIORequest((struct IORequest *)x->tio);
        x->tio = 0;
    }
    if (!x->wport || !x->tio) {
        if (x->wport)
            DeleteMsgPort(x->wport);
        if (x->tport)
            DeleteMsgPort(x->tport);
        x->wport = 0;
        x->ready.kind = RM_READY;
        PutMsg(x->hport, &x->ready.msg);
        Forbid(); /* the window frees x on this reply: end before it can run on */
        ReplyMsg(&st->msg);
        return;
    }
    x->ready.kind = RM_READY;
    PutMsg(x->hport, &x->ready.msg);
    io.next = rw_next;
    io.send = rw_send;
    io.user = x;
    x->g.io = io;
    x->result = ripglue_run(&x->g, dl_save, x->host, &x->delivered);
    rw_release(x);
    rw_stop_timer(x);
    x->done.kind = RM_DONE;
    PutMsg(x->hport, &x->done.msg);
    /* packets that arrive until the window has seen DONE and sent QUIT: used up at once */
    while (!x->got_quit) {
        WaitPort(x->wport);
        while ((m = (struct rip_msg *)GetMsg(x->wport)) != 0) {
            if (m->kind == RM_QUIT)
                x->got_quit = 1;
            else
                ReplyMsg(&m->msg);
        }
    }
    CloseDevice((struct IORequest *)x->tio);
    DeleteIORequest((struct IORequest *)x->tio);
    DeleteMsgPort(x->tport);
    DeleteMsgPort(x->wport);
    Forbid();
    ReplyMsg(&st->msg);
}

/* the packet, replied now or when the worker has used its bytes up */
static void rip_chunk(con *c, struct DosPacket *p, const unsigned char *b, long n)
{
    struct rip_msg *m = 0;
    if (n > 0 && c->rs && c->rs->ctx && c->rs->ctx->wport)
        m = (struct rip_msg *)AllocVec(sizeof(*m), MEMF_PUBLIC | MEMF_CLEAR);
    if (!m) {
        if (p)
            reply(p, p->dp_Arg3, 0); /* nothing to read it (or no memory): the bytes are dropped */
        return;
    }
    m->kind = RM_CHUNK;
    m->pkt = p;
    m->p = b;
    m->n = n;
    m->msg.mn_ReplyPort = c->rs->port;
    m->msg.mn_Length = (UWORD)sizeof(*m);
    PutMsg(c->rs->ctx->wport, &m->msg);
}

static void rip_msgs(con *c)
{
    struct rip_msg *m;
    if (!c->rs || !c->rs->port)
        return;
    while ((m = (struct rip_msg *)GetMsg(c->rs->port)) != 0) {
        rip_ctx *x = c->rs->ctx;
        if (m->msg.mn_Node.ln_Type == NT_REPLYMSG) {
            if (m->kind == RM_CHUNK) {
                if (m->pkt) {
                    reply(m->pkt, m->pkt->dp_Arg3, 0);
                }
                FreeVec(m);
            } else if (m->kind == RM_START) {
                FreeVec(x); /* the worker is gone */
                c->rs->ctx = 0;
            }
            continue;
        }
        if (m->kind == RM_READY) {
            x->is_ready = 1;
        } else if (m->kind == RM_SEND) {
            h_input(c, m->data, m->n);
            FreeVec(m);
        } else if (m->kind == RM_DONE) {
            DBG("rip done", x->result, x->delivered);
            ripglue_done(&c->rs->rg); /* the stream is the terminal's again */
            c->rs->cancel = 0;
            c->tty_ocol = 0;
            PutMsg(x->wport, &x->quit.msg);
        }
    }
}

/* The buffer fired an accepted block: start the worker; rest / restn are the bytes after the command
 * (in the packet's buffer: the packet p is replied when they are used up). 0: no worker (the
 * transfer is dropped, the stream is the terminal's again). */
static int rip_start(con *c, struct DosPacket *p, const unsigned char *rest, long restn)
{
    rip_ctx *x = (rip_ctx *)AllocVec(sizeof(*x), MEMF_PUBLIC | MEMF_CLEAR);
    struct Process *w;
    if (!c->rs->port)
        c->rs->port = CreateMsgPort();
    if (!x || !c->rs->port || c->rs->ctx) {
        if (x)
            FreeVec(x);
        goto fail;
    }
    x->hport = c->rs->port;
    strncpy(x->g.name, c->rs->rg.name, RIPGLUE_NAME - 1);
    dl_host_of_cwd(vt_cwd(c->w.t), x->host, (int)sizeof(x->host));
    if (!x->host[0])
        strcpy(x->host, "local");
    w = CreateNewProcTags(NP_Entry, (ULONG)rip_worker, NP_Name, (ULONG)"vtcon rip receive",
                          NP_StackSize, 16384, NP_Input, 0, NP_Output, 0,
                          NP_CloseInput, FALSE, NP_CloseOutput, FALSE, NP_ConsoleTask, 0, TAG_DONE);
    if (!w) {
        FreeVec(x);
        goto fail;
    }
    c->rs->ctx = x;
    x->task = w;
    x->start.kind = RM_START;
    x->start.p = (const unsigned char *)x;
    x->start.msg.mn_ReplyPort = c->rs->port;
    x->start.msg.mn_Length = (UWORD)sizeof(x->start);
    PutMsg(&w->pr_MsgPort, &x->start.msg);
    while (c->rs->ctx && !x->is_ready) { /* the worker makes its port first (it does no DOS call before) */
        WaitPort(c->rs->port);
        rip_msgs(c);
    }
    if (!c->rs->ctx)
        goto fail;
    if (!x->wport) { /* it could not: it ends; the reply to its start message frees x */
        while (c->rs->ctx) {
            WaitPort(c->rs->port);
            rip_msgs(c);
        }
        goto fail;
    }
    DBG("rip start", restn, 0);
    rip_chunk(c, p, rest, restn);
    return 1;
fail:
    ripglue_done(&c->rs->rg);
    return 0;
}

static void rip_stop(con *c)
{
    if (!c->rs)
        return;
    if (c->rs->ctx) {
        Signal(&c->rs->ctx->task->pr_Task, SIGBREAKF_CTRL_C); /* next() ends the transfer; DONE follows */
        while (c->rs->ctx) {
            WaitPort(c->rs->port);
            rip_msgs(c);
        }
    }
    if (c->rs->port) {
        DeleteMsgPort(c->rs->port);
        c->rs->port = 0;
    }
    FreeVec(c->rs);
    c->rs = 0;
}

/* A key while a transfer owns the stream: dropped. Five Ctrl-X in a row cancel it, as ZMODEM's own cancel. */
static void rip_key(con *c, const vt_u8 *b, int n)
{
    if (!c->rs)
        return;
    if (n == 1 && b[0] == 0x18) {
        if (++c->rs->cancel >= 5 && c->rs->ctx)
            Signal(&c->rs->ctx->task->pr_Task, SIGBREAKF_CTRL_C);
    } else
        c->rs->cancel = 0;
}

static long rip_feed(void *u, const unsigned char *b, long n)
{
    return output((con *)u, b, n);
}

/* The routing decision of ripglue_write; with no RIP state (rip Off) the buffer is just drawn. */
static int rip_route(con *c, const unsigned char *b, long n, const unsigned char **rest, long *restn)
{
    if (!c->rs) {
        output(c, b, n);
        return RIPGLUE_FED;
    }
    return ripglue_write(&c->rs->rg, rip_feed, c, b, n, rest, restn);
}

/* ACTION_WRITE of one buffer (p replied here or by the worker). */
static void rip_write(con *c, struct DosPacket *p)
{
    const unsigned char *b = (const unsigned char *)p->dp_Arg2, *rest;
    LONG left = p->dp_Arg3;
    long restn;
    int r;
    if (rip_busy(c)) { /* held: ZMODEM data is not OPOST-translated, not drawn */
        rip_chunk(c, p, b, left);
        return;
    }
    if (tty_active(c) && (c->ld.t.c_oflag & LD_OPOST)) {
        /* OPOST in chunks: a byte may become 8 (a tab under OXTABS) */
        while (left > 0) {
            LONG k = left > (LONG)sizeof(c->obuf) / 8 ? (LONG)sizeof(c->obuf) / 8 : left;
            int ocol0 = c->tty_ocol;
            long m = ld_output(&c->ld.t, b, k, c->obuf, &c->tty_ocol);
            r = rip_route(c, c->obuf, m, &rest, &restn);
            if (r == RIPGLUE_START) {
                /* the engine took (m - restn) translated bytes: the raw bytes they came from */
                long fed = m - restn, got = 0;
                LONG used = 0;
                int col = ocol0;
                unsigned char tmp[16];
                while (used < k && got < fed) {
                    got += ld_output(&c->ld.t, b + used, 1, tmp, &col);
                    used++;
                }
                if (rip_start(c, p, b + used, left - used)) /* the rest, raw, in the packet's buffer */
                    return;
                break; /* no worker: the stream stays the terminal's (the rest is dropped) */
            }
            b += k;
            left -= k;
        }
    } else {
        r = rip_route(c, b, left, &rest, &restn);
        if (r == RIPGLUE_START && rip_start(c, p, rest, restn))
            return;
    }
    sync_size(c); /* the cursor moved: before the writer reads ConUnit */
    reply(p, p->dp_Arg3, 0);
    service_reads(c); /* the output may have queued a report */
}

/* ---- reads ------------------------------------------------------------------ */

static void stop_timer(con *c)
{
    if (c->timer_busy) {
        AbortIO((struct IORequest *)c->timer);
        WaitIO((struct IORequest *)c->timer);
        c->timer_busy = 0;
    }
}

/* input (or its end): every WAIT_CHAR is answered */
static void finish_waitchar(con *c, LONG result)
{
    struct DosPacket *d;
    if (!c->waitchar.n)
        return;
    stop_timer(c);
    while ((d = (struct DosPacket *)ws_take(&c->waitchar)) != 0)
        reply(d, result, 0);
}

static int line_end(con *c)
{
    int i;
    for (i = 0; i < c->in_len; i++)
        if (c->in[i] == '\n')
            return i + 1;
    return 0;
}

/* Is read p from a process a shell holds (ACTION_VTCON_HOLD)? */
static int read_held(con *c, struct DosPacket *p)
{
    struct Task *t = p->dp_Port ? (struct Task *)p->dp_Port->mp_SigTask : 0;
    int i;
    for (i = 0; i < c->nheld; i++)
        if (c->held[i] == t)
            return 1;
    return 0;
}

/* The first queued read that may be answered, or -1. */
static int next_read(con *c)
{
    int i;
    for (i = 0; i < c->nreads; i++)
        if (!read_held(c, c->reads[i]))
            return i;
    return -1;
}

static void drop_read(con *c, int k)
{
    int i;
    for (i = k + 1; i < c->nreads; i++)
        c->reads[i - 1] = c->reads[i];
    c->nreads--;
}

static void hold_task(con *c, struct Task *t, int on)
{
    int i, k = 0;
    /* drop the holds of processes that are gone, and t's own */
    for (i = 0; i < c->nheld; i++) {
        int alive;
        Forbid();
        alive = task_alive(c->held[i]);
        Permit();
        if (alive && c->held[i] != t)
            c->held[k++] = c->held[i];
    }
    c->nheld = k;
    if (on && t && c->nheld < 8)
        c->held[c->nheld++] = t;
}

/* Answer queued reads with what the input holds. */
/* ---- termios mode ----------------------------------------------------------- */

static long output(con *c, const vt_u8 *b, long n);
static void send_break(con *c, ULONG sig);

static void tty_echo(void *u, const unsigned char *s, int n)
{
    output((con *)u, s, n);
}

static void tty_signal(void *u, int sig)
{
    con *c = (con *)u;
    DBG("tty signal", sig, (long)c->own.owner);
    /* the break signals a patched ixemul turns into Unix signals for the
     * foreground process group (vtcon_packets.h) */
    if (sig == LD_SIGINT)
        send_break(c, SIGBREAKF_CTRL_C);
    else if (sig == LD_SIGQUIT)
        send_break(c, SIGBREAKF_CTRL_E);
    else if (sig == LD_SIGTSTP)
        send_break(c, SIGBREAKF_CTRL_F);
}

static void rtimer_stop(con *c)
{
    if (c->rtimer_busy) {
        AbortIO((struct IORequest *)c->rtimer);
        WaitIO((struct IORequest *)c->rtimer);
        c->rtimer_busy = 0;
    }
    c->rtimer_fired = 0;
}

static void rtimer_start(con *c, ULONG tenths)
{
    rtimer_stop(c);
    if (!c->rtimer)
        return;
    c->rtimer->tr_node.io_Command = TR_ADDREQUEST;
    c->rtimer->tr_time.tv_secs = tenths / 10;
    c->rtimer->tr_time.tv_micro = (tenths % 10) * 100000;
    SendIO((struct IORequest *)c->rtimer);
    c->rtimer_busy = 1;
}

/* Leaving termios mode, while it is still on: what the line discipline
 * holds becomes plain input, LF returns again. */
static void tty_drop(void *u)
{
    con *c = (con *)u;
    unsigned char b[256];
    long n;
    int eof;
    DBG("tty leave owner/alive", (long)c->own.owner, task_alive((struct Task *)c->own.owner));
    c->ld.t.c_lflag &= ~(ld_flag)LD_ICANON; /* whole lines and a partial one, as bytes */
    ld_set(&c->ld, &c->ld.t, LD_TCSANOW);
    while ((n = ld_read(&c->ld, b, sizeof(b), &eof)) > 0)
        in_append(c, b, (int)n);
    rtimer_stop(c);
    if (c->w.t)
        vt_set_onlcr(c->w.t, c->w.pers == VT_XTERM);
}

/* Leave termios mode now (ACTION_SCREEN_MODE: the Amiga way to set a mode). */
static void tty_leave(con *c)
{
    if (!c->own.on)
        return;
    tty_drop(c);
    c->own.on = 0;
    c->own.owner = 0;
}

static int tty_owner_alive(void *t)
{
    int alive;
    Forbid();
    alive = task_alive((struct Task *)t);
    Permit();
    return alive;
}

/* In termios mode, while the program that set it runs. */
static int tty_active(con *c)
{
    return ttyown_active(&c->own, tty_owner_alive, tty_drop, c);
}

/* Entering termios mode (it was off; the owner is set, ttyown.h). */
static void tty_first(void *u)
{
    con *c = (con *)u;
    /* typed ahead: input as it stands, not echoed again */
    void (*e)(void *, const unsigned char *, int) = c->ld.echo;
    ld_init(&c->ld);
    c->ld.echo = 0;
    c->ld.t.c_lflag &= ~(ld_flag)LD_ISIG;
    ld_input(&c->ld, c->in, c->in_len);
    c->in_len = 0;
    ld_defaults(&c->ld.t);
    c->ld.echo = e;
    {
        /* keys that waited for a reader (le_ahead_key): the line discipline's now, echoed as it echoes */
        vt_u8 b[64];
        int n, mods;
        long key;
        while (le_ahead_next(&c->ahead, 0, b, &n, &key, &mods))
            to_tty(c, b, n);
    }
    c->tty_ocol = 0;
    if (c->w.t)
        vt_set_onlcr(c->w.t, 0); /* OPOST decides now (vttest m1 s04: raw LF is LF) */
}

static void tty_enter(con *c, struct Task *owner)
{
    DBG("tty enter owner/was", (long)owner, c->own.on);
    ttyown_enter(&c->own, owner, tty_first, c);
}

/* Reads in termios mode: ICANON a line or an EOF; otherwise VMIN bytes,
 * or what came within VTIME tenths of a second. */
static void tty_reads(con *c)
{
    int k;
    while ((k = answer_read(c)) >= 0) {
        struct DosPacket *p = c->reads[k];
        long n = 0;
        int eof, arm;
        int act = ld_read_action(&c->ld, c->rtimer_fired, &arm);
        if (act == LD_RD_WAIT) {
            if (arm && !c->rtimer_busy)
                rtimer_start(c, (ULONG)c->ld.t.c_cc[LD_VTIME]);
            break;
        }
        if (act == LD_RD_TAKE)
            n = ld_read(&c->ld, (unsigned char *)p->dp_Arg2, p->dp_Arg3, &eof);
        rtimer_stop(c);
#ifdef VTCON_DEBUG
        dbg("TTYREAD task/n", (LONG)p->dp_Port->mp_SigTask, n);
#endif
        reply(p, n < 0 ? 0 : n, 0);
        drop_read(c, k);
    }
    if (c->waitchar.n && ld_input_pending(&c->ld))
        finish_waitchar(c, DOSTRUE);
}

static void service_reads(con *c)
{
    if (tty_active(c)) {
        tty_reads(c);
        return;
    }
    int k;
    while ((k = answer_read(c)) >= 0) {
        struct DosPacket *p = c->reads[k];
        LONG want = p->dp_Arg3, n;
        int i;
        if (c->in_len) {
            n = c->raw ? c->in_len : line_end(c);
            if (!n && !c->raw)
                n = c->in_len; /* a report or a mode switch left bytes without a newline */
        } else if (closeeof_read(&c->eof, c->closing, c->raw, c->auto_open)) {
            n = 0; /* closed: every read sees the end, not only the first (closeeof.h) */
#ifdef VTCON_DEBUG
            dbg("READ eof task", (LONG)p->dp_Port->mp_SigTask, 0);
#endif
            reply(p, 0, 0);
            goto next;
        } else {
            return;
        }
        if (n > want)
            n = want;
        CopyMem(c->in, (APTR)p->dp_Arg2, n);
        for (i = n; i < c->in_len; i++)
            c->in[i - n] = c->in[i];
        c->in_len -= (int)n;
#ifdef VTCON_DEBUG
        dbg("READ bytes n/first", n, n ? c->in[0] : 0);
#endif
        if (!c->marker_out && p->dp_Port && (struct Task *)p->dp_Port->mp_SigTask == c->comp_armed)
            c->comp_armed = 0; /* V93: its prompt line went: the shell arms again before the next prompt */
        reply(p, n, 0);
    next:
        drop_read(c, k);
    }
    if (c->waitchar.n && c->in_len)
        finish_waitchar(c, DOSTRUE);
}

/* ---- cooked line editing ------------------------------------------------------ */

static void echo(con *c, const vt_u8 *b, int n)
{
    output(c, b, n);
}

static void le_out(void *u, const unsigned char *b, long n)
{
    output((con *)u, b, n);
}

/* Tab in the cooked line. The first Tab sends the word before the cursor
 * to a worker (complete.c): the first word of the line completes against
 * commands, any other against file names. A second Tab lists the matches
 * under the line, further Tabs cycle through them (zsh's menu). */
static int word_start(const le_line *le)
{
    int a = le->pos;
    while (a > 0 && le->buf[a - 1] != ' ' && le->buf[a - 1] != '"' && le->buf[a - 1] != '=')
        a--;
    return a;
}

static int copy_latin1(const le_line *le, int a, int b, char *out, int max)
{
    int i, k = 0;
    for (i = a; i < b && k < max - 1; i++) {
        unsigned char ch = le->buf[i];
        if (le->utf8 && (ch & 0xE0) == 0xC0 && i + 1 < b) {
            ch = (unsigned char)(((ch & 0x1F) << 6) | (le->buf[i + 1] & 0x3F));
            i++; /* file names are Latin-1 */
        }
        out[k++] = (char)ch;
    }
    out[k] = 0;
    return k;
}

/* The worker's reply port and the requests asked for (WORK_*), each made
 * when it is first needed: the history's at open, the check's at the first
 * typed word, the completion's (11 KB, with its lists) at the first Tab --
 * not all three at open (research/2026-10-04_window-memory.md). */
static int ensure_worker(con *c, int want)
{
    if (!c->comp_port)
        c->comp_port = CreateMsgPort();
    if ((want & WORK_COMP) && !c->comp)
        c->comp = complete_req_new(1);
    if ((want & WORK_CHECK) && !c->check)
        c->check = complete_req_new(0);
    if ((want & WORK_HIST) && !c->hist)
        c->hist = complete_req_new(0);
    if ((want & WORK_GHOST) && !c->ghost)
        c->ghost = complete_req_new(1);
    if ((want & WORK_SPLITS) && !c->splits)
        c->splits = complete_req_new(0);
    return c->comp_port && (!(want & WORK_COMP) || c->comp) && (!(want & WORK_CHECK) || c->check) &&
           (!(want & WORK_HIST) || c->hist) && (!(want & WORK_GHOST) || c->ghost) &&
           (!(want & WORK_SPLITS) || c->splits);
}

/* The completion menu's names (COMPLETE_NAMES), made at the first menu. */
static char *menu_buf(con *c)
{
    if (!c->menu)
        c->menu = (char *)AllocVec(COMPLETE_NAMES, MEMF_ANY);
    return c->menu;
}

/* The process Ctrl-C goes to and whose directory completion uses
 * (brk.h). Call under Forbid to use the answer. */
static struct Task *break_task(con *c)
{
    return brk_task(&c->brk);
}

static struct Process *opener(con *c)
{
    struct Task *t;
    Forbid();
    t = break_task(c);
    Permit();
    return (struct Process *)t;
}

/* a lookup's start: the opener's current directory, and the path copied
 * at the window's first Open (never the opener's own list: it may end) */
static int comp_start(con *c, struct complete_req *q)
{
    struct Process *o = opener(c);
    int k;
    q->path = c->path;
    /* s61: the worker DupLocks the opener's current directory, a lock the
     * opener UnLocks at its next CD or its end. Only when the opener is
     * provably blocked: one of its synchronous Reads waits here (termios
     * clients read async and are never trusted). cd_taking then keeps that
     * opener's reads unanswered (answer_read) until the worker has its own
     * lock, so the opener cannot run in between. */
    q->cd_from = 0;
    q->cd_taking = 0;
    if (o && !tty_active(c) && o->pr_Task.tc_Node.ln_Type == NT_PROCESS)
        for (k = 0; k < c->nreads && !q->cd_from; k++) {
            struct MsgPort *port = c->reads[k]->dp_Port;
            if (port && cc_cd_blocked(o, port->mp_SigTask, port, &o->pr_MsgPort))
                q->cd_from = o;
        }
    q->cd_taking = q->cd_from != 0;
    return complete_start(q, c->comp_port, o);
}

/* s61: does read k wait for a lookup's DupLock of its sender's current
 * directory (comp_start)? Answering it would let the sender CD or end
 * while the worker's DupLock reads the lock. */
static int cd_read_waits(con *c, int k)
{
    struct complete_req *q[5];
    const void *from[5];
    int taking[5], i;
    struct MsgPort *port = c->reads[k]->dp_Port;
    q[0] = c->comp;
    q[1] = c->check;
    q[2] = c->hist;
    q[3] = c->ghost;
    q[4] = c->splits;
    for (i = 0; i < 5; i++) {
        from[i] = q[i] ? (const void *)q[i]->cd_from : 0;
        taking[i] = q[i] ? q[i]->cd_taking : 0;
    }
    if (!port || !cc_cd_read_waits(port->mp_SigTask, from, taking, 5))
        return 0;
    c->cd_gated = 1; /* finish_completion serves the reads again */
    return 1;
}

/* the next read the answer paths may reply: next_read's, unless a lookup
 * still takes its sender's directory (then none: the order stays) */
static int answer_read(con *c)
{
    int k = next_read(c);
    return k >= 0 && cd_read_waits(c, k) ? -1 : k;
}

static void forget_words(con *c)
{
    int k;
    for (k = 1; k <= 2; k++) {
        if (c->words[k])
            FreeVec(c->words[k]);
        c->words[k] = 0;
        c->words_len[k] = 0;
    }
    c->words_owner = 0;
}

/* The shell's list of kind (VTCON_WORDS_*), while the shell that sent it
 * runs; 0 otherwise (a shell that ended takes its words with it). */
static const char *shell_words(con *c, int kind, long *len)
{
    int alive;
    Forbid();
    alive = task_alive(c->words_owner);
    Permit();
    if (!alive) {
        if (c->words_owner)
            forget_words(c);
        return 0;
    }
    *len = c->words_len[kind];
    return c->words[kind];
}

static int in_words(const char *list, long len, const char *w)
{
    long k = 0;
    while (list && k < len) {
        if (!strcmp(list + k, w))
            return 1;
        k += (long)strlen(list + k) + 1;
    }
    return 0;
}

/* ACTION_VTCON_WORDS: a shell's names, kept while it runs. */
static void take_words(con *c, struct DosPacket *p)
{
    int kind = (int)p->dp_Arg2;
    long len = p->dp_Arg4;
    char *copy;
    if (kind < 1 || kind > 2 || len < 0 || !p->dp_Arg3)
        return;
    if (len > VTCON_WORDS_MAX)
        len = VTCON_WORDS_MAX;
    while (len > 0 && ((const char *)p->dp_Arg3)[len - 1])
        len--; /* whole names only */
    copy = (char *)AllocVec(len + 1, MEMF_ANY);
    if (!copy)
        return;
    CopyMem((APTR)p->dp_Arg3, copy, len);
    copy[len] = 0;
    if (c->words_owner != (struct Task *)p->dp_Port->mp_SigTask)
        forget_words(c); /* another shell now: the old one's words go */
    if (c->words[kind])
        FreeVec(c->words[kind]);
    c->words[kind] = copy;
    c->words_len[kind] = len;
    c->words_owner = (struct Task *)p->dp_Port->mp_SigTask;
    c->checked[0] = 0; /* colour the command word again with what it knows */
}

/* Is the word at a in command position? At the line's start, and with a
 * shell attached also after | ; & ( (in the AmigaDOS Shell ; starts a
 * comment, so not without one). */
static int command_position(con *c, int a)
{
    const le_line *le = &c->le;
    long n;
    int k = a;
    while (k > 0 && le->buf[k - 1] == ' ')
        k--;
    if (k == 0)
        return 1;
    return shell_words(c, VTCON_WORDS_COMMANDS, &n) && strchr("|;&(", le->buf[k - 1]) != 0;
}

/* V93: a Tab in an argument word of the prompt line of a shell that armed the console (ACTION_VTCON_COMPLETE)
 * answers the shell's waiting Read with the marker line; the line editor keeps the line, the shell's words
 * come back by comp_words. 1: sent. */
static int comp_marker(con *c, int a)
{
    char line[COMPLETE_MAX], mark[COMPLETE_MAX + 32];
    int k, point, n, alive;
    struct Task *t;
    Forbid();
    alive = task_alive(c->comp_armed);
    Permit();
    if (!alive)
        c->comp_armed = 0;
    if (!c->comp_armed || c->raw || tty_active(c) || c->in_len || command_position(c, a) ||
        (k = next_read(c)) < 0)
        return 0;
    t = c->reads[k]->dp_Port ? (struct Task *)c->reads[k]->dp_Port->mp_SigTask : 0;
    if (t != c->comp_armed)
        return 0;
    point = copy_latin1(&c->le, 0, c->le.pos, line, sizeof(line));
    copy_latin1(&c->le, 0, c->le.len, line, sizeof(line));
    if (!(n = cc_mark_line(line, point, mark, sizeof(mark))))
        return 0;
    c->marker_out = 1;
    c->comp_busy = 1;
    c->comp_edits = c->edits;
    c->menu_start = a;
    in_append(c, (const vt_u8 *)mark, n);
    service_reads(c);
    return 1;
}

static void default_completion(con *c);

static void start_completion(con *c)
{
    if (c->marker_out) {
        int alive;
        Forbid();
        alive = task_alive(c->comp_armed);
        Permit();
        if (alive)
            return; /* the shell is still at it */
        c->marker_out = c->comp_busy = 0; /* it ended without an answer */
    }
    if (c->comp_default) {
        int alive;
        Forbid();
        alive = task_alive(c->comp_armed);
        Permit();
        if (alive && c->edits == c->comp_edits)
            return; /* the shell's DEFAULT answer waits for its next Read */
        c->comp_default = 0; /* the line changed or the shell went */
    }
    if (!c->comp_busy && !comp_marker(c, word_start(&c->le)))
        default_completion(c);
}

static void default_completion(con *c)
{
    le_line *le = &c->le;
    int a;
    long n = 0;
    const char *extra = 0;
    if (c->comp_busy || !ensure_worker(c, WORK_COMP))
        return;
    a = word_start(le);
    c->menu_start = a;
    if (a < le->pos && le->buf[a] == '$') {
        c->comp->mode = COMPLETE_VARS;
        extra = shell_words(c, VTCON_WORDS_VARIABLES, &n);
        c->menu_start = a + (a + 1 < le->pos && le->buf[a + 1] == '{' ? 2 : 1);
    } else if (command_position(c, a)) {
        c->comp->mode = COMPLETE_COMMANDS;
        extra = shell_words(c, VTCON_WORDS_COMMANDS, &n);
    } else {
        c->comp->mode = COMPLETE_FILES;
    }
    c->comp->kingcon = 0;
    c->comp->no_cache = 0;
    c->comp->cold = c->next_cold;
    c->next_cold = 0;
    c->comp->extra_len = 0;
    if (extra && n > 0 && n <= COMPLETE_EXTRA) {
        CopyMem((APTR)extra, c->comp->extra, n);
        c->comp->extra_len = n;
    }
    copy_latin1(le, a, le->pos, c->comp->word, COMPLETE_MAX);
    c->comp_edits = c->edits;
    if (comp_start(c, c->comp))
        c->comp_busy = 1;
}

/* A shell is reading: an AmigaShell between commands (its CLI has no
 * command loaded), or the shell that told us its words (vsh, which runs as
 * a command). Any other program reading a line (Ask, C:Claude PLAIN, an
 * installer) gets its line without command colours (W31). */
static int task_is_shell(con *c, struct Task *t)
{
    struct CommandLineInterface *cli;
    if (!t)
        return 1; /* unknown: keep the old behaviour */
    if (t == c->words_owner)
        return 1;
    if (t->tc_Node.ln_Type != NT_PROCESS || !((struct Process *)t)->pr_CLI)
        return 0;
    cli = (struct CommandLineInterface *)BADDR(((struct Process *)t)->pr_CLI);
    return cli->cli_Module == 0;
}

/* Is the first word a command? Asked whenever it changes (the answer
 * colours it green or red, see le_set_command). */
static void check_command(con *c)
{
    unsigned char w[64];
    if (!c->reader_shell) {
        le_no_command(&c->le);
        return;
    }
    le_first_word(&c->le, w, sizeof(w));
    if (!w[0] || c->check_busy || !strcmp((const char *)w, c->checked))
        return;
    if (c->le.len && c->le.buf[0] == '/') {
        /* one of UP-Term's /commands: green, as a command the shell has */
        slash_cmd sc;
        char e[8];
        if (slash_parse((const char *)w, (int)strlen((const char *)w), &sc, e, sizeof(e)) != SLASH_NOT_OURS) {
            strcpy(c->checked, (const char *)w);
            le_set_command(&c->le, w, 1);
            return;
        }
    }
    {
        /* a word the shell knows (a function, a builtin): no lookup */
        long n;
        const char *list = shell_words(c, VTCON_WORDS_COMMANDS, &n);
        if (list && in_words(list, n, (const char *)w)) {
            strcpy(c->checked, (const char *)w);
            le_set_command(&c->le, w, 1);
            return;
        }
    }
    if (!ensure_worker(c, WORK_CHECK))
        return;
    copy_latin1(&c->le, 0, c->le.len, c->check->word, COMPLETE_MAX); /* then cut */
    {
        int i = 0;
        char *q = c->check->word;
        while (*q == ' ')
            q++;
        while (q[i] && q[i] != ' ')
            i++;
        memmove(c->check->word, q, i);
        c->check->word[i] = 0;
    }
    strcpy(c->checked, (const char *)w);
    c->check->mode = CHECK_COMMAND;
    if (comp_start(c, c->check))
        c->check_busy = 1;
}

/* W21 (owner 2026-10-08): grey text from a completion candidate when no
 * history line fits. Nothing here waits on the disk: a command word is
 * answered by the worker from the command cache (cold 0), a file word from
 * the listing of its directory, which the worker read once (volume known,
 * a budget of GHOST_ENTRIES names and GHOST_TICKS, no requester) and which
 * stays until a line is run or a word is completed; typing within the
 * directory is answered from that memory. One look-up at a time; a key
 * meanwhile asks again when the answer is in. */
static void ghost_show(con *c, unsigned long key, const char *tail, int n)
{
    if (n > 0 && !c->raw && c->w.t)
        le_ghost_offer(&c->le, key, (const unsigned char *)tail, n);
}

static void ghost_check(con *c)
{
    int from, kind, off;
    unsigned long key;
    char word[COMPLETE_MAX], tail[96];
    if (c->raw || !c->reader_shell || !c->w.t || c->ghost_busy || c->comp_busy || !c->le.suggest)
        return;
    if (!c->le.len || c->le.pos != c->le.len)
        return;
    if (!le_ghost_want(&c->le, &from, &kind, &key))
        return;
    if (!ensure_worker(c, WORK_GHOST))
        return;
    copy_latin1(&c->le, from, c->le.len, word, COMPLETE_MAX);
    if (kind == 2) {
        char dir[COMPLETE_MAX];
        off = cc_ghost_split(word, dir, sizeof(dir));
        if (c->gdir_ok && !strcmp(c->gdir, dir)) {
            ghost_show(c, key, tail, cc_ghost_tail(c->ghost->names, c->ghost->names_len, word + off,
                                                   tail, sizeof(tail)));
            return;
        }
        c->gdir_ok = 0;
        strcpy(c->gdir, dir);
        c->ghost->mode = COMPLETE_FILES;
        c->ghost->kingcon = 1; /* the suffixed, sorted list cc_ghost_tail reads */
        strcpy(c->ghost->word, dir);
    } else {
        c->ghost->mode = COMPLETE_COMMANDS;
        c->ghost->kingcon = 0;
        strcpy(c->ghost->word, word);
    }
    strcpy(c->gword, word);
    c->gkind = kind;
    c->gkey = key;
    c->ghost->show_info = 0;
    c->ghost->no_cache = 0;
    c->ghost->cold = 0; /* never wait for a command directory */
    c->ghost->ghost = 1;
    c->ghost->extra_len = 0;
    c->ghost->screen = 0;
    if (comp_start(c, c->ghost))
        c->ghost_busy = 1;
}

/* The look-up is back. */
static void ghost_answer(con *c, struct complete_req *q)
{
    char tail[96], dir[COMPLETE_MAX];
    int n = 0;
    c->ghost_busy = 0;
    if (!c->w.t || c->raw)
        return;
    if (c->gkind == 2) {
        c->gdir_ok = q->mode == COMPLETE_FILES; /* the listing, or nothing */
        if (c->gdir_ok)
            n = cc_ghost_tail(q->names, q->names_len, c->gword + cc_ghost_split(c->gword, dir, sizeof(dir)),
                              tail, sizeof(tail));
    } else if (q->matches)
        n = cc_ghost_from_add(q->add, tail, sizeof(tail));
    ghost_show(c, c->gkey, tail, n);
    ghost_check(c); /* a key came meanwhile */
}

/* W44: a key changed the first word as it is typed -- the word stays plain
 * and its colour waits for the keys to rest, counted on the frame clock
 * (command_wait), as /theme's list counts its rest; with no clock, at once. */
static void command_clock(con *c)
{
    if (c->le.cmd_rest_us <= 0)
        return;
    if (c->w.frame_open)
        vtwin_clock(&c->w);
    else
        le_command_now(&c->le);
}

/* The frame clock waited us: once the keys have rested, the word's colour
 * on screen (its cells only); still counting, the clock keeps running. */
static void command_wait(con *c, ULONG us)
{
    if (c->raw || !c->w.t) {
        c->le.cmd_rest_us = 0; /* no line being edited to colour */
        return;
    }
    if (!le_command_rested(&c->le, (long)us) && c->le.cmd_rest_us > 0)
        vtwin_clock(&c->w);
}

/* A history file the shell named (VTCON_HIST_FILE) is taken when the worker is idle (it reads the name), and the
 * list read from it again. */
static void hist_file_take(con *c)
{
    if (!c->hist_file_switch || c->hist_busy)
        return;
    if (c->hist_file)
        FreeVec(c->hist_file);
    c->hist_file = c->hist_file_next;
    c->hist_file_next = 0;
    c->hist_file_switch = 0;
    c->hist_reload = 0;
    le_hist_clear(&c->le);
    history_load(c);
}

/* The history file: loaded once when the window opens, then each entered
 * line appended (one worker at a time; lines queue meanwhile). */
static void history_next(con *c)
{
    int i;
    if (c->hist_busy || !c->hist_queue_len || !ensure_worker(c, WORK_HIST))
        return;
    for (i = 0; i < c->hist_queue_len && c->hist_queue[i] != '\n' && i < COMPLETE_MAX - 1; i++)
        c->hist->word[i] = c->hist_queue[i];
    c->hist->word[i] = 0;
    while (i < c->hist_queue_len && c->hist_queue[i] != '\n')
        i++;
    i++;
    memmove(c->hist_queue, c->hist_queue + i, c->hist_queue_len - i);
    c->hist_queue_len -= i;
    c->hist->mode = HISTORY_APPEND;
    c->hist->hist_file = c->hist_file ? c->hist_file : "";
    if (comp_start(c, c->hist))
        c->hist_busy = 1;
}

static void history_save(con *c, const unsigned char *line, int n)
{
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == ' '))
        n--;
    if (n <= 0 || c->hist_queue_len + n + 1 > (int)sizeof(c->hist_queue))
        return;
    CopyMem((APTR)line, c->hist_queue + c->hist_queue_len, n);
    c->hist_queue_len += n;
    c->hist_queue[c->hist_queue_len++] = '\n';
    history_next(c);
}

static void history_load(con *c)
{
    if (!ensure_worker(c, WORK_HIST) || c->hist_busy)
        return;
    c->hist->data = 0; /* the worker makes it at the file's size */
    c->hist->keep = c->hist_filesize > HISTORY_KEEP ? c->hist_filesize : HISTORY_KEEP;
    if (c->le.hist_max > c->hist->keep)
        c->hist->keep = c->le.hist_max;
    c->hist->data_max = c->hist->keep * 2 * 256;
    c->hist->mode = HISTORY_LOAD;
    c->hist->hist_file = c->hist_file ? c->hist_file : "";
    if (comp_start(c, c->hist))
        c->hist_busy = 1;
}

static void cooked_key(con *c, const vt_u8 *b, int n, long key, int mods);

static void type_text(con *c, const char *s)
{
    for (; *s; s++) {
        vt_u8 out[8];
        int k = vt_encode_key(c->w.t, (unsigned char)*s, 0, out);
        if (!c->raw && le_key(&c->le, (unsigned char)*s, 0, out, k)) {
            in_append(c, c->le.buf, c->le.len);
            le_reset(&c->le);
        }
    }
    if (!c->raw)
        le_command_now(&c->le); /* a completion, not typing: the word's colour at once */
}

static void kc_put(con *c, const char *name);
static void kc_tab(con *c, int mode);

/* W22: a command completion answered before every command directory was
 * cached (complete.c never makes a Tab wait for a directory to be read).
 * What the cached names share goes in, never the space or "/" that would
 * end the word, with no beep and no menu (they would judge from half a
 * list); when the warm-up has read the rest, the Tab is asked again --
 * unless a key came meanwhile. KingCON's window, list and cycle (several
 * names) work on what is cached, as they always did on KingCON's cache. */
static void partial_answer(con *c, struct complete_req *q)
{
    if (q->kingcon) {
        if (q->matches > 1) {
            kc_finish(c, q);
            return;
        }
        if (q->matches == 1)
            kc_put(c, q->common);
    } else if (q->add[0]) {
        type_text(c, q->add);
        check_command(c);
    }
    c->comp_partial = q->kingcon ? 2 : 1;
    c->partial_edits = c->edits;
    c->partial_gen = q->warm_gen;
    c->partial_now = complete_warm_wait(FindTask(0), 1UL << c->comp_port->mp_SigBit, q->warm_gen,
                                        c->path);
}

/* the warm-up ended (its signal is the completion port's): the Tab again,
 * now allowed to read a directory still missing (it ends there) */
static void partial_refine(con *c)
{
    int kind = c->comp_partial;
    if (!kind || (!c->partial_now && complete_warm_gen() == c->partial_gen))
        return;
    c->comp_partial = 0;
    c->partial_now = 0;
    complete_warm_forget(FindTask(0));
    if (c->edits != c->partial_edits || c->comp_busy || !c->w.t || c->raw)
        return; /* the line moved on */
    c->next_cold = 1;
    if (kind == 2)
        kc_tab(c, COMPLETE_COMMANDS);
    else
        start_completion(c);
}

static void finish_completion(con *c)
{
    struct complete_req *q;
    if (c->cd_gated) { /* a worker may have its DupLock now (comp_start) */
        c->cd_gated = 0;
        service_reads(c);
    }
    while ((q = (struct complete_req *)GetMsg(c->comp_port)) != 0) {
        if (q == c->hist) {
            c->hist_busy = 0;
            if (q->mode == HISTORY_LOAD && q->data) {
                long a = 0, i;
                for (i = 0; i < q->data_len; i++)
                    if (q->data[i] == '\n') {
                        le_hist_add(&c->le, (const unsigned char *)q->data + a, (int)(i - a));
                        a = i + 1;
                    }
                FreeVec(q->data);
                q->data = 0;
            }
            if (c->hist_file_switch)
                hist_file_take(c); /* the shell named another file meanwhile */
            else if (c->hist_reload) {
                c->hist_reload = 0;
                le_hist_clear(&c->le);
                history_load(c);   /* the list was made bigger: all the file's lines now */
            }
            history_next(c);
            continue;
        }
        if (q == c->ghost) {
            ghost_answer(c, q);
            continue;
        }
        if (q == c->splits) {
            c->splits_busy = 0; /* written or not: the next close tries again */
            if (q->data)
                FreeVec(q->data);
            q->data = 0;
            continue;
        }
        if (q == c->check) {
            c->check_busy = 0;
            if (!c->w.t)
                continue; /* the window closed (AUTO): no line to colour */
            if (!c->raw) {
                unsigned char w[64];
                int i;
                /* the answer is for the Latin-1 word; compare in the
                 * line's encoding, as le_set_command does */
                le_first_word(&c->le, w, sizeof(w));
                for (i = 0; c->checked[i] && w[i] == (unsigned char)c->checked[i]; i++)
                    ;
                if (!c->checked[i] && !w[i])
                    le_set_command(&c->le, w, q->matches);
            }
            check_command(c); /* the word may have changed meanwhile */
            continue;
        }
        c->comp_busy = 0;
        c->gdir_ok = 0; /* a completion: the directory's listing is read again */
        if (q->mode == CONFIG_SAVE) {
            if (q->matches && c->save_work) {
                FreeVec(c->conf); /* the staged table is the file's now: it becomes the window's */
                c->conf = c->save_work;
                c->save_work = 0;
            } else
                DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* not written: the old file stands */
            comp_data_done(c);
            continue;
        }
        if (q->mode == COMPLETE_THEME && c->tm && c->tm->asked >= 0) {
            /* an entry of /theme's list: its colours on the window */
            struct theme_menu *tm = c->tm;
            int got = tm->asked;
            tm->asked = -1;
            if (tm->end != LE_MENU_CANCEL && got == tm->m.sel) {
                tm->last = got;
                if (q->matches && c->w.t && theme_apply(c, q->data, q->data_len)) {
                    tm->shown = got;
                    copy_str(tm->shown_path, q->add, COMPLETE_MAX);
                }
            } /* else cancelled, or the bar moved on: no repaint for it */
            comp_data_done(c);
            if (tm->end)
                theme_menu_settle(c);
            else if (!tm->m.rest_us)
                theme_menu_read(c, tm->m.sel); /* moved and rested meanwhile */
            continue;
        }
        if (q->mode == COMPLETE_THEME) {
            int ok = 0;
            if (q->matches && c->w.t) {
                if ((ok = theme_apply(c, q->data, q->data_len)) != 0)
                    theme_keep(c, q->add);
            } else if (q->word[0])
                DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* "/theme NAME": no such theme */
            comp_data_done(c);
            style_save_got(c, ok);
            style_save_run(c);
            continue;
        }
        if (q->mode == COMPLETE_THEMES) {
            theme_menu_open(c, q);
            continue;
        }
        if (q->mode == COMPLETE_FONT) {
            /* Settings > Font...: the window in the chosen font, live */
            int ok = 0;
            if (q->matches && c->w.t && !(ok = vtwin_set_font(&c->w, q->add, (WORD)q->font_size)))
                DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* not fixed width, or gone */
            if (ok)
                slot_font_share(c);
            style_save_got(c, ok);
            style_save_run(c);
            continue;
        }
        c->menu_n = 0;
        if (!c->w.t)
            continue; /* the window closed (AUTO): the answer has no line */
        if (c->edits != c->comp_edits)
            continue; /* the line changed while it ran (rig: typed text got the
                       * answer for an older word): the answer is for no word now */
        if (q->partial && !q->cold && q->mode == COMPLETE_COMMANDS) { /* a refine is final */
            partial_answer(c, q);
            continue;
        }
        if (q->kingcon) {
            kc_finish(c, q);
            continue;
        }
        if (q->matches > 1 && q->names_len < COMPLETE_NAMES && menu_buf(c)) {
            CopyMem(q->names, c->menu, q->names_len);
            c->menu_len = q->names_len;
            c->menu_n = q->matches;
            c->menu_i = -1;
        }
        if (!q->add[0] && q->matches != 1) {
            DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* none, or several with no more in common */
            continue;
        }
        type_text(c, q->add);
        check_command(c); /* the completed word gets its colour */
        if (q->matches > 1)
            DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* completed as far as they agree */
    }
    partial_refine(c); /* a warm-up we waited for has ended */
    style_save_run(c); /* a look waiting for the worker */
}

/* name (Latin-1) in place of the word a completion is for, in the line's encoding */
static void put_word(con *c, const char *name)
{
    unsigned char enc[COMPLETE_MAX * 2];
    int n = 0;
    for (; *name && n < (int)sizeof(enc) - 3; name++)
        n += vt_encode_key(c->w.t, (unsigned char)*name, 0, enc + n);
    le_replace_word(&c->le, word_start(&c->le) < c->menu_start ? word_start(&c->le) : c->menu_start, enc, n);
}

/* The next Tab after a completion: show the menu, then cycle through it. */
static void menu_tab(con *c)
{
    if (c->tabs == 2) {
        le_show_list(&c->le, c->menu, c->menu_len);
        return;
    }
    {
        int k = 0, i;
        const char *name;
        c->menu_i = (c->menu_i + 1) % c->menu_n;
        for (i = 0; i < c->menu_i; i++)
            k += (int)strlen(c->menu + k) + 1;
        name = c->menu + k;
        put_word(c, name);
    }
}

/* V93: the shell's words for the marker it was sent (ACTION_VTCON_COMPLETE), or its arming. One word goes
 * in place of the word with a blank after it (not with VTCON_COMP_NOSPACE); several put in what they share
 * and are the menu of the next Tabs, as a completion of the console's own. */
static void comp_words(con *c, struct DosPacket *p)
{
    const char *w = (const char *)p->dp_Arg2;
    long len = p->dp_Arg3, k;
    int n = 0;
    char common[COMPLETE_MAX];
    if (p->dp_Arg4 & VTCON_COMP_ARM) {
        c->comp_armed = (struct Task *)p->dp_Port->mp_SigTask;
        return;
    }
    if (!c->marker_out)
        return;
    c->marker_out = c->comp_busy = 0;
    c->menu_n = 0;
    if (!c->w.t || c->raw || c->edits != c->comp_edits)
        return; /* the line moved on meanwhile */
    if (p->dp_Arg4 & VTCON_COMP_DEFAULT) {
        /* Not now: the shell waits in this packet, so the lookup would get no
         * current directory (comp_start's cd gate). Its next Read starts it. */
        cc_default_step(&c->comp_default, 1, 0, 1);
        return;
    }
    if (!w || len < 0)
        len = 0;
    if (len > COMPLETE_NAMES)
        len = COMPLETE_NAMES;
    while (len > 0 && w[len - 1])
        len--; /* whole words only */
    for (k = 0; k < len; k += (long)strlen(w + k) + 1)
        n++;
    if (!n) {
        DisplayBeep(c->w.win ? c->w.win->WScreen : 0);
        return;
    }
    cc_common_start(w, len, common, sizeof(common));
    put_word(c, common);
    if (n == 1) {
        if (!(p->dp_Arg4 & VTCON_COMP_NOSPACE))
            type_text(c, " ");
        return;
    }
    if (menu_buf(c)) {
        CopyMem((APTR)w, c->menu, len);
        c->menu_len = (int)len;
        c->menu_n = n;
        c->menu_i = -1;
    }
    DisplayBeep(c->w.win ? c->w.win->WScreen : 0);
}

/* ---- slash commands (ledger C1, handler/slash.c) ------------------------------- */

/* a = b + c + d, cut to cap */
static void cat3(char *a, int cap, const char *b, const char *c2, const char *d)
{
    copy_str(a, b, cap);
    if ((int)strlen(a) < cap - 1)
        copy_str(a + strlen(a), c2, cap - (int)strlen(a));
    if ((int)strlen(a) < cap - 1)
        copy_str(a + strlen(a), d, cap - (int)strlen(a));
}

/* RRGGBB or none into *rgb (VR_KEEP for none); 0 when neither */
static int slash_colour(const char *arg, ULONG *rgb)
{
    uc_u32 v;
    if (str_ieq(arg, "none")) {
        *rgb = VR_KEEP;
        return 1;
    }
    if (!upconf_hex6(arg, &v))
        return 0;
    *rgb = (ULONG)v;
    return 1;
}

/* A /command line: run it, and its answer into ans (one or more lines,
 * each ending "\n"). typed: from the line editor (the reader waits for the
 * line), not C:UPTerm's packet. 0 when the line is not one (the
 * program's), 1 done, 2 refused (ans says why). */
/* /setup: this window's settings the profile can hold, with where each value
 * came from (W46): the profile's, this window's (a /command since), or the
 * built-in default. */
/* a new copper refusal in the window (vr_set_copper only records it): said when the shell's line editor waits, so it
   stands under the banner, directly above the prompt (le_show_above); a later one moves the prompt down under it.
   shortcut: a window no cooked reader waits in keeps it unsaid (/setup shows the reason); say it there if asked */
static void copper_news(con *c)
{
    static char msg[80];
    int why;
    if (c->nreads <= 0 || h_raw(c))
        return;
    why = vr_copper_news(&c->w.r);
    if (!why)
        return;
    copy_str(msg, "[INFO] Copper colours off: ", sizeof(msg));
    strncat(msg, ca_why_text(why), sizeof(msg) - strlen(msg) - 1);
    le_show_above(&c->le, msg);
}

static void setup_text(con *c, char *ans, int cap)
{
    const char *p = c->conf && profile_exists(c->conf, c->profile) ? c->profile : 0;
    const char *base = upconf_window_profile(c->conf, c->profile);
    slash_row rows[11];
    const char *pv;
    char font[UC_MAX_VALUE], cop[128];
    int n = 0;
    rows[n].name = "profile";
    rows[n].value = base ? base : "(none)";
    rows[n].source = p ? "profile" : "default";
    n++;
    rows[n].name = "term";
    rows[n].value = c->term;
    pv = base ? upconf_str(c->conf, base, "term", 0) : 0;
    rows[n].source = slash_source(c->term, pv, "");
    n++;
    rows[n].name = "colors";
    rows[n].value = c->colors;
    pv = base ? upconf_str(c->conf, base, "colors", 0) : 0;
    rows[n].source = slash_source(c->colors, pv, "");
    n++;
    rows[n].name = "copper";
    if (!c->w.copper)
        rows[n].value = "off: copper-colours is off in the profile or Settings";
    else if (vr_copper_why(&c->w.r)) {
        copy_str(cop, "off: ", sizeof(cop));
        strncat(cop, ca_why_text(vr_copper_why(&c->w.r)), sizeof(cop) - strlen(cop) - 1);
        rows[n].value = cop;
    } else {
        copy_str(cop, "on, ", sizeof(cop));
        vr_copper_state(&c->w.r, cop + 4, (int)sizeof(cop) - 4);
        rows[n].value = cop;
    }
    rows[n].source = "this window";
    n++;
    copy_str(font, c->w.fontname, sizeof(font));
    rows[n].name = "font";
    rows[n].value = font;
    pv = base ? upconf_str(c->conf, base, "font", 0) : 0;
    rows[n].source = pv && !strcmp(pv, font) ? "profile" : font[0] ? "this window" : "default";
    n++;
    rows[n].name = "completion";
    rows[n].value = c->kingcon ? "kingcon" : "unix";
    pv = base ? upconf_str(c->conf, base, "completion", 0) : 0;
    rows[n].source = slash_source(rows[n].value, pv, "unix");
    n++;
    rows[n].name = "link-open";
    rows[n].value = c->link_open;
    pv = base ? upconf_str(c->conf, base, "link-open", 0) : 0;
    rows[n].source = slash_source(c->link_open, pv, "");
    n++;
    rows[n].name = "dither";
    rows[n].value = c->w.dither ? "on" : "off";
    pv = base ? upconf_str(c->conf, base, "dither", 0) : 0;
    rows[n].source = slash_source(rows[n].value, pv, "on");
    n++;
    rows[n].name = "outline-antialias";
    rows[n].value = c->w.outline_aa ? "on" : "off";
    pv = base ? upconf_str(c->conf, base, "outline-antialias", 0) : 0;
    rows[n].source = slash_source(rows[n].value, pv, "on");
    n++;
    rows[n].name = "padding-color";
    rows[n].value = c->w.pad_extend ? "extend" : "background";
    pv = base ? upconf_str(c->conf, base, "padding-color", 0) : 0;
    rows[n].source = slash_source(rows[n].value, pv, "background");
    n++;
    rows[n].name = "scroll-mode";
    rows[n].value = c->w.scroll_pages ? "pages" : "lines";
    pv = base ? upconf_str(c->conf, base, "scroll-mode", 0) : 0;
    rows[n].source = slash_source(rows[n].value, pv, "lines");
    n++;
    slash_setup_text(rows, n, ans, cap);
}

/* A slash command's answer on the window, a line at a time (typed /help,
 * and Help > Slash commands, which runs the same /help) */
static void answer_print(con *c, const char *ans)
{
    int i, k = 0;
    char crlf[2];
    crlf[0] = '\r';
    crlf[1] = '\n';
    for (i = 0; ans[i]; i++)
        if (ans[i] == '\n') {
            output(c, (const vt_u8 *)ans + k, i - k);
            output(c, (const vt_u8 *)crlf, 2);
            k = i + 1;
        }
}

static int slash_run(con *c, const char *line, int len, char *ans, int cap, int typed)
{
    slash_cmd cmd;
    char err[160];
    int r = slash_parse(line, len, &cmd, err, sizeof(err)), m;
    const char *name;
    ULONG rgb;
    if (r == SLASH_NOT_OURS)
        return 0;
    ans[0] = 0;
    if (r == SLASH_ERROR) {
        cat3(ans, cap, err, "\n", "");
        return 2;
    }
    name = cmd.def->name;
    cat3(ans, cap, name, ": ", cmd.arg[0] ? cmd.arg : "done");
    cat3(ans + strlen(ans), cap - (int)strlen(ans), "\n", "", "");
    switch (cmd.id) {
    case SLASH_HELP:
        if (slash_help(cmd.arg, ans, cap) < 0) {
            cat3(ans, cap, "help: no command ", cmd.arg, "\n");
            return 2;
        }
        return 1;
    case SLASH_SCROLLBACK: {
        long n = 0;
        const char *p = cmd.arg;
        if (!str_ieq(p, "none")) {
            for (; *p >= '0' && *p <= '9' && n < 100000L; p++)
                n = n * 10 + (*p - '0');
            if (*p || !n) {
                cat3(ans, cap, name, ": LINES | none", "\n");
                return 2;
            }
        }
        if (!vtwin_set_scrollback(&c->w, (int)n)) {
            cat3(ans, cap, name, ": no memory for that many", "\n");
            return 2;
        }
        return 1;
    }
    case SLASH_FONT:
        if (!cmd.arg[0]) {
            font_ask(c);
            cat3(ans, cap, "", "", "");
            return 1;
        }
        {
            char fname[40];
            WORD size = 0;
            parse_font(cmd.arg, fname, sizeof(fname), &size);
            if (!vtwin_set_font(&c->w, fname, size)) {
                cat3(ans, cap, name, ": no fixed-width font ", "by that name and size\n");
                return 2;
            }
            slot_font_share(c);
            c->font_spec = 1;
        }
        return 1;
    case SLASH_FALLBACK:
        copy_str(c->w.fallback, str_ieq(cmd.arg, "none") ? "" : cmd.arg, sizeof(c->w.fallback));
        vtwin_apply_settings(&c->w);
        if (c->w.fallback[0] && !c->w.outline) {
            cat3(ans, cap, name, ": no TrueType font by that name (FONTS:", "<name>.ttf or <name>.otag)\n");
            return 2;
        }
        return 1;
    case SLASH_FG: case SLASH_BG: case SLASH_CURSOR_COLOR: case SLASH_SEL_FG: case SLASH_SEL_BG:
        if (!slash_colour(cmd.arg, &rgb)) {
            cat3(ans, cap, name, ": RRGGBB | none", "\n");
            return 2;
        }
        if (cmd.id == SLASH_FG)
            c->w.fg_rgb = rgb;
        else if (cmd.id == SLASH_BG)
            c->w.bg_rgb = rgb;
        else if (cmd.id == SLASH_CURSOR_COLOR)
            c->w.cursor_rgb = rgb;
        else if (cmd.id == SLASH_SEL_FG)
            c->w.sel_fg_rgb = rgb;
        else
            c->w.sel_bg_rgb = rgb;
        vtwin_apply_settings(&c->w);
        return 1;
    case SLASH_KC_MODE:
        kc_cyc_end(c);
        c->kc_style = le_kc_fncmode(cmd.arg);
        break;
    case SLASH_LINK_OPEN:
        /* this window's, until Save settings to profile keeps it */
        copy_str(c->link_open, str_ieq(cmd.arg, "none") ? "" : cmd.arg, sizeof(c->link_open));
        return 1;
    case SLASH_TERM:
        if (str_ieq(cmd.arg, "none"))
            c->term[0] = 0;
        else if (slash_term_ok(cmd.arg))
            copy_str(c->term, cmd.arg, sizeof(c->term));
        else {
            cat3(ans, cap, name, ": NAME | none (letters, digits, . _ + -)", "\n");
            return 2;
        }
        cat3(ans, cap, name, ": the next command vsh starts sees it", "\n");
        return 1;
    case SLASH_COLORS:
        if (str_ieq(cmd.arg, "none"))
            c->colors[0] = 0;
        else if (slash_colors_ok(cmd.arg))
            copy_str(c->colors, cmd.arg, sizeof(c->colors));
        else {
            cat3(ans, cap, name, ": rgb | 256 | 16 | none", "\n");
            return 2;
        }
        cat3(ans, cap, name, ": the next command vsh starts sees it", "\n");
        return 1;
    case SLASH_SETUP:
        setup_text(c, ans, cap);
        return 1;
    case SLASH_STATE:
        /* this process's block: the host's own, or the tab's copy the host pushed (stat_push) */
        if (!c->is_tab)
            stat_fill(c);
        c->st.scrollback = vtwin_scrollback_size(&c->w); /* this pane's own, after the NS4.3 cap */
        c->st.font_size = c->w.font ? c->w.font->tf_YSize : 0; /* this window's own, never the host's copy */
        c->st.outline_own = (long)vo_own(c->w.outline);
        c->st.outline_aa = (long)c->w.r.n_aa;
        return slash_state_text(&c->st, cmd.arg, ans, cap) < 0 ? 2 : 1;
    case SLASH_SCREEN_TEXT: {
        /* the rows as they stand, with no selection and no clipboard (RIG-QUIET-READ): the file is
         * written whole and closed before the answer, so the sender reads it at once */
        long need = c->w.t ? vt_screen_text(c->w.t, 0, 0) : -1;
        char *buf = need >= 0 ? (char *)AllocVec((ULONG)need + 1, MEMF_ANY) : 0;
        long done = 0;
        if (buf) { /* the rows are read here; the file is written on a worker */
            vt_screen_text(c->w.t, buf, need + 1);
            done = file_write(cmd.arg, buf, need, 0);
        }
        if (buf)
            FreeVec(buf);
        if (!done) {
            cat3(ans, cap, name, ": cannot write ", cmd.arg);
            return 2;
        }
        ans[0] = 0;
        return 1;
    }
    case SLASH_THEME:
        if (!cmd.arg[0] && typed) {
            /* the themes under the line, chosen with the keys (W30); the
             * reader's empty line waits until the list closes */
            c->comp_edits = c->edits;
            if (!theme_req(c, COMPLETE_THEMES, "")) {
                cat3(ans, cap, name, ": busy, try again", "\n");
                return 2;
            }
            c->line_held = 1;
            ans[0] = 0;
            return 1;
        }
        theme_ask(c, cmd.arg);
        if (!cmd.arg[0])
            ans[0] = 0; /* the requester answers (C:UPTerm /theme) */
        return 1;
    case SLASH_PROFILE: {
        const char *names[UC_MAX_PROFILES + 1];
        int np = c->conf ? upconf_profiles(c->conf, names) : 0, k;
        for (k = 0; k < np && !str_ieq(names[k], cmd.arg); k++)
            ;
        if (k == np) {
            cat3(ans, cap, name, ": no profile ", cmd.arg);
            cat3(ans + strlen(ans), cap - (int)strlen(ans), "\n", "", "");
            return 2;
        }
        cmd.id = MENU_SET_PROFILE0 + k;
        break;
    }
    case SLASH_SIZE: {
        long cols = 0, rows = 0;
        int ok;
        const char *p = cmd.arg;
        for (; *p >= '0' && *p <= '9'; p++)
            cols = cols * 10 + (*p - '0');
        if (*p == 'x' || *p == 'X')
            for (p++; *p >= '0' && *p <= '9'; p++)
                rows = rows * 10 + (*p - '0');
        if (*p || cols < 2 || rows < 1 || cols > 400 || rows > 200) {
            cat3(ans, cap, name, ": COLSxROWS, e.g. 80x24", "\n");
            return 2;
        }
        ok = vtwin_set_size(&c->w, (int)cols, (int)rows);
        if (!ok) {
            cat3(ans, cap, name, ": the screen is too small for it (no font size gives that grid)", "\n");
            return 2;
        }
        return 1;
    }
    case SLASH_ASK: /* the ai-agent preference's agent in a new tab (MENU_AGENT), started on the task */
        tab_command_arg(c, MENU_AGENT, cmd.arg);
        return 1;
    case SLASH_FIND:
        if (!vtwin_find(&c->w, cmd.arg[0] ? cmd.arg : 0)) {
            cat3(ans, cap, name, ": not found", "\n");
            return 2;
        }
        return 1;
    default:
        break;
    }
    if (cmd.id == MENU_TAB_CLOSE && cmd.index) {
        if (!c->is_tab)
            stat_fill(c);
        if (cmd.index > c->st.tabs) {
            cat3(ans, cap, name, ": no such tab", "\n");
            return 2;
        }
        tab_command(c, MENU_TAB_CLOSE0 + cmd.index);
        return 1;
    }
    if (cmd.id == MENU_TAB_NEW) {
        /* the answer names the new tab's number (the next free place; the host adds it last), which the caller
         * keeps to close exactly this tab: "tab: new 3". A tab reads the host's pushed count (stat_push). */
        char num[2];
        if (!c->is_tab)
            stat_fill(c);
        if (c->st.tabs >= TAB_MAX) {
            cat3(ans, cap, name, ": no room for another tab", "\n");
            return 2;
        }
        num[0] = (char)('0' + c->st.tabs + 1);
        num[1] = 0;
        tab_command(c, MENU_TAB_NEW);
        cat3(ans, cap, "tab: new ", num, "\n");
        return 1;
    }
    if (cmd.id == SLASH_KC_MODE)
        m = 2;
    else
        m = menu_run(c, cmd.id, cmd.on);
    if (m == 2 && c->w.win) {
        menu_remove(c, c->w.win); /* the menus' checkmarks follow */
        menu_add(c, c->w.win);
    }
    if (cmd.id == MENU_SET_SAVE || cmd.id == MENU_PREFS)
        ans[0] = 0; /* their own requester / window answers */
    return 1;
}

/* Tab on a /command line: the table's names and values, as the Shell's
 * completion offers files (Tab again lists them, then cycles). 0 when the
 * line is not a command line. */
static int slash_tab(con *c)
{
    le_line *le = &c->le;
    char line[256], add[COMPLETE_MAX], *names;
    const char *profiles[UC_MAX_PROFILES + 1];
    int np = c->conf ? upconf_profiles(c->conf, profiles) : 0;
    int n, from, i, len, common, typed;
    len = copy_latin1(le, 0, le->pos, line, sizeof(line));
    /* the handler's stack is small: the candidates on the heap */
    if (!(names = (char *)AllocVec(COMPLETE_NAMES, MEMF_ANY)))
        return 0;
    n = slash_complete(line, len, profiles, np, names, COMPLETE_NAMES, &from);
    if (n <= 0) {
        FreeVec(names);
        return 0; /* not a command line, or nothing fits: the Shell's completion */
    }
    /* what all candidates agree on past what is typed */
    typed = len - from;
    common = (int)strlen(names);
    {
        int k = 0;
        for (i = 0; i < n; i++) {
            const char *nm = names + k;
            int j = 0;
            while (j < common && nm[j] == names[j])
                j++;
            common = j;
            k += (int)strlen(nm) + 1;
        }
    }
    add[0] = 0;
    if (common > typed)
        copy_str(add, names + typed, common - typed + 1);
    if (n == 1 && (int)strlen(add) < COMPLETE_MAX - 1)
        strcat(add, " ");
    c->menu_n = 0;
    if (n > 1 && menu_buf(c)) {
        int k = 0;
        for (i = 0; i < n; i++)
            k += (int)strlen(names + k) + 1;
        CopyMem(names, c->menu, k);
        c->menu_len = k;
        c->menu_n = n;
        c->menu_i = -1;
        c->menu_start = from;
    }
    FreeVec(names);
    if (add[0])
        type_text(c, add);
    else if (n > 1)
        DisplayBeep(c->w.win ? c->w.win->WScreen : 0); /* several, nothing more in common */
    return 1;
}

/* A shell armed this window: the one that sent its words (ACTION_VTCON_WORDS, vsh before each prompt), while it
 * runs. Its words are the console's state of "a shell is attached" already (shell_words). */
static int shell_armed(con *c)
{
    int alive;
    Forbid();
    alive = c->words_owner && task_alive(c->words_owner);
    Permit();
    return alive;
}

/* The oldest waiting Read is a program's, not the armed shell's own (its prompt). */
static int program_reads(con *c)
{
    int k = next_read(c);
    struct DosPacket *p = k >= 0 ? c->reads[k] : 0;
    return p && p->dp_Port && (struct Task *)p->dp_Port->mp_SigTask != c->words_owner;
}

static void cooked_key(con *c, const vt_u8 *b, int n, long key, int mods)
{
    if (c->tm && c->tm->m.open) {
        theme_menu_key(c, b, n, key, mods); /* /theme's list has the keys */
        return;
    }
    sel_close(c); /* typing in the console ends a selection, as any key ends KingCON's */
    if (c->kc_cyc && kc_cyc_key(c, b, n, key, mods))
        return;   /* Tab, Shift+Tab, Alt+Tab or Ctrl+S inside a cycle */
    kc_cyc_end(c); /* any other key ends it */
    if (c->medium) {
        /* V47 medium mode (SetMode 2, the 3.2 Shell): TAB, Shift+TAB, Up and
         * Down go to the reader at once as CSI code;length;cursor+1 U and the
         * line -- codes 12, 13, 2, 3 (measured on 3.2.3 with the ROM
         * con-handler: "abcd" with the cursor two left gives 12;4;3U abcd).
         * The Shell answers with ACTION_FORCE (the line it made); it keeps
         * the history, so Up and Down are its. */
        vt_u8 rep[LE_MEDIUM_MAX];
        int rn = le_medium_report(&c->le, key, mods, rep);
        if (rn) {
            in_append(c, rep, rn);
            in_append(c, c->le.buf, c->le.len);
            return;
        }
    }
    if (key == VT_KEY_TAB && !mods && c->le.len && c->le.buf[0] == '/') {
        c->tabs++;
        if (c->tabs >= 2 && c->menu_n > 1) {
            menu_tab(c);
            return;
        }
        if (slash_tab(c))
            return;
        c->tabs = 0; /* a path: the Shell's completion */
    }
    if (c->kingcon && key == VT_KEY_TAB) {
        kc_tab(c, (mods & VT_MOD_SHIFT) ? COMPLETE_DEVICES
                  : (mods & (VTWIN_MOD_ALTKEY | VT_MOD_ALT)) ? COMPLETE_COMMANDS : COMPLETE_FILES);
        return;
    }
    if (key == VT_KEY_TAB) {
        c->tabs++;
        le_tab_key(&c->le); /* a ghost shown now is the Tab's: Return may take it */
        if (c->tabs >= 2 && c->menu_n > 1)
            menu_tab(c);
        else
            start_completion(c);
        return;
    }
    c->tabs = 0;
    c->menu_n = 0;
    c->edits++;
    if (!key && n == 1 && b[0] == 0x1C) { /* Ctrl-\: end of file */
        c->eof = 1;
        return;
    }
    if (le_key(&c->le, key ? key : (n ? (long)b[0] : 0), mods, b, n)) {
        char line[256], *ans = 0;
        int l = copy_latin1(&c->le, 0, c->le.len, line, sizeof(line));
        if (le_hist_wants(&c->le))
            history_save(c, c->le.buf, c->le.len);
        /* the answer (the help is long) on the heap: the stack is small, and
         * a static would be every window's (one code, many processes) */
        if (l > 1 && line[0] == '/' && line[1] >= 'a' && line[1] <= 'z' &&
            (ans = (char *)AllocVec(4096, MEMF_ANY)) != 0 && slash_run(c, line, l, ans, 4096, 1)) {
            slash_typed_note(c, line, l);
            /* UP-Term's: its answer on screen, and an empty line for the
             * reader -- a shell shows a fresh prompt */
            le_reset(&c->le);
            answer_print(c, ans);
            FreeVec(ans);
            if (!c->line_held)
                in_append(c, (const vt_u8 *)"\n", 1); /* else when /theme's list closes */
            c->checked[0] = 0;
            c->gdir_ok = 0;
            return;
        }
        if (ans)
            FreeVec(ans);
        in_append(c, c->le.buf, c->le.len);
        le_reset(&c->le);
        c->checked[0] = 0;
        c->gdir_ok = 0; /* the line may have changed a directory or its contents */
        return;
    }
    check_command(c);
    command_clock(c); /* a word being typed: its colour when the keys rest */
    ghost_check(c);
}

/* ---- keyboard ------------------------------------------------------------------- */

static void send_break(con *c, ULONG sig)
{
#ifdef VTCON_DEBUG
    struct Task *t = brk_send(&c->brk, sig);
    DBG("break to", (long)sig, (long)t);
#else
    brk_send(&c->brk, sig);
#endif
}

static void cooked_key(con *c, const vt_u8 *b, int n, long key, int mods);

/* A reader asks for input now: a Read or a WAIT_CHAR waits. */
static int reader_waits(con *c)
{
    return c->nreads > 0 || c->waitchar.n > 0;
}

/* A key for the cooked line editor while no reader asks waits in c->ahead,
 * unechoed (le_ahead_key): 1 when it waits (or was dropped, the queue full). */
static int ahead_hold(con *c, const vt_u8 *b, int n, long key, int mods)
{
    int r = le_ahead_key(&c->ahead, reader_waits(c), b, n, key, mods);
    if (r == LE_AHEAD_FULL)
        DisplayBeep(c->w.win ? c->w.win->WScreen : 0);
    return r != LE_AHEAD_NOW;
}

static void key_in(con *c, const vt_u8 *out, int n, long key, int mods);

/* A reader asks (a Read, a WAIT_CHAR, FIONREAD): the keys that waited for it
 * go to the line editor, until a line is finished for it -- the keys after
 * that are the next line's, typed after the reader's next prompt. */
static void ahead_feed(con *c)
{
    vt_u8 b[64];
    int n, mods;
    long key;
    while (!tty_active(c) && le_ahead_next(&c->ahead, !c->raw && (line_end(c) || c->eof), b, &n, &key, &mods)) {
        int r0 = c->nreads, w0 = c->waitchar.n;
        key_in(c, b, n, key, mods);
        if (c->nreads != r0 || c->waitchar.n != w0)
            break; /* the key answered the reader */
    }
}

/* A typed key, encoded by the window (vtwin_key): the break keys, the
 * line discipline, the line editor or the raw stream. */
static void typed(con *c, const vt_u8 *out, int n, long key, int mods)
{
    if (rip_busy(c)) { /* a RIP transfer owns the stream */
        rip_key(c, out, n);
        return;
    }
    if (tty_active(c)) {
        /* a Unix program's terminal: the line discipline takes the key (ISIG
         * makes ^C a break, ^\\ and ^Z signals; the rest is input) */
        DBG("tty key", out[0], (long)((c->ld.t.c_lflag & LD_ISIG) ? c->ld.t.c_cc[LD_VSUSP] : -1));
        to_tty(c, out, n);
        return;
    }
    /* the break keys act at once (Ctrl-D waits its turn: what it does
     * depends on the line before it); the line editor's keys wait for a
     * reader (ahead_hold); raw mode's go to the program at once, behind
     * any that still wait */
    if ((!c->raw || le_ahead_any(&c->ahead)) && !(n == 1 && !key && (out[0] == 0x03 || out[0] == 0x05 || out[0] == 0x06 ||
                                        out[0] == 0x1A || out[0] == 0x1C)) &&
        ahead_hold(c, out, n, key, mods))
        return;
    key_in(c, out, n, key, mods);
}

/* A key for the line editor or the raw stream, in its turn. */
static void key_in(con *c, const vt_u8 *out, int n, long key, int mods)
{
    /* Break keys: Ctrl-C..F signal the opener in cooked mode (and Amiga raw
     * mode); an xterm window in raw mode sends the byte only, as a Unix tty
     * without ISIG does. ^\ and ^Z are the CTRL_E and CTRL_F breaks too, as
     * in termios mode (VQUIT, VSUSP): a shell running a job that never set
     * termios still hears the suspend key (vsh S8). */
    /* KingCON: Ctrl+D on a line with text lists the word's directory (on
     * an empty line it stays the break) */
    if (c->kingcon && !c->raw && n == 1 && !key && out[0] == 0x04 && c->le.len > 0) {
        sel_close(c);
        kc_tab(c, -1);
        service_reads(c);
        return;
    }
    if (!c->raw && n == 1 && !key && out[0] == 0x04) {
        /* Ctrl-D, before its break: a Unix terminal's end of file for a program a shell runs (le_ctrl_d); at the
         * shell's own prompt, in the AmigaShell and in a window no shell armed it stays the CTRL_D break */
        int act = le_ctrl_d(shell_armed(c), program_reads(c), c->le.len);
        if (act != LE_CTRLD_KEY) {
            sel_close(c);
            if (act == LE_CTRLD_EOF)
                c->eof = 1;
            else {
                in_append(c, c->le.buf, c->le.len); /* the text so far, no newline */
                le_reset(&c->le);
                c->checked[0] = 0;
            }
            service_reads(c);
            return;
        }
    }
    if (n == 1 && !key) {
        int bit, act = le_break_key(c->raw, c->w.pers == VT_XTERM, out[0], &bit);
        if (act != LE_BRK_NONE) {
            if (bit == SIGBREAKB_CTRL_C)
                le_ahead_clear(&c->ahead); /* an interrupt flushes what was typed ahead, as a tty's does */
            send_break(c, 1UL << bit);
            if (act == LE_BRK_ONLY)
                return;
        }
    }
    if (c->raw) {
        in_append(c, out, n);
    } else {
        cooked_key(c, out, n, key, mods);
    }
    service_reads(c);
}

/* ---- KingCON completion ------------------------------------------------------------ */

/* completion = kingcon (thoughts/shared/research/2026-10-02_kingcon-completion.md,
 * after KingCON by David Larsson; no code of it is used). Tab completes file
 * names wherever the word is (a word that finds none tries device names),
 * Shift+Tab devices, volumes and assigns, Alt+Tab commands, Ctrl+D on a line
 * with text lists the word's directory. One match goes in with its suffix;
 * several open a "Select ..." window: Tab / Shift+Tab / cursor keys move
 * (wrapping), Return or a double-click takes the name, Escape or Cancel
 * leaves the line as it was. The scan is complete.c's, in its worker. */

/* mode: enum complete_mode, or -1 for Ctrl+D's listing */
static void kc_tab(con *c, int mode)
{
    le_line *le = &c->le;
    long n = 0;
    const char *extra = 0;
    int a, q;
    if (c->comp_busy || !ensure_worker(c, WORK_COMP))
        return;
    a = le_kc_word(le, &q);
    c->kc_start = a;
    c->kc_quote = q;
    c->kc_list = mode < 0;
    copy_latin1(le, a, le->pos, c->comp->word, COMPLETE_MAX);
    if (c->kc_list) {
        /* the directory the word names: its contents */
        int l = (int)strlen(c->comp->word);
        if (l && c->comp->word[l - 1] != '/' && c->comp->word[l - 1] != ':' && l < COMPLETE_MAX - 1)
            strcpy(c->comp->word + l, "/");
        mode = COMPLETE_FILES;
    }
    if (mode == COMPLETE_COMMANDS)
        extra = shell_words(c, VTCON_WORDS_COMMANDS, &n);
    /* Tab on an empty word, window style: KingCON's file requester */
    if (mode == COMPLETE_FILES && !c->kc_list && a == le->pos && (c->kc_style & LE_KC_WINDOW) &&
        c->w.win) {
        mode = COMPLETE_ASL;
        c->comp->screen = c->w.win->WScreen;
    }
    c->comp->mode = mode;
    c->comp->kingcon = 1;
    c->comp->show_info = c->kc_info;
    c->comp->no_cache = !c->kc_cache;
    c->comp->cold = c->next_cold;
    c->next_cold = 0;
    c->comp->extra_len = 0;
    if (extra && n > 0 && n <= COMPLETE_EXTRA) {
        CopyMem((APTR)extra, c->comp->extra, n);
        c->comp->extra_len = n;
    }
    c->comp_edits = c->edits;
    if (comp_start(c, c->comp))
        c->comp_busy = 1;
}

/* One entry (Latin-1, with its suffix) into the line, KingCON's way. */
static void kc_put(con *c, const char *name)
{
    unsigned char enc[COMPLETE_MAX * 2];
    int n = 0;
    for (; *name && n < (int)sizeof(enc) - 4; name++)
        n += vt_encode_key(c->w.t, (unsigned char)*name, 0, enc + n);
    le_kc_insert(&c->le, c->kc_start, c->kc_quote, enc, n);
    check_command(c); /* a completed first word gets its colour */
}

static int sel_open(con *c, const char *names, long len, int count, int mode);

static void kc_beep(con *c)
{
    if (!(c->kc_style & LE_KC_SILENT))
        DisplayBeep(c->w.win ? c->w.win->WScreen : 0);
}

static void kc_cyc_end(con *c)
{
    if (c->kc_cyc_names)
        FreeVec(c->kc_cyc_names);
    c->kc_cyc_names = 0;
    c->kc_cyc = c->kc_cyc_window = 0;
}

/* Keep the entries and the line as it is now, for an inline cycle. */
static int kc_cyc_begin(con *c, struct complete_req *q)
{
    kc_cyc_end(c);
    if (!c->kc_snap && !(c->kc_snap = (unsigned char *)AllocVec(LE_MAX, MEMF_ANY)))
        return 0;
    if (!(c->kc_cyc_names = (char *)AllocVec(q->names_len + 1, MEMF_ANY)))
        return 0;
    CopyMem(q->names, c->kc_cyc_names, q->names_len);
    c->kc_cyc_names[q->names_len] = 0;
    c->kc_cyc_len = q->names_len;
    c->kc_cyc_n = q->matches;
    c->kc_cyc_mode = q->mode;
    CopyMem(c->le.buf, c->kc_snap, c->le.pos);
    c->kc_snap_pos = c->le.pos;
    c->kc_cyc_i = -1;
    c->kc_cyc = 1;
    return 1;
}

/* Entry i of the cycle in place of the word (both ends wrap). */
static void kc_cyc_put(con *c, int i)
{
    unsigned char enc[COMPLETE_MAX * 2];
    const char *name = c->kc_cyc_names;
    int k, n = 0;
    c->kc_cyc_i = i = (i % c->kc_cyc_n + c->kc_cyc_n) % c->kc_cyc_n;
    for (k = 0; k < i; k++)
        name += strlen(name) + 1;
    for (; *name && n < (int)sizeof(enc) - 4; name++)
        n += vt_encode_key(c->w.t, (unsigned char)*name, 0, enc + n);
    le_kc_redo(&c->le, c->kc_snap, c->kc_snap_pos, c->kc_start, c->kc_quote, enc, n);
    c->edits++;
    c->comp_edits = c->edits; /* the window, if one opens now, is for this line */
    check_command(c);
}

/* A key while a cycle runs: Tab next, Shift+Tab previous, Alt+Tab the
 * current again, Ctrl+S (or Tab when C armed the window) the window.
 * 0: not one of them (the cycle ends). */
static int kc_cyc_key(con *c, const vt_u8 *b, int n, long key, int mods)
{
    if ((key == VT_KEY_TAB && c->kc_cyc_window) || (!key && n == 1 && b[0] == 0x13)) {
        int ok = sel_open(c, c->kc_cyc_names, c->kc_cyc_len, c->kc_cyc_n, c->kc_cyc_mode);
        kc_cyc_end(c);
        if (!ok)
            kc_beep(c);
        return 1;
    }
    if (key != VT_KEY_TAB)
        return 0;
    if (mods & (VTWIN_MOD_ALTKEY | VT_MOD_ALT)) {
        if (c->kc_cyc_i >= 0)
            kc_cyc_put(c, c->kc_cyc_i);
        return 1;
    }
    if (mods & VT_MOD_SHIFT)
        kc_cyc_put(c, c->kc_cyc_i < 0 ? c->kc_cyc_n - 1 : c->kc_cyc_i - 1);
    else
        kc_cyc_put(c, c->kc_cyc_i + 1);
    return 1;
}

/* The Complete menu's Filename / Command / Device: as the keys, in a
 * cooked line (a raw stream has no line to complete). */
static void kc_menu(con *c, int mode)
{
    if (c->raw || tty_active(c))
        return;
    sel_close(c);
    kc_cyc_end(c);
    kc_tab(c, mode);
}

/* The typed part the names were matched against: after the word's last
 * '/' or ':' (a device word: all of it). */
static int kc_typed_len(const struct complete_req *q)
{
    const char *w = q->word, *p;
    if (q->mode == COMPLETE_DEVICES)
        return (int)strlen(w);
    for (p = w; *p; p++)
        if (*p == '/' || *p == ':')
            w = p + 1;
    return (int)strlen(w);
}

static void kc_finish(con *c, struct complete_req *q)
{
    int style = c->kc_style;
    if (c->kc_list) {
        /* Ctrl+D: the names under the line, then the prompt and the line */
        if (q->matches)
            le_kc_show_list(&c->le, q->names, q->names_len);
        else
            kc_beep(c);
        return;
    }
    if (q->mode == COMPLETE_ASL) {
        if (q->matches)
            kc_put(c, q->add);
        return; /* cancelled: nothing, as KingCON */
    }
    if (!q->matches) {
        kc_beep(c);
        return;
    }
    if (q->matches == 1) {
        kc_put(c, q->names);
        return;
    }
    if ((style & LE_KC_COMMON) && (int)strlen(q->common) > kc_typed_len(q)) {
        /* C: the part all names share first; W or B then arm the cycle */
        int armed = (style & (LE_KC_WINDOW | LE_KC_CYCLE)) && kc_cyc_begin(c, q);
        if (armed)
            c->kc_cyc_window = (style & LE_KC_WINDOW) != 0;
        kc_put(c, q->common);
        if (armed) {
            c->edits++;
            c->comp_edits = c->edits;
        }
        return;
    }
    if (style & LE_KC_WINDOW) {
        if (!sel_open(c, q->names, q->names_len, q->matches, q->mode))
            kc_beep(c);
        return;
    }
    if (style & LE_KC_LIST)
        le_kc_show_list(&c->le, q->names, q->names_len); /* L: the list, before a cycle's first step */
    if ((style & LE_KC_CYCLE) && kc_cyc_begin(c, q))
        kc_cyc_put(c, 0);
}

#define SEL_ROWS 12              /* names the list shows at once */
#define SEL_W    300             /* its width in pixels (KingCON's window is about this) */
#define SEL_PAD  6

/* Closed the find prompt's way: the port is ours, not Intuition's. */
static void sel_close(con *c)
{
    if (c->sel_win) {
        struct Window *w = c->sel_win;
        struct Node *n, *next;
        Forbid();
        for (n = c->sel_port->mp_MsgList.lh_Head; (next = n->ln_Succ) != 0; n = next)
            if (((struct IntuiMessage *)n)->IDCMPWindow == w) {
                Remove(n);
                ReplyMsg((struct Message *)n);
            }
        w->UserPort = 0;
        ModifyIDCMP(w, 0);
        Permit();
        CloseWindow(w);
        c->sel_win = 0;
    }
    if (c->sel_glist) {
        FreeGadgets(c->sel_glist);
        c->sel_glist = 0;
        c->sel_lv = 0;
    }
    if (c->sel_vi) {
        FreeVisualInfo(c->sel_vi);
        c->sel_vi = 0;
    }
    if (c->sel_nodes) {
        FreeVec(c->sel_nodes);
        c->sel_nodes = 0;
    }
    if (c->sel_names) {
        FreeVec(c->sel_names);
        c->sel_names = 0;
    }
    if (c->sel_port) {
        DeleteMsgPort(c->sel_port);
        c->sel_port = 0;
    }
    c->sel_n = 0;
}

static void sel_move(con *c, int to)
{
    if (!c->sel_n)
        return;
    c->sel_i = (to % c->sel_n + c->sel_n) % c->sel_n; /* both ends wrap */
    GT_SetGadgetAttrs(c->sel_lv, c->sel_win, 0, GTLV_Selected, (ULONG)c->sel_i,
                      GTLV_MakeVisible, (ULONG)c->sel_i, TAG_DONE);
}

/* The selected entry into the line, and the window closed. */
static void sel_take(con *c)
{
    int i, k = 0;
    char name[COMPLETE_MAX];
    for (i = 0; i < c->sel_i; i++)
        k += (int)strlen(c->sel_names + k) + 1;
    strncpy(name, c->sel_names + k, sizeof(name) - 1);
    name[sizeof(name) - 1] = 0;
    sel_close(c);
    if (c->edits == c->comp_edits && c->w.t)
        kc_put(c, name);
}

static int sel_open(con *c, const char *names, long len, int count, int mode)
{
    struct NewGadget ng;
    struct Gadget *g, *str;
    struct Screen *scr;
    struct TextAttr *ta;
    struct TagItem tags[11];
    LONG fh, bar, lvh, ww, wh, left, top;
    int i, k, t = 0;
    const char *title = mode == COMPLETE_DEVICES ? "Select device"
                      : mode == COMPLETE_COMMANDS ? "Select command" : "Select filename";
    if (!c->w.win || !GadToolsBase)
        return 0;
    sel_close(c);
    scr = c->w.win->WScreen;
    ta = scr->Font;
    fh = ta->ta_YSize;
    bar = scr->WBorTop + fh + 1;
    c->sel_names = (char *)AllocVec(len + 1, MEMF_ANY);
    c->sel_nodes = (struct Node *)AllocVec(sizeof(struct Node) * count, MEMF_CLEAR);
    c->sel_port = CreateMsgPort();
    c->sel_vi = GetVisualInfoA(scr, 0);
    if (!c->sel_names || !c->sel_nodes || !c->sel_port || !c->sel_vi) {
        sel_close(c);
        return 0;
    }
    CopyMem((APTR)names, c->sel_names, len);
    c->sel_names[len] = 0;
    /* NewList (amiga.lib's), by hand */
    c->sel_list.lh_Head = (struct Node *)&c->sel_list.lh_Tail;
    c->sel_list.lh_Tail = 0;
    c->sel_list.lh_TailPred = (struct Node *)&c->sel_list.lh_Head;
    for (i = 0, k = 0; i < count && k < len; i++) {
        char *e = c->sel_names + k;
        int l = (int)strlen(e);
        k += l + 1;
        c->sel_nodes[i].ln_Name = e;
        AddTail(&c->sel_list, &c->sel_nodes[i]);
    }
    c->sel_n = i;
    c->sel_i = 0;
    c->sel_click = -1;
    /* the list with the selected name under it (GadTools puts the
     * ShowSelected field inside the list's height), then OK and Cancel */
    lvh = SEL_ROWS * fh + 4 + fh + 6;
    ww = scr->WBorLeft + SEL_PAD + SEL_W + SEL_PAD + scr->WBorRight;
    wh = bar + SEL_PAD + lvh + SEL_PAD + fh + 6 + SEL_PAD + scr->WBorBottom;
    if (ww > scr->Width || wh > scr->Height) {
        lvh = 6 * fh + 4 + fh + 6; /* a small screen: fewer rows */
        wh = bar + SEL_PAD + lvh + SEL_PAD + fh + 6 + SEL_PAD + scr->WBorBottom;
        if (ww > scr->Width || wh > scr->Height) {
            sel_close(c);
            return 0;
        }
    }
    g = CreateContext(&c->sel_glist);
    memset(&ng, 0, sizeof(ng));
    ng.ng_VisualInfo = c->sel_vi;
    ng.ng_TextAttr = ta;
    /* the string that shows the selection: made first, the list points at
     * it and places it */
    ng.ng_LeftEdge = scr->WBorLeft + SEL_PAD;
    ng.ng_TopEdge = bar + SEL_PAD;
    ng.ng_Width = SEL_W;
    ng.ng_Height = fh + 6;
    str = g = CreateGadget(STRING_KIND, g, &ng, GTST_MaxChars, COMPLETE_MAX, TAG_DONE);
    ng.ng_TopEdge = bar + SEL_PAD;
    ng.ng_Height = lvh;
    ng.ng_GadgetID = 1;
    c->sel_lv = g = CreateGadget(LISTVIEW_KIND, g, &ng, GTLV_Labels, (ULONG)&c->sel_list,
                                 GTLV_ShowSelected, (ULONG)str, GTLV_Selected, 0,
                                 TAG_DONE);
    ng.ng_TopEdge = bar + SEL_PAD + lvh + SEL_PAD;
    ng.ng_Width = 80;
    ng.ng_Height = fh + 6;
    ng.ng_GadgetText = (UBYTE *)"OK";
    ng.ng_GadgetID = 2;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge = scr->WBorLeft + SEL_PAD + SEL_W - 80;
    ng.ng_GadgetText = (UBYTE *)"Cancel";
    ng.ng_GadgetID = 3;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    if (!g) {
        sel_close(c);
        return 0;
    }
    /* over the console window, centred */
    left = c->w.win->LeftEdge + (c->w.win->Width - ww) / 2;
    top = c->w.win->TopEdge + (c->w.win->Height - wh) / 2;
    if (left + ww > scr->Width)
        left = scr->Width - ww;
    if (top + wh > scr->Height)
        top = scr->Height - wh;
    if (left < 0)
        left = 0;
    if (top < 0)
        top = 0;
    tags[t].ti_Tag = WA_Left;      tags[t++].ti_Data = (ULONG)left;
    tags[t].ti_Tag = WA_Top;       tags[t++].ti_Data = (ULONG)top;
    tags[t].ti_Tag = WA_Width;     tags[t++].ti_Data = (ULONG)ww;
    tags[t].ti_Tag = WA_Height;    tags[t++].ti_Data = (ULONG)wh;
    tags[t].ti_Tag = WA_Title;     tags[t++].ti_Data = (ULONG)title;
    tags[t].ti_Tag = WA_Flags;     tags[t++].ti_Data = WFLG_DRAGBAR | WFLG_DEPTHGADGET |
                                                   WFLG_CLOSEGADGET | WFLG_ACTIVATE;
    tags[t].ti_Tag = WA_IDCMP;     tags[t++].ti_Data = 0; /* the port is ours: below */
    tags[t].ti_Tag = WA_PubScreen; tags[t++].ti_Data = (ULONG)scr;
    tags[t].ti_Tag = WA_Gadgets;   tags[t++].ti_Data = (ULONG)c->sel_glist;
    tags[t].ti_Tag = WA_NewLookMenus; tags[t++].ti_Data = TRUE;
    tags[t].ti_Tag = TAG_DONE;     tags[t].ti_Data = 0;
    c->sel_win = OpenWindowTagList(0, tags);
    if (!c->sel_win) {
        sel_close(c);
        return 0;
    }
    c->sel_win->UserPort = c->sel_port;
    if (!ModifyIDCMP(c->sel_win, LISTVIEWIDCMP | BUTTONIDCMP | IDCMP_VANILLAKEY | IDCMP_RAWKEY |
                     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW)) {
        sel_close(c);
        return 0;
    }
    GT_RefreshWindow(c->sel_win, 0);
    return 1;
}

/* The selection window's events: GadTools' own first (GT_GetIMsg). */
static void sel_idcmp(con *c)
{
    struct IntuiMessage *im;
    while (c->sel_port && (im = GT_GetIMsg(c->sel_port))) {
        ULONG cls = im->Class;
        UWORD code = im->Code, qual = im->Qualifier;
        ULONG secs = im->Seconds, mics = im->Micros;
        struct Gadget *gad = (struct Gadget *)im->IAddress;
        int jump = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT | IEQUALIFIER_LALT |
                            IEQUALIFIER_RALT)) ? SEL_ROWS : 1;
        if (cls == IDCMP_REFRESHWINDOW) {
            GT_BeginRefresh(c->sel_win);
            GT_EndRefresh(c->sel_win, TRUE);
        }
        GT_ReplyIMsg(im);
        switch (cls) {
        case IDCMP_VANILLAKEY:
            if (code == 0x0D) {
                sel_take(c);
                return;
            }
            if (code == 0x1B) {
                sel_close(c);
                return;
            }
            if (code == 0x09)
                sel_move(c, c->sel_i + ((qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) ? -1 : 1));
            break;
        case IDCMP_RAWKEY:
            /* Shift+Tab has no character in the keymap: it comes raw */
            if (code == 0x42)
                sel_move(c, c->sel_i + ((qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) ? -1 : 1));
            else if (code == 0x4C)
                sel_move(c, c->sel_i - jump);
            else if (code == 0x4D)
                sel_move(c, c->sel_i + jump);
            else if (code == 0x43) { /* Enter on the keypad */
                sel_take(c);
                return;
            }
            break;
        case IDCMP_GADGETUP:
            if (gad->GadgetID == 1) {
                /* a click: a second one on the same name in time takes it */
                int dbl = (int)code == c->sel_click && DoubleClick(c->sel_secs, c->sel_mics, secs, mics);
                c->sel_i = code;
                c->sel_click = code;
                c->sel_secs = secs;
                c->sel_mics = mics;
                if (dbl) {
                    sel_take(c);
                    return;
                }
            } else if (gad->GadgetID == 2) {
                sel_take(c);
                return;
            } else if (gad->GadgetID == 3) {
                sel_close(c);
                return;
            }
            break;
        case IDCMP_CLOSEWINDOW:
            sel_close(c);
            return;
        }
    }
}

/* ---- find prompt ----------------------------------------------------------------- */

/* Right Amiga F raises this: a one-line window with a string gadget, beside
 * the console window. Enter searches and closes, so F again repeats the last
 * query (vtwin_find(NULL) re-searches it); Escape closes without searching.
 *
 * The prompt is a window and a port of its own, so the console window keeps
 * the IDCMP it was opened with: output, resize and the wheel keep working
 * while the query is typed, which is the point of a find in a live terminal.
 *
 * This NDK has neither REQ_STR_GETANSWER nor a requester tag that asks for a
 * string, so the gadget is an Intuition string gadget (GTYP_STRGADGET with
 * its StringInfo) filled field by field. Intuition maintains the text and
 * reports Return or Enter as GADGETUP (GACT_RELVERIFY); Escape, or Return
 * while the gadget is not active, arrive as VANILLAKEY, and the close
 * gadget cancels too.
 *
 * The window's IDCMP goes to find_port, a port the window did not create:
 * opened with no IDCMP, given the port, then ModifyIDCMP; closed the RKM's
 * CloseWindowSafely way (strip its messages, detach the port, no IDCMP,
 * then CloseWindow) so Intuition never frees our port as its own nor
 * leaves a message pointing at a closed window. */

#define FIND_GAD_W  340
#define FIND_PAD    4             /* inner margin around the gadget */

static void find_close(con *c)
{
    if (c->find_win) {
        struct Window *w = c->find_win;
        struct Node *n, *next;
        Forbid();
        /* whatever the window still has queued must not outlive it */
        for (n = c->find_port->mp_MsgList.lh_Head; (next = n->ln_Succ) != 0; n = next)
            if (((struct IntuiMessage *)n)->IDCMPWindow == w) {
                Remove(n);
                ReplyMsg((struct Message *)n);
            }
        w->UserPort = 0;          /* not Intuition's to free */
        ModifyIDCMP(w, 0);        /* and no more messages for it */
        Permit();
        CloseWindow(w);           /* the gadget is a plain struct, not allocated */
        c->find_win = 0;
        c->find_gad = 0;
    }
    if (c->find_port) {
        DeleteMsgPort(c->find_port); /* empty: its only window's messages were stripped */
        c->find_port = 0;
    }
}

/* Search for the text in the prompt, or repeat the console's last query when
 * the prompt is empty. Beeps when nothing matched: a find that scrolled
 * nowhere must not be silence. */
static void find_run(con *c)
{
    const char *q = c->find_buf; /* the gadget's StringInfo.Buffer */
    if (vtwin_find(&c->w, q[0] ? q : 0)) {
        find_close(c); /* the line is on screen: the prompt has done its job */
        return;
    }
    DisplayBeep(c->find_win ? c->find_win->WScreen
                            : (c->w.win ? c->w.win->WScreen : 0));
}

static int find_open(con *c)
{
    struct TagItem tags[10];
    struct Gadget *g;
    struct Screen *scr;
    LONG bar, fh, gw, ww, wh, left, top;
    int n = 0;
    if (!c->w.win)
        return 0;
    if (c->find_win) {
        WindowToFront(c->find_win); /* already up: keep typing into the same query */
        ActivateWindow(c->find_win);
        return 1;
    }
    scr = c->w.win->WScreen;
    /* the frame on this screen: title bar, borders, and the font the gadget
     * is drawn in (the window's, which is the screen's) */
    bar = scr->WBorTop + scr->Font->ta_YSize + 1;
    fh = scr->Font->ta_YSize;
    gw = FIND_GAD_W;
    ww = scr->WBorLeft + FIND_PAD + gw + FIND_PAD + scr->WBorRight;
    wh = bar + FIND_PAD + fh + FIND_PAD + scr->WBorBottom;
    /* never wider or taller than the screen: the field gives up the width */
    if (ww > scr->Width) {
        gw -= ww - scr->Width;
        ww = scr->Width;
    }
    if (wh > scr->Height || gw < 16)
        return 0; /* no room for a field on this screen */
    /* beside the console window, moved back on screen if it hangs over */
    left = c->w.win->LeftEdge + c->w.win->Width + 2;
    top = c->w.win->TopEdge + c->w.win->Height + 2;
    if (left + ww > scr->Width)
        left = scr->Width - ww;
    if (top + wh > scr->Height)
        top = scr->Height - wh;
    if (left < 0)
        left = 0;
    if (top < 0)
        top = 0;
    if (!c->find_port)
        c->find_port = CreateMsgPort();
    if (!c->find_port)
        return 0;
    c->find_buf[0] = 0;
    g = &c->find_gadget;
    g->NextGadget = 0;
    g->LeftEdge = (WORD)(scr->WBorLeft + FIND_PAD);
    g->TopEdge = (WORD)(bar + FIND_PAD);
    g->Width = (WORD)gw;
    g->Height = (WORD)fh;
    g->Flags = 0;
    g->Activation = GACT_RELVERIFY; /* Return / Enter end the edit with GADGETUP */
    g->GadgetType = GTYP_STRGADGET;
    g->GadgetRender = 0;
    g->SelectRender = 0;
    g->GadgetText = 0;
    g->MutualExclude = 0;
    g->SpecialInfo = (APTR)&c->find_si;
    g->GadgetID = 0;
    g->UserData = 0;
    c->find_si.Buffer = (UBYTE *)c->find_buf;
    c->find_si.UndoBuffer = 0;
    c->find_si.MaxChars = (WORD)sizeof(c->find_buf);
    c->find_si.BufferPos = 0;
    c->find_si.DispPos = 0;
    c->find_si.Extension = 0;
    tags[n].ti_Tag = WA_Left;       tags[n++].ti_Data = (ULONG)left;
    tags[n].ti_Tag = WA_Top;        tags[n++].ti_Data = (ULONG)top;
    tags[n].ti_Tag = WA_Width;      tags[n++].ti_Data = (ULONG)ww;
    tags[n].ti_Tag = WA_Height;     tags[n++].ti_Data = (ULONG)wh;
    tags[n].ti_Tag = WA_Title;      tags[n++].ti_Data = (ULONG)"Find";
    tags[n].ti_Tag = WA_Flags;      tags[n++].ti_Data = WFLG_DRAGBAR | WFLG_DEPTHGADGET |
                                                    WFLG_CLOSEGADGET | WFLG_ACTIVATE;
    tags[n].ti_Tag = WA_IDCMP;      tags[n++].ti_Data = 0; /* the port is ours: below */
    tags[n].ti_Tag = WA_PubScreen;  tags[n++].ti_Data = (ULONG)scr;
    tags[n].ti_Tag = WA_Gadgets;    tags[n++].ti_Data = (ULONG)g;
    tags[n].ti_Tag = TAG_DONE;      tags[n].ti_Data = 0;
    c->find_win = OpenWindowTagList(0, tags);
    if (!c->find_win) {
        find_close(c);
        return 0;
    }
    c->find_win->UserPort = c->find_port;
    if (!ModifyIDCMP(c->find_win, IDCMP_GADGETUP | IDCMP_VANILLAKEY | IDCMP_CLOSEWINDOW)) {
        find_close(c);
        return 0;
    }
    c->find_gad = g; /* in the window's chain: RefreshGadgets and events use it */
    RefreshGadgets(c->find_gad, c->find_win, 0);
    ActivateGadget(c->find_gad, c->find_win, 0); /* type straight away */
    return 1;
}

/* The prompt's events, drained whenever the console is idle. Return or
 * Enter runs the search (find_run may close the prompt); Escape and the
 * close gadget close it. Everything else is Intuition's: it edits the
 * string and redraws the gadget itself. */
static void find_idcmp(con *c)
{
    struct IntuiMessage *im;
    while (c->find_port && (im = (struct IntuiMessage *)GetMsg(c->find_port))) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        ReplyMsg((struct Message *)im);
        if (cls == IDCMP_GADGETUP || (cls == IDCMP_VANILLAKEY && code == 0x0D)) {
            find_run(c); /* may close the prompt and its port */
            return;      /* one action per pass, and the port may be gone now */
        }
        if (cls == IDCMP_CLOSEWINDOW || (cls == IDCMP_VANILLAKEY && code == 0x1B)) {
            find_close(c);
            return;
        }
    }
}

/* The close gadget, or the menu's Close window. AUTO: the gadget shuts the
 * window only, and the next read or write opens it again -- unless a read
 * waits (then it is EOF as without AUTO) or DISK_INFO gave the window out
 * (ROM 40.x and V47, tools/rig/autoprobe_rig.py) */
static void close_gadget(con *c)
{
    if (c->auto_open && !c->auto_held && !c->nreads && c->w.win != c->foreign) {
        c->auto_shut = 1;
        return;
    }
    c->closing = 1;
    if (tty_active(c)) {
        ld_hangup(&c->ld); /* termios mode (an ixemul program, curses): a hang-up, its reads and select see the end */
        /* an editor in a read loop ignores the end (and traps SIGINT): the foreground group gets the SIGHUP
         * a patched ixemul turns CTRL_D into (vtcon_packets.h), as closing a terminal does */
        send_break(c, SIGBREAKF_CTRL_D);
    }
    if (!c->raw)
        c->eof = 1;
    else if (!vtwin_raw_report(&c->w, 11)) /* IECLASS_CLOSEWINDOW, if asked */
        send_break(c, SIGBREAKF_CTRL_C);
}

/* One window event for this process's terminal: from its own window's
 * IDCMP, or forwarded by the host when this process is a tab (wheel: 1 up,
 * -1 down, for IDCMP_EXTENDEDMOUSE). */
/* UPTERM.active (upactive.h): count this window once while it has focus. */
static void ua_set(con *c, int on)
{
    if (c->ua_on == on)
        return;
    c->ua_on = on;
    upactive_note(on);
    if (on)
        ua_focus(c);
}

/* This terminal to the front of the focus record (upactive_focus). */
static void ua_focus(con *c)
{
    if (!c->req_port)
        c->req_port = upreq_open(c->req_name);
    if (c->req_port)
        upactive_focus((ULONG)c->req_port);
}

/* The request port goes with the process: not findable, queued requests answered. */
static void req_drop(con *c)
{
    if (!c->req_port)
        return;
    upactive_forget((ULONG)c->req_port);
    upreq_close(c->req_port);
    c->req_port = 0;
}

/* A Left Amiga key the keymap binds (B1). 1: it ran, the key is not the
 * terminal's; 0: the key goes on to the terminal as it did (no keymap, no
 * binding, a binding that is the commodity's, a repeat). One decision, two
 * runners, both the menu bar's: a menu id through menu_do, a slash command
 * through slash_run, as the same line typed. The qualifier mask is the file's
 * (KM_Q_*): "shift" is either Shift, "rshift" the right one alone. */
/* slash_run for a command the menu or a key sends: Theme, Font and
 * Background are the profile's too (style_save_run); typed ones are not. */
static int slash_menu(con *c, const char *line, char *ans, int cap)
{
    char err[80];
    slash_cmd sc;
    int len = (int)strlen(line), was_busy = c->comp_busy, ran,
        style = slash_parse(line, len, &sc, err, sizeof err) == SLASH_OK &&
                (sc.id == SLASH_THEME || sc.id == SLASH_FONT || sc.id == SLASH_BG);
    ran = slash_run(c, line, len, ans, cap, 0);
    if (!style)
        return ran;
    if (ran != 1)
        c->style_save = STYLE_SAVE_NONE;
    else if (sc.id == SLASH_BG || (sc.id == SLASH_FONT && sc.arg[0]))
        c->style_save = STYLE_SAVE_DUE; /* on the window now */
    else
        style_save_wait(c, was_busy); /* a requester, or /theme NAME's read */
    return ran;
}

static int keymap_key(con *c, UWORD code, UWORD qual)
{
    const km_bind *b = 0;
    unsigned base;
    kact a;
    if (!g_km || !g_km_ready || !(qual & IEQUALIFIER_LCOMMAND) || (code & 0x80) ||
        (qual & (IEQUALIFIER_RCOMMAND | IEQUALIFIER_REPEAT)))
        return 0;
    base = KM_Q_SUPER | ((qual & IEQUALIFIER_CONTROL) ? KM_Q_CTRL : 0) | ((qual & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) ? KM_Q_ALT : 0);
    if ((qual & IEQUALIFIER_RSHIFT) && !(qual & IEQUALIFIER_LSHIFT))
        b = keymap_find(g_km, base | KM_Q_RSHIFT, code);
    if (!b)
        b = keymap_find(g_km, base | ((qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) ? KM_Q_SHIFT : 0), code);
    if (!b || (kact_resolve(b, &a) != KACT_MENU && a.kind != KACT_SLASH))
        return 0;
    stat_note(c, STATE_KEYMAP, ((LONG)b->qual << 8) | code, 0);
    DBG("keymap", ((LONG)b->qual << 8) | code, a.id);
    if (a.kind == KACT_MENU)
        menu_do(c, a.id, !menu_checked(c, a.id));
    else {
        char ans[160];
        slash_menu(c, a.line, ans, sizeof(ans));
    }
    style_save_run(c);
    return 1;
}

/* The requests the quick menu (or any sender) put to this window's port (upreq.h): the action
 * resolves as a keymap binding's would (upreq_resolve -> kact_resolve) and runs by the same two
 * runners as keymap_key, whether or not any [bind] row exists. Junk answers a code, never more. */
static void req_service(con *c)
{
    upreq_msg *m;
    if (!c->req_port)
        return;
    while ((m = upreq_get(c->req_port))) {
        kact a;
        km_bind tmp;
        long rc = upreq_resolve(&m->b, &a, &tmp);
        if (rc == UPREQ_OK && !c->w.win)
            rc = UPREQ_NOWINDOW;
        if (rc == UPREQ_OK) {
            stat_note(c, STATE_KEYMAP, 0, 0);
            DBG("request", a.kind, a.id);
            if (a.kind == KACT_MENU)
                menu_do(c, a.id, !menu_checked(c, a.id));
            else if (a.kind == KACT_SLASH) {
                char ans[160], err[80];
                slash_cmd sc = {0};
                int ran = slash_menu(c, a.line, ans, sizeof(ans));
                /* a refusal goes back to the sender with its reason: the menu says it, or asks
                 * for the argument the command lacked (/bg from the menu has none) */
                int missing = ran == 2 && slash_parse(a.line, (int)strlen(a.line), &sc, err, sizeof err) ==
                              SLASH_ERROR && sc.def && sc.def->need_arg && !sc.arg[0];
                rc = upreq_slash_answer(&m->b, ran, ans, missing ? sc.def->args : 0);
            }
        }
        upreq_reply(m, rc);
    }
    style_save_run(c);
}

static void dispatch(con *c, ULONG cls, UWORD code, UWORD qual, ULONG prev, ULONG secs, ULONG mics,
                     WORD mx, WORD my, int wheel)
{
    switch (cls) {
    case IDCMP_RAWKEY:
        {
            /* the wheel of a machine without IDCMP_EXTENDEDMOUSE (Kickstart 3.1, FS-UAE):
             * NewMouse's raw keys 0x7A / 0x7B, not typing */
            int up;
            if (vti_newmouse_wheel(code, &up)) {
                vtwin_wheel(&c->w, up, qual, mx, my);
                break;
            }
        }
        /* Right Amiga Shift W closes this pane, Right Amiga Shift Enter
         * zooms it, Right Amiga [ / ] give the keys to the previous /
         * next pane in reading order (the host decides) */
        if ((qual & IEQUALIFIER_RCOMMAND) && (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) &&
            (code == 0x11 || code == 0x44 || code == 0x43)) {
            tab_command(c, code == 0x11 ? MENU_PANE_CLOSE : MENU_PANE_ZOOM);
            break;
        }
        if ((qual & IEQUALIFIER_RCOMMAND) && !(qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) &&
            (code == 0x1A || code == 0x1B)) { /* raw keys [ and ], on any keymap */
            tab_command(c, code == 0x1B ? MENU_PANE_NEXT : MENU_PANE_PREV);
            break;
        }
        /* Right Amiga F: the find prompt, opened here rather than in vtwin
         * because the prompt is a window of ours */
        if ((qual & IEQUALIFIER_RCOMMAND) && code == 0x46) {
            find_open(c);
            break;
        }
        /* Right Amiga Shift K: Clear screen (B4; Super K is the keymap's key viewer, and
         * Intuition ignores Shift in a menu's command key, so the menu has no K). Raw
         * code 0x27 is the K key on every keymap. This is the Clear screen item's shortcut, so
         * it counts as that menu pick (the tutorial's menu-picks check reads the count). */
        if ((qual & IEQUALIFIER_RCOMMAND) && (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) &&
            !(qual & IEQUALIFIER_CONTROL) && !(code & 0x80) && code == 0x27) {
            stat_note(c, STATE_MENU, MENU_CLEAR_SCREEN, 0);
            clear_screen(c);
            break;
        }
        if (keymap_key(c, code, qual))
            break;
        vtwin_key(&c->w, code, qual, prev, secs, mics);
        break;
    case IDCMP_NEWSIZE:
        vtwin_resize(&c->w);
        break;
    case IDCMP_REFRESHWINDOW:
        if (c->is_tab)
            vtwin_show(&c->w, 1); /* the host did Begin/EndRefresh: draw it all */
        else
            vtwin_refresh(&c->w);
        break;
    case IDCMP_CLOSEWINDOW:
        close_gadget(c);
        break;
    case IDCMP_MENUPICK:
        menu_pick(c, code, qual);
        break;
    case IDCMP_MOUSEBUTTONS:
    case IDCMP_MOUSEMOVE:
        vtwin_mouse(&c->w, cls == IDCMP_MOUSEMOVE, code, qual, mx, my, secs, mics);
        break;
    case IDCMP_EXTENDEDMOUSE:
        if (wheel)
            vtwin_wheel(&c->w, wheel > 0, qual, mx, my);
        break;
    case IDCMP_ACTIVEWINDOW:
    case IDCMP_INACTIVEWINDOW:
        if (c->own_win)
            ua_set(c, cls == IDCMP_ACTIVEWINDOW);   /* the owner counts the window once (tab_route) */
        else if (cls == IDCMP_ACTIVEWINDOW)
            ua_focus(c);                            /* a tab: the quick menu's target, not a second count */
        vtwin_focus(&c->w, cls == IDCMP_ACTIVEWINDOW); /* ?1004: CSI I / CSI O */
        if (cls == IDCMP_INACTIVEWINDOW && c->wopt.close_inactive)
            close_gadget(c); /* CLOSEINACTIVE: the same path as the close gadget */
        break;
    case IDCMP_IDCMPUPDATE:
        /* the scroll bar (sbar_route): code is the gadget, prev the knob's top */
        if (code == SBAR_GID_PROP) {
            if (prev != (ULONG)~0)
                vtwin_knob_moved(&c->w, prev);
        } else
            vtwin_knob_lines(&c->w, code == SBAR_GID_UP ? 1 : -1);
        break;
    default:
        break;
    }
}

static int tab_route(con *c, struct IntuiMessage *im, int wheel);
static void sbar_route(con *c, ULONG id, ULONG top);

/* A size drag queues one NEWSIZE per step; each handled one repaints the whole grid, so a full screen
 * of text keeps repainting after the mouse stops. Only the last queued NEWSIZE matters: the window's
 * size is read from the window, not from the message. */
static int class_queued(struct MsgPort *port, ULONG cls)
{
    struct Node *n;
    int found = 0;
    Forbid();
    for (n = port->mp_MsgList.lh_Head; n->ln_Succ; n = n->ln_Succ)
        if (((struct IntuiMessage *)n)->Class == cls) {
            found = 1;
            break;
        }
    Permit();
    return found;
}

static void idcmp(con *c)
{
    struct IntuiMessage *im;
    ULONG knob_top = (ULONG)~0; /* the knob's last position in this batch */
    if (c->own_win && c->w.win && !IsListEmpty(&c->own_win->UserPort->mp_MsgList))
        vtwin_render(&c->w); /* resize, refresh, selection: on the current screen */
    while (c->own_win && (im = (struct IntuiMessage *)GetMsg(c->own_win->UserPort))) {
        ULONG cls = im->Class;
        int wheel = 0;
        if (cls == IDCMP_EXTENDEDMOUSE && im->Code == IMSGCODE_INTUIWHEELDATA && im->IAddress) {
            /* the mouse wheel (OS 3.9+): the IntuiWheelData behind IAddress.
             * WheelY is the main wheel (forward, up, is the negative delta),
             * WheelX the tilt. Anything else extended-mouse reports is not ours. */
            struct IntuiWheelData *wd = (struct IntuiWheelData *)im->IAddress;
            int up;
            if (wd->Version == INTUIWHEELDATA_VERSION && vti_wheeldata(wd->WheelY, &up))
                wheel = up ? 1 : -1;
        }
        if (cls == IDCMP_IDCMPUPDATE) {
            /* the scroll bar: read now, the tag list goes with the reply */
            ULONG id, top;
            if (sbar_gad_event(im, &id, &top)) {
                if (id == SBAR_GID_PROP)
                    knob_top = top; /* a drag sends many: the view moves once, to the last */
                else
                    sbar_route(c, id, top);
            }
            ReplyMsg((struct Message *)im);
            continue;
        }
        if ((cls == IDCMP_NEWSIZE || cls == IDCMP_REFRESHWINDOW) && class_queued(c->own_win->UserPort, cls)) {
            ReplyMsg((struct Message *)im); /* a later one repaints once, at the final size */
            continue;
        }
        /* with tabs the host takes its own keys and the bar, and the
         * active tab gets the rest */
        if (!tab_route(c, im, wheel))
            dispatch(c, cls, im->Code, im->Qualifier,
                     (cls == IDCMP_RAWKEY && im->IAddress) ? *(ULONG *)im->IAddress : 0,
                     im->Seconds, im->Micros, im->MouseX, im->MouseY, wheel);
        ReplyMsg((struct Message *)im);
    }
    if (knob_top != (ULONG)~0 && c->own_win)
        sbar_route(c, SBAR_GID_PROP, knob_top);
    if (c->auto_shut) {
        c->auto_shut = 0;
        close_window(c);
    }
    screen_pending(c); /* a pick or a /screen: the messages are replied now */
}

/* ---- tabs ------------------------------------------------------------------- */

/* plans/2026-10-03-tabs.md. Every tab is a handler process of its own (its
 * shell, engine, profile, menus); the host -- the process that opened the
 * window -- owns the window and its IDCMP, draws the bar and routes the
 * events to the active tab. Messages go both ways; whoever sends one frees
 * it when it comes back (tab_replies), REGISTER and UNREGISTER are waited
 * for. */
enum { TM_REGISTER = 1, TM_UNREGISTER, TM_TITLE, TM_COMMAND, TM_EVENT, TM_SHOW, TM_HIDE, TM_RECT,
       TM_KNOB, TM_STAT, TM_STATE, TM_FONT, TM_TYPE, TM_PARK, TM_UNPARK };

struct tab_msg {
    struct Message msg;
    int type;
    con *from;
    struct Window *win;      /* REGISTER's answer: the window */
    WORD inset;              /* REGISTER's answer, RECT: the bar's height */
    WORD rx, ry, rw, rh;     /* REGISTER's answer, RECT: the pane's place (rw 0: all below the bar) */
    int panes;               /* RECT: the panes in its slot (vtwin_set_panes) */
    int ok, what;            /* REGISTER's answer; REGISTER: the PANE serial; COMMAND: MENU_TAB_*;
                              * SHOW: 1 when the pane has the keys */
    ULONG cls;               /* EVENT: the IDCMP class and its fields */
    UWORD code, qual;
    ULONG prev, secs, mics;
    WORD mx, my;
    int wheel;
    sbar_knob knob;          /* KNOB: the shown tab's scroll bar knob */
    slash_state st;          /* STATE: the host's counters, to a tab */
    long stat_arg;           /* STAT: a tab's action (what = STATE_*), its menu id */
    char stat_name[24];      /* STAT: the typed command's name */
    char font[40];           /* FONT: the font's name ("" the default) and size, */
    WORD font_size, cw, ch;  /* its cell (pixels) */
    char text[SPLITS_CMD_MAX + 2]; /* TYPE: a restored pane's command and its newline, typed */
    char task[200];          /* COMMAND: the first message for MENU_AGENT's agent ("": none) */
};

static struct tab_msg *tab_msg(con *c, int type)
{
    struct tab_msg *t;
    if (!c->tab_reply && !(c->tab_reply = CreateMsgPort()))
        return 0;
    t = (struct tab_msg *)AllocVec(sizeof(*t), MEMF_PUBLIC | MEMF_CLEAR);
    if (!t)
        return 0;
    t->msg.mn_ReplyPort = c->tab_reply;
    t->msg.mn_Length = sizeof(*t);
    t->type = type;
    t->from = c;
    return t;
}

static void tab_show_active(con *c);
static void bar_draw(con *c);

static void tab_replies(con *c)
{
    struct Message *m;
    int bar = 0;
    while (c->tab_reply && (m = GetMsg(c->tab_reply)) != 0) {
        if (((struct tab_msg *)m)->type == TM_HIDE && c->hides && !--c->hides)
            tab_show_active(c); /* the old slot has stopped drawing: the window is free */
        /* A tab answers SHOW and INSET after it laid out and redrew its text area; the bar was drawn
         * before that (tab_activate), and a hand-over to a tab process is answered later (owner,
         * 2026-10-23: from the third tab on the bar stayed empty until a click). The bar goes last. */
        if (c->ntabs >= 2 && (((struct tab_msg *)m)->type == TM_SHOW || ((struct tab_msg *)m)->type == TM_RECT))
            bar = 1;
        FreeVec(m);
    }
    if (bar)
        bar_draw(c);
}

/* host -> a tab, answered later (freed by tab_replies) */
static void tab_post(con *c, con *to, int type, WORD inset, struct IntuiMessage *im, int wheel)
{
    struct tab_msg *t = to->tab_port ? tab_msg(c, type) : 0;
    if (!t)
        return;
    t->inset = inset;
    if (im) {
        t->cls = im->Class;
        t->code = im->Code;
        t->qual = im->Qualifier;
        t->prev = (im->Class == IDCMP_RAWKEY && im->IAddress) ? *(ULONG *)im->IAddress : 0;
        t->secs = im->Seconds;
        t->mics = im->Micros;
        t->mx = im->MouseX;
        t->my = im->MouseY;
        t->wheel = wheel;
    }
    PutMsg(to->tab_port, &t->msg);
}

/* ---- W47: the action counters (slash.h slash_state) ---- */

/* The host's block to every tab, when a counter or the tabs changed. A copy to read, never written
 * there; the tab answers /state from it, so nothing waits on another process. */
/* the pane with the keys in slot i (the bar's tab i) */
static con *tab_at(con *c, int i)
{
    return i >= 0 && i < c->ntabs ? (con *)tabslot_focused(&c->slots[i]) : 0;
}

static void stat_fill(con *c)
{
    c->st.tabs = c->ntabs ? c->ntabs : 1;
    c->st.active = c->active + 1; /* the tab's number, as Right Amiga 1-9 */
    c->st.panes = c->active >= 0 && c->active < c->ntabs ? tabslot_panes(&c->slots[c->active]) : 1;
    c->st.zoom = c->active >= 0 && c->active < c->ntabs ? c->slots[c->active].zoom : 0;
}

static void stat_push(con *c)
{
    int i;
    stat_fill(c);
    for (i = 0; i < c->ntabs * LAY_MAX_PANES; i++) {
        con *p = (con *)c->slots[i / LAY_MAX_PANES].pane[i % LAY_MAX_PANES];
        struct tab_msg *t;
        if (!p || p == c || !p->tab_port || !(t = tab_msg(c, TM_STATE)))
            continue;
        t->st = c->st;
        PutMsg(p->tab_port, &t->msg);
    }
}

/* One user action. The host counts it itself; a tab tells its host (TM_STAT), which counts it and
 * pushes the block to all. */
static void stat_note(con *c, int ev, long arg, const char *name)
{
    if (c->is_tab) {
        struct tab_msg *t = c->host_pub ? tab_msg(c, TM_STAT) : 0;
        if (t) {
            t->what = ev;
            t->stat_arg = arg;
            copy_str(t->stat_name, name ? name : "", sizeof(t->stat_name));
            PutMsg(c->host_pub, &t->msg);
        }
        return;
    }
    slash_state_bump(&c->st, ev, arg, name);
    stat_push(c);
}

/* A typed /command that was ours counts, except /state itself (a script asks through it, and
 * must not move what it reads). Menu picks count as menu picks, not here. */
static void slash_typed_note(con *c, const char *line, int len)
{
    char name[24];
    if (slash_line_name(line, len, name, sizeof(name)) && strcmp(name, "state"))
        stat_note(c, STATE_SLASH, 0, name);
}

/* ---- the scroll bar (SB1) ---- */

/* The window's scroll bar shown or not, as the setting says: only on the
 * window this process owns, and only when its right border has room
 * (sizing gadget there; never the borderless full-screen window). */
static void sbar_apply(con *c)
{
    struct Window *win = c->own_win;
    if (!c->sbar_on || !win || c->is_tab || win == c->foreign || !sbar_gad_fits(win)) {
        sbar_gad_close(&c->sbar);
        return;
    }
    if (!c->sbar.win && sbar_gad_open(&c->sbar, win) && c->knob_last_valid)
        sbar_gad_set(&c->sbar, &c->knob_last);
}

/* vtwin's knob changed: on our window's scroll bar, or a tab's to its host
 * (only the shown tab's: a hidden one's vtwin gives none). At most once a
 * frame. */
static void h_knob(void *u, const sbar_knob *k)
{
    con *c = (con *)u;
    if (c->is_tab) {
        struct tab_msg *t = c->host_pub && c->focused ? tab_msg(c, TM_KNOB) : 0;
        if (t) {
            t->knob = *k;
            PutMsg(c->host_pub, &t->msg);
        }
        return;
    }
    c->knob_last = *k;
    c->knob_last_valid = 1;
    sbar_gad_set(&c->sbar, k);
}

/* The scroll bar moved: to the terminal shown (ours, or the active tab's). */
static void sbar_route(con *c, ULONG id, ULONG top)
{
    con *to = tab_at(c, c->active);
    struct tab_msg *t;
    if (!to || to == c) {
        dispatch(c, IDCMP_IDCMPUPDATE, (UWORD)id, 0, top, 0, 0, 0, 0, 0);
        return;
    }
    if (!to->tab_port || !(t = tab_msg(c, TM_EVENT)))
        return;
    t->cls = IDCMP_IDCMPUPDATE;
    t->code = (UWORD)id;
    t->prev = top;
    PutMsg(to->tab_port, &t->msg);
}

/* the tab bar's height when it is up, in pixels */
static WORD bar_pixels(con *c)
{
    return (WORD)(c->own_win->WScreen->RastPort.Font->tf_YSize + 4);
}

static WORD bar_height(con *c)
{
    return c->own_win && c->ntabs >= 2 ? bar_pixels(c) : 0;
}

/* the bar: one cell per tab, its number and title, the active one in the
 * screen's fill pens (in a RastPort of its own: the terminal's pens and
 * font stay the terminal's) */
static void bar_draw(con *c)
{
    struct Window *win = c->own_win;
    struct RastPort rp;
    struct DrawInfo *di;
    struct TextFont *tf;
    struct TextExtent te;
    WORD x0, y0, w, h, i;
    UWORD *pens;
    if (!win || c->ntabs < 2)
        return;
    rp = *win->RPort;
    tf = win->WScreen->RastPort.Font;
    SetFont(&rp, tf);
    di = GetScreenDrawInfo(win->WScreen);
    if (!di)
        return;
    pens = di->dri_Pens;
    x0 = win->BorderLeft;
    y0 = win->BorderTop;
    w = win->Width - win->BorderLeft - win->BorderRight;
    h = bar_height(c);
    SetDrMd(&rp, JAM1);
    for (i = 0; i < c->ntabs; i++) {
        con *t = tab_at(c, i);
        WORD a = x0 + (WORD)((LONG)w * i / c->ntabs), b = x0 + (WORD)((LONG)w * (i + 1) / c->ntabs) - 1;
        char label[96];
        int k = 0, n;
        label[k++] = (char)('1' + i);
        label[k++] = ' ';
        copy_str(label + k, t->w.title[0] ? t->w.title : "UP-Term", (int)sizeof(label) - k);
        SetAPen(&rp, tabbar_pen(pens, TEXTPEN, BACKGROUNDPEN, i == c->active, TABBAR_GROUND));
        RectFill(&rp, a, y0, b, y0 + h - 2);
        SetAPen(&rp, pens[SHADOWPEN]);
        Move(&rp, b, y0);
        Draw(&rp, b, y0 + h - 2);
        n = (int)TextFit(&rp, (STRPTR)label, (UWORD)strlen(label), &te, 0, 1,
                         (UWORD)(b - a - 6 > 0 ? b - a - 6 : 0), (UWORD)h);
        SetAPen(&rp, tabbar_pen(pens, TEXTPEN, BACKGROUNDPEN, i == c->active, TABBAR_LETTERS));
        Move(&rp, a + 3, y0 + 2 + tf->tf_Baseline);
        Text(&rp, (STRPTR)label, (UWORD)n);
    }
    SetAPen(&rp, pens[SHADOWPEN]);
    Move(&rp, x0, y0 + h - 1);
    Draw(&rp, x0 + w - 1, y0 + h - 1);
    FreeScreenDrawInfo(win->WScreen, di);
}

/* the window's area inside its borders: what the panes and the bar share */
static WORD inner_w(struct Window *win)
{
    return (WORD)(win->Width - win->BorderLeft - win->BorderRight);
}

static WORD inner_h(struct Window *win)
{
    return (WORD)(win->Height - win->BorderTop - win->BorderBottom);
}

/* The host's own session as the first slot, before the first tab or split joins it. */
static void tab_self(con *c)
{
    if (!c->ntabs && tabslot_add(c->slots, &c->ntabs, TAB_MAX, c) == 0)
        c->active = 0;
}

/* One pane's place: inset the bar's height, rect r inside the window's
 * borders (r->w 0: the whole area below the bar), and its slot's pane
 * count (the scrollback cap past two, NS4.3). */
static void pane_place(con *c, con *p, WORD inset, const lay_rect *r, int panes)
{
    struct tab_msg *t;
    if (p == c) {
        c->w.inset_top = inset;
        if (c->w.t)
            vtwin_set_rect(&c->w, (WORD)r->x, (WORD)r->y, (WORD)r->w, (WORD)r->h);
        vtwin_set_panes(&c->w, panes);
        return;
    }
    if (!p->tab_port || !(t = tab_msg(c, TM_RECT)))
        return;
    t->inset = inset;
    t->rx = (WORD)r->x;
    t->ry = (WORD)r->y;
    t->rw = (WORD)r->w;
    t->rh = (WORD)r->h;
    t->panes = panes;
    PutMsg(p->tab_port, &t->msg);
}

/* The lines between the shown slot's panes: one pixel, in the screen's
 * shadow pen (drawn after its panes, which never draw there). */
static void tab_dividers(con *c)
{
    struct Window *win = c->own_win;
    struct DrawInfo *di;
    lay_rect r;
    int i, d;
    if (!win || c->hides || c->active < 0 || c->active >= c->ntabs ||
        tabslot_panes(&c->slots[c->active]) < 2 || c->slots[c->active].zoom ||
        !(di = GetScreenDrawInfo(win->WScreen)))
        return;
    SetAPen(win->RPort, di->dri_Pens[SHADOWPEN]);
    for (i = 0; (d = lay_divider_at(&c->slots[c->active].l, i)) >= 0; i++)
        if (lay_divider_rect(&c->slots[c->active].l, d, &r) && r.w > 0 && r.h > 0)
            RectFill(win->RPort, (WORD)(win->BorderLeft + r.x), (WORD)(win->BorderTop + r.y),
                     (WORD)(win->BorderLeft + r.x + r.w - 1), (WORD)(win->BorderTop + r.y + r.h - 1));
    FreeScreenDrawInfo(win->WScreen, di);
}

/* Every pane's place, when the bar came or went, the window changed size
 * or a slot's panes changed: a slot with one pane has all below the bar
 * (as a tab before splits), a split one its layout solved over that area. */
static void tab_layout(con *c)
{
    struct Window *win = c->own_win;
    WORD h = bar_height(c);
    int i, k;
    if (!win)
        return;
    for (i = 0; i < c->ntabs; i++) {
        tab_slot *s = &c->slots[i];
        int split = tabslot_panes(s) > 1;
        if (split)
            lay_solve(&s->l, 0, h, inner_w(win), inner_h(win) - h);
        for (k = 0; k < LAY_MAX_PANES; k++) {
            lay_rect r;
            r.x = r.y = r.w = r.h = 0;
            if (!tabslot_shows(s, k))
                continue; /* hidden behind a zoom: placed again when it ends */
            if (split && s->zoom) {
                r.y = h; /* the zoomed pane: the whole area below the bar */
                r.w = inner_w(win);
                r.h = inner_h(win) - h;
            } else if (split)
                lay_pane_rect(&s->l, k, &r);
            pane_place(c, (con *)s->pane[k], h, &r, tabslot_panes(s));
        }
    }
    if (!h && c->w.t && !c->host_only)
        vtwin_show(&c->w, 1); /* the bar's pixels are text area again */
    tab_dividers(c);
}

/* The window's text area has one owner at a time: the active slot's panes
 * draw, no other. Handing it over is a handshake: the old slot's panes
 * hide (take their cursors away, stop drawing) and answer, and only when
 * all have is the new slot shown. Shown at once, the old tab's last cursor
 * flip or output -- a complement, a row -- landed on the new tab's pixels
 * (owner, 2026-10-03: "the cursor from the other tab leaks into the second
 * tab"). The focused pane's menu strip goes on the window. */
static void tab_show_active(con *c)
{
    tab_slot *s;
    int k;
    if (c->hides || c->active < 0 || c->active >= c->ntabs || !c->own_win)
        return;
    s = &c->slots[c->active];
    for (k = 0; k < LAY_MAX_PANES; k++) {
        con *p = (con *)s->pane[k];
        struct tab_msg *t;
        if (!tabslot_shows(s, k))
            continue;
        if (p == c) {
            vr_set_cursor_hollow(&c->w.r, k != s->focus); /* NS3.4: solid where the keys are */
            vtwin_show(&c->w, 1);
            if (k == s->focus && c->menustrip)
                SetMenuStrip(c->own_win, c->menustrip);
        } else if (p->tab_port && (t = tab_msg(c, TM_SHOW)) != 0) {
            t->what = k == s->focus;
            PutMsg(p->tab_port, &t->msg);
        }
    }
    tab_dividers(c);
}

/* every pane of slot i stops drawing; the tabs among them answer (tab_replies counts) */
static void slot_hide(con *c, int i)
{
    int k;
    for (k = 0; k < LAY_MAX_PANES; k++) {
        con *p = (con *)c->slots[i].pane[k];
        struct tab_msg *t;
        if (!p)
            continue;
        if (p == c)
            vtwin_show(&c->w, 0);
        else if (p->tab_port && (t = tab_msg(c, TM_HIDE)) != 0) {
            c->hides++;
            PutMsg(p->tab_port, &t->msg);
        }
    }
}

/* The shown slot's focus moved (a split, a click): its panes hand over
 * as at a tab switch -- each answers its hide, so none still draws in the
 * old place -- and come back with the keys and the strip on the new one. */
static void slot_refocus(con *c, int relayout)
{
    if (!c->own_win || c->active < 0 || c->active >= c->ntabs)
        return;
    ClearMenuStrip(c->own_win);
    if (!c->hides)
        slot_hide(c, c->active);
    if (relayout)
        tab_layout(c); /* a zoom began or ended: the panes' places changed */
    tab_show_active(c); /* now, or when the last hide is answered */
    bar_draw(c);
    stat_push(c);
}

/* The shown slot's pane under window pixel mx my, or -1 (one pane, the bar, a divider). */
static int pane_under(con *c, WORD mx, WORD my)
{
    struct Window *win = c->own_win;
    if (!win || c->active < 0 || c->active >= c->ntabs)
        return -1;
    return tabslot_at(&c->slots[c->active], mx - win->BorderLeft, my - win->BorderTop);
}

static void tab_activate(con *c, int i)
{
    if (i < 0 || i >= c->ntabs || !c->own_win)
        return;
    if (i != c->active) {
        ClearMenuStrip(c->own_win); /* whoever's strip it was */
        /* while a hand-over is under way the one being left still draws
         * until it answers, and the one it was going to is not shown yet:
         * no new hide */
        if (!c->hides && c->active >= 0 && c->active < c->ntabs)
            slot_hide(c, c->active);
        c->active = i;
        tab_show_active(c); /* now, or when the last hide is answered */
    }
    bar_draw(c);
    stat_push(c);
}

/* a switch the user made (Next, Previous, Right Amiga 1-9, the bar): counted, then the same as tab_activate */
static void tab_switch(con *c, int i)
{
    if (i >= 0 && i < c->ntabs && i != c->active)
        slash_state_bump(&c->st, STATE_SWITCH, 0, 0);
    tab_activate(c, i);
}

/* A pane left (its tab ended, or the host's own shell): its space goes to
 * its sibling, the last of a slot takes the slot and its bar entry. */
static void tab_remove(con *c, con *t)
{
    int i, k, was, gone;
    for (k = 0; k < LAY_MAX_PANES; k++)
        if (c->split_wait[k].from == t)
            c->split_wait[k].serial = 0; /* its pane comes as a tab of its own */
    was = c->active;
    if ((i = tabslot_remove(c->slots, &c->ntabs, &c->active, t, &gone)) < 0 || !c->ntabs)
        return;
    tab_layout(c);
    stat_push(c); /* tabs and active changed */
    if (i == was) {
        /* the one that went drew last: the shown slot draws all, its
         * focused pane's strip on the window */
        ClearMenuStrip(c->own_win);
        tab_show_active(c); /* the one that left is not drawing: it waits on us */
    }
    bar_draw(c);
}

/* DOS work the handler must not do itself (a NewShell, a command): a
 * worker process gets msg and does it, then frees msg. */
static void start_worker(void (*entry)(void), const char *name, struct Message *msg)
{
    struct Process *p = CreateNewProcTags(NP_Entry, (ULONG)entry, NP_Name, (ULONG)name,
                                          NP_StackSize, 8192, NP_Input, 0, NP_Output, 0, NP_CloseInput, FALSE,
                                          NP_CloseOutput, FALSE, NP_ConsoleTask, 0, TAG_DONE);
    if (p)
        PutMsg(&p->pr_MsgPort, msg);
    else
        FreeVec(msg);
}

/* the message a worker was started with (start_worker) */
static struct Message *worker_msg(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    WaitPort(&me->pr_MsgPort);
    me->pr_WindowPtr = (APTR)-1;
    return GetMsg(&me->pr_MsgPort);
}

static void run_async(const char *cmd)
{
    SystemTags((STRPTR)cmd, SYS_Asynch, TRUE, SYS_Input, Open((STRPTR)"NIL:", MODE_OLDFILE),
               SYS_Output, Open((STRPTR)"NIL:", MODE_NEWFILE), TAG_DONE);
}

/* New tab: a shell on an XCON: stream that names this host. The NewShell
 * is DOS work: a worker process does it. The new tab takes `profile`, and
 * starts in the directory the shell of the tab it came from last reported
 * (OSC 7) when that is on this machine. */
struct tab_spawn_msg {
    struct Message msg;
    char cmd[200];
    char cwd[VT_URI_MAX];        /* the OSC 7 URL, "" none */
    int prog;                    /* TAB_SHELL, or the program the tab runs (tab_progs) */
    int serial;                  /* the spawn's number: picks the shell's script */
    char task[200];              /* an AI agent's first message ("" none): the agent starts on it */
};

/* tab_progs[] (tabprog.h): the programs a tab of its own runs */

/* 1 when the tab is on its way; 0 when the program is not there */
static int tab_prog_script(struct tab_spawn_msg *m)
{
    const struct tab_prog *p = &tab_progs[m->prog];
    struct EasyStruct missing = {
        sizeof(struct EasyStruct), 0, (UBYTE *)"UP-Term", 0, (UBYTE *)"OK"
    };
    BPTR f, lock;
    char script[640], line[480];
    missing.es_TextFormat = (UBYTE *)p->missing;
    if (!(lock = Lock((STRPTR)p->file, SHARED_LOCK))) {
        EasyRequestArgs(0, &missing, 0, 0);
        return 0;
    }
    UnLock(lock);
    if (!tabprog_task_cmd(line, sizeof(line), p->cmd, m->task) ||
        !tabprog_script(script, sizeof(script), p->pre, line) ||
        !(f = Open((STRPTR)p->script, MODE_NEWFILE)))
        return 0;
    FPuts(f, (STRPTR)script);
    Close(f);
    strcat(m->cmd, " FROM ");
    strcat(m->cmd, p->script);
    return 1;
}

static void tab_spawner(void)
{
    struct tab_spawn_msg *m = (struct tab_spawn_msg *)worker_msg();
    BPTR f = 0;
    char host[64], dir[256], script[24];
    const char *vsh;
    int cd, i;
    if (m->prog) {
        if (tab_prog_script(m))
            run_async(m->cmd);
        Forbid();
        FreeVec(m);
        return;
    }
    /* vsh in the tab when there is one (the UP-Term icon's shell), else the
     * AmigaDOS Shell; the FROM script ends the shell with it -- whatever vsh
     * returns: its last command's status (127 for a name not found) failed
     * the script at FailAt 10, and the tab stayed open on the Shell's prompt */
    vsh = upassign_vsh(); /* UP-Term:bin/vsh, else C:vsh of an older install */
    if (GetVar((STRPTR)"HOSTNAME", (STRPTR)host, sizeof(host), 0) <= 0)
        host[0] = 0;
    cd = m->cwd[0] && termurl_cwd_dir(m->cwd, host, dir, sizeof(dir));
    /* a script of its own: two spawns close together (a split as the tab
     * before it starts) shared one name, and the second's rewrite failed on
     * the file the first shell still read -- or replaced it under it. A
     * name its shell still holds refuses MODE_NEWFILE: the next one. */
    for (i = 0; (vsh || cd) && !f && i < TAB_MAX * LAY_MAX_PANES; i++) {
        unsigned n = (unsigned)(m->serial + i) % (TAB_MAX * LAY_MAX_PANES);
        copy_str(script, "T:UP-Term-tab.", sizeof(script));
        script[14] = (char)('0' + n / 10);
        script[15] = (char)('0' + n % 10);
        script[16] = 0;
        f = Open((STRPTR)script, MODE_NEWFILE);
    }
    if (f) { /* termurl_cwd_dir refused anything a quote cannot hold */
        char text[sizeof(dir) + 160];
        if (tabprog_shell_script(text, sizeof(text), cd ? dir : 0, vsh))
            FPuts(f, (STRPTR)text);
        Close(f);
        strcat(m->cmd, " FROM ");
        strcat(m->cmd, script);
    }
    run_async(m->cmd);
    Forbid();
    FreeVec(m);
}

/* OSC 8: a hyperlink Ctrl + clicked. The profile's link-open names the
 * command (%s the URL; OpenURL, from the OpenURL package, by default); a
 * worker runs it. */
struct link_msg {
    struct Message msg;
    char cmd[VT_URI_MAX + 256];
};

static void link_opener(void)
{
    struct link_msg *m = (struct link_msg *)worker_msg();
    run_async(m->cmd);
    Forbid();
    FreeVec(m);
}

static void h_open_link(void *u, const char *uri)
{
    con *c = (con *)u;
    struct link_msg *m = (struct link_msg *)AllocVec(sizeof(*m), MEMF_PUBLIC | MEMF_CLEAR);
    if (!m)
        return;
    if (!termurl_link_command(c->link_open[0] ? c->link_open : "OpenURL %s", uri, m->cmd,
                              sizeof(m->cmd))) {
        FreeVec(m); /* a URL a command line cannot quote is not opened */
        DisplayBeep(c->w.win ? c->w.win->WScreen : 0);
        return;
    }
    start_worker(link_opener, "UP-Term link", &m->msg);
}

/* The new tab's spawn number (never 0) when it is on its way, else 0;
 * prog: TAB_SHELL or the program it runs. pane: a split's pane, not a tab
 * of its own (PANE <number>: its registration finds the split it is for).
 * cwd: the OSC 7 URL its shell starts in, 0 from's. task: the first
 * message of an AI agent tab (0 or "": none). */
static int tab_spawn(con *c, const char *profile, con *from, int prog, int pane, const char *cwd,
                     const char *task)
{
    struct tab_spawn_msg *m;
    const struct tab_prog *p = &tab_progs[prog];
    int want_cols, want_rows, bar_rows = 0;
    if ((!pane && c->ntabs >= TAB_MAX) || !c->own_win || c->foreign)
        return 0;
    /* the program's tab gets the grid it needs: the window grows first (the
     * tab bar this tab brings up included). A screen too small for it leaves
     * the window as it is, and the program's own message says so. */
    if (c->ntabs < 2 && c->w.r.ch > 0)
        bar_rows = (bar_pixels(c) + c->w.r.ch - 1) / c->w.r.ch;
    if (!c->w.rect_on && tabprog_grow(c->w.r.cols, c->w.r.rows, p->cols, p->rows, bar_rows, &want_cols, &want_rows))
        vtwin_set_size(&c->w, want_cols, want_rows);
    if (!c->tab_port) {
        /* the public port tabs find us by */
        char hex[9];
        ULONG v = (ULONG)c;
        int i;
        for (i = 7; i >= 0; i--, v >>= 4)
            hex[i] = "0123456789ABCDEF"[v & 15];
        hex[8] = 0;
        copy_str(c->tab_name, "UPTermTabs.", sizeof(c->tab_name));
        strcat(c->tab_name, hex);
        if (!(c->tab_port = CreateMsgPort()))
            return 0;
        c->tab_port->mp_Node.ln_Name = c->tab_name;
        c->tab_port->mp_Node.ln_Pri = 0;
        AddPort(c->tab_port);
    }
    m = (struct tab_spawn_msg *)AllocVec(sizeof(*m), MEMF_PUBLIC | MEMF_CLEAR);
    if (!m)
        return 0;
    m->prog = prog;
    if (!++c->spawn_serial)
        c->spawn_serial = 1;
    m->serial = c->spawn_serial;
    if (task)
        copy_str(m->task, task, sizeof(m->task));
    copy_str(m->cmd, "NewShell \"XCON:0/0/320/100/UP-Term/TAB ", sizeof(m->cmd));
    strcat(m->cmd, c->tab_name);
    if (pane) {
        char num[12];
        int i = (int)sizeof(num) - 1, v = m->serial;
        num[i] = 0;
        do
            num[--i] = (char)('0' + v % 10);
        while ((v /= 10) != 0);
        strcat(m->cmd, "/PANE ");
        strcat(m->cmd, num + i);
    }
    strcat(m->cmd, "/PROFILE ");
    strcat(m->cmd, profile);
    strcat(m->cmd, "\"");
    if (cwd && !prog)
        copy_str(m->cwd, cwd, sizeof(m->cwd));
    else if (from && from->w.t && !prog)
        copy_str(m->cwd, vt_cwd(from->w.t), sizeof(m->cwd));
    start_worker(tab_spawner, "UP-Term new tab", &m->msg); /* m is the worker's now */
    return c->spawn_serial;
}

/* Split from's pane in dir (LAY_RIGHT / LAY_DOWN): a shell in from's
 * directory (cwd's, an OSC 7 URL, when not 0) is spawned, and lands next
 * to from when it registers. The spawn's serial when on its way, 0 when
 * the split cannot be: the slot has the most panes, a pane would fall
 * below the minimum, or splits are already on their way for all panes. */
static int pane_split(con *c, con *from, int dir, const char *cwd)
{
    struct Window *win = c->own_win;
    tab_slot try;
    int s, k, wait = -1, serial;
    WORD h;
    if (!win || c->foreign || !from)
        return 0;
    tab_self(c);
    if ((s = tabslot_find(c->slots, c->ntabs, from, 0)) < 0)
        return 0;
    h = bar_height(c);
    try = c->slots[s]; /* the split tried on a copy: refused now, not when the shell is up */
    if (tabslot_split(&try, 1, from, &try, dir, from->w.r.cw, from->w.r.ch, 0, h,
                      inner_w(win), inner_h(win) - h) < 0)
        return 0;
    for (k = 0; k < LAY_MAX_PANES; k++)
        if (!c->split_wait[k].serial)
            wait = k;
    if (wait < 0 || !(serial = tab_spawn(c, from->profile, from, TAB_SHELL, 1, cwd, 0)))
        return 0;
    c->split_wait[wait].serial = serial;
    c->split_wait[wait].dir = dir;
    c->split_wait[wait].from = from;
    return serial;
}

/* The saved split, built again (split-restore): rest_poll starts it once
 * the window's own shell reads, rest_next splits one pane at a time (each
 * waits for its shell to join), rest_apply puts the saved ratios and pane
 * places on the slot. Anything off the expected path drops it whole. */
static void rest_end(con *c)
{
    FreeVec(c->rest);
    c->rest = 0;
}

/* Every pane up: the saved tree replaces the one the splits made (its
 * ratios), the panes renumbered to the places they were written in. */
static void rest_apply(con *c)
{
    struct splits_rest *r = c->rest;
    tab_slot *t = &c->slots[0];
    void *np[LAY_MAX_PANES];
    int k;
    if (c->ntabs && tabslot_panes(t) == r->n && lay_load(&t->l, r->s.layout) == r->n) {
        memset(np, 0, sizeof(np));
        for (k = 0; k < r->n; k++)
            np[r->leaf[k]] = t->pane[k];
        memcpy(t->pane, np, sizeof(np));
        if (t->focus >= 0 && t->focus < r->n)
            t->focus = r->leaf[t->focus];
        t->zoom = 0;
        slash_state_bump(&c->st, STATE_SPLIT_RESTORE, 0, 0);
        if (c->active == 0)
            slot_refocus(c, 1);
        else
            tab_layout(c);
    }
    rest_end(c);
}

/* The next split step, or the end. */
static void rest_next(con *c)
{
    struct splits_rest *r = c->rest;
    int j = r->step;
    if (j >= r->n - 1) {
        rest_apply(c);
        return;
    }
    tab_self(c);
    if (!(r->wait = pane_split(c, (con *)c->slots[0].pane[r->from[j]], r->dir[j], r->s.cwd[r->leaf[j + 1]])))
        rest_end(c);
}

/* The pane step's split spawned joined slot s (-1: not as a split): in
 * programs mode it is handed its command, and the next step goes. */
static void rest_joined(con *c, int s, con *p)
{
    struct splits_rest *r = c->rest;
    struct tab_msg *t;
    const char *cmd;
    int id;
    if (s != 0 || tabslot_find(c->slots, c->ntabs, p, &id) != 0 || id != r->step + 1) {
        rest_end(c);
        return;
    }
    cmd = r->s.cmd[r->leaf[id]];
    if (c->split_restore == PREFS_SPLIT_PROGRAMS && cmd[0] && p->tab_port && (t = tab_msg(c, TM_TYPE))) {
        copy_str(t->text, cmd, SPLITS_CMD_MAX);
        strcat(t->text, "\n");
        PutMsg(p->tab_port, &t->msg);
    }
    r->wait = 0;
    r->step++;
    rest_next(c);
}

/* Start the saved split once this window's shell reads (a program's
 * window, a tab, a foreign window or one already split drop it): the file
 * is taken (deleted, so a second window does not build it too), the shell
 * goes to pane 0's directory and, in programs mode, runs its command. */
static void rest_poll(con *c)
{
    struct splits_rest *r = c->rest;
    char line[SPLITS_CWD_MAX + SPLITS_CMD_MAX + 8];
    const char *cmd;
    if (!r || r->started)
        return;
    if (c->is_tab || c->foreign || c->split_restore == PREFS_SPLIT_OFF) {
        rest_end(c);
        return;
    }
    if (!c->own_win || !c->nreads || !c->reader_shell)
        return; /* not at the shell's prompt yet */
    if (c->ntabs > 1 || (c->ntabs && tabslot_panes(&c->slots[0]) > 1)) {
        rest_end(c);
        return;
    }
    r->started = 1;
    splits_write(c, 0, 0);
    line[0] = 0;
    if (r->dir0[0]) {
        strcpy(line, "cd \"");
        strcat(line, r->dir0);
        strcat(line, "\"\n");
    }
    cmd = r->s.cmd[r->leaf[0]];
    if (c->split_restore == PREFS_SPLIT_PROGRAMS && cmd[0]) {
        strcat(line, cmd);
        strcat(line, "\n");
    }
    if (line[0])
        vtwin_type(&c->w, line, (long)strlen(line)); /* key by key: each newline a Return that ends the line */
    rest_next(c);
}

/* Keep the host's first slot for the next window (split-restore): its
 * tree, each pane's last OSC 7 directory and, in programs mode, the
 * command it runs, written by the worker. One pane: nothing is kept. */
static void splits_save(con *c)
{
    tab_slot *t = &c->slots[0];
    splits_state *st;
    char *buf;
    int order[LAY_MAX_PANES], i, n, len = -1;
    if (c->split_restore == PREFS_SPLIT_OFF || !c->ntabs || (n = tabslot_panes(t)) < 2)
        return;
    st = (splits_state *)AllocVec(sizeof(splits_state), MEMF_CLEAR);
    buf = (char *)AllocVec(SPLITS_FILE_MAX, MEMF_ANY);
    if (st && buf && lay_save(&t->l, st->layout, sizeof(st->layout), order) >= 0) {
        st->n = n;
        Forbid(); /* the panes' terminals are their processes' */
        for (i = 0; i < n; i++) {
            con *p = (con *)t->pane[order[i]];
            if (!p || !p->w.t)
                continue;
            if (strlen(vt_cwd(p->w.t)) < SPLITS_CWD_MAX)
                strcpy(st->cwd[i], vt_cwd(p->w.t));
            if (c->split_restore == PREFS_SPLIT_PROGRAMS && strlen(vt_command(p->w.t)) < SPLITS_CMD_MAX)
                strcpy(st->cmd[i], vt_command(p->w.t));
        }
        Permit();
        len = splits_state_text(st, buf, SPLITS_FILE_MAX);
    }
    if (st)
        FreeVec(st);
    if (len < 0) {
        if (buf)
            FreeVec(buf);
        return;
    }
    splits_write(c, buf, len);
}

/* The split file to the worker: len bytes of buf (taken: freed when the
 * write is done), or with buf 0 the file deleted. Dropped when a write is
 * already on its way. */
static void splits_write(con *c, char *buf, int len)
{
    struct complete_req *q;
    if (c->splits_busy || !ensure_worker(c, WORK_SPLITS)) {
        if (buf)
            FreeVec(buf);
        return;
    }
    q = c->splits;
    q->mode = CONFIG_SPLITS;
    q->data = buf;
    q->data_len = buf ? len : 0;
    q->data_max = buf ? len + 1 : 0;
    if (comp_start(c, q))
        c->splits_busy = 1;
    else {
        if (buf)
            FreeVec(buf);
        q->data = 0;
    }
}

/* Close pane p as its close gadget would: the host's own (or no pane) here. */
static void pane_close(con *c, con *p)
{
    if (p && p != c) {
        struct IntuiMessage im;
        memset(&im, 0, sizeof(im));
        im.Class = IDCMP_CLOSEWINDOW;
        tab_post(c, p, TM_EVENT, 0, &im, 0);
    } else
        close_gadget(c);
}

/* Close every pane of the sender's tab but the sender's own (/pane close other): each as its close gadget would,
 * the list taken first because a pane leaves the slot when its process ends. */
static void pane_close_others(con *c, con *from)
{
    int i = tabslot_find(c->slots, c->ntabs, from, 0);
    if (i >= 0) {
        void *all[LAY_MAX_PANES];
        int k;
        memcpy(all, c->slots[i].pane, sizeof(all));
        for (k = 0; k < LAY_MAX_PANES; k++)
            if (all[k] && all[k] != (void *)from)
                pane_close(c, (con *)all[k]);
    }
}

/* Close tab i (0 = the first): the one body of the menu's Close tab (i = the active tab) and of /tab close N. Every
 * pane of the tab; each leaves the slot when its process ends, so the list is taken first and the host's own goes last. */
static void tab_close(con *c, int i)
{
    if (i >= 0 && i < c->ntabs) {
        void *all[LAY_MAX_PANES];
        int k, own = 0;
        if (i == 0)
            splits_save(c); /* the host's first slot opens like this next time */
        memcpy(all, c->slots[i].pane, sizeof(all));
        for (k = 0; k < LAY_MAX_PANES; k++)
            if (all[k] == (void *)c)
                own = 1;
            else if (all[k])
                pane_close(c, (con *)all[k]);
        if (own)
            pane_close(c, c);
    }
}

/* a New / Next / Previous / Close tab from the host's own menu, or from a tab's */
static void host_command(con *c, int what, con *from, const char *task)
{
    if (what > MENU_TAB_GOTO0 && what <= MENU_TAB_GOTO0 + 9) {
        int n = what - MENU_TAB_GOTO0 - 1; /* the tab's place: 0 is the first */
        if (n < c->ntabs)
            tab_switch(c, n);
        return;
    }
    if (what > MENU_TAB_CLOSE0 && what <= MENU_TAB_CLOSE0 + 9) {
        tab_close(c, what - MENU_TAB_CLOSE0 - 1); /* /tab close N */
        return;
    }
    switch (what) {
    case MENU_TAB_NEW:
        tab_spawn(c, from->profile, from, TAB_SHELL, 0, 0, 0);
        break;
    case MENU_DEMO: case MENU_CLAUDE: case MENU_PI:
        /* the program in a tab of its own (tabprog_menu_tab, the one map
         * Patina's menu rows read too): what the demo does to its screen
         * (the main screen, a resize) leaves the user's session alone */
        if (!tab_spawn(c, from->profile, from, tabprog_menu_tab(what, 0), 0, 0, 0))
            DisplayBeep(c->own_win ? c->own_win->WScreen : 0); /* no room for a tab */
        break;
    case MENU_AGENT: { /* super+l: the agent of the ai-agent preference, in a new tab */
        am_prefs *ap;
        ap = amconf_borrow();
        if (!tab_spawn(c, from->profile, from, tabprog_agent_tab(amconf_agent(ap)), 0, 0, task))
            DisplayBeep(c->own_win ? c->own_win->WScreen : 0);
        amconf_return(ap);
        break;
    }
    case MENU_SET_AGENT_CLAUDE: case MENU_SET_AGENT_PI: { /* /agent: the preference, for the next super+l */
        am_prefs *ap;
        int failed = 0;
        ap = amconf_borrow();
        strcpy(ap->val[AM_AGENT], what == MENU_SET_AGENT_PI ? "pi" : "claude");
        if (amconf_save(ap, 1, &failed) != PREFS_INSTALL_OK)
            DisplayBeep(c->own_win ? c->own_win->WScreen : 0);
        amconf_return(ap);
        break;
    }
    case MENU_TUTORIAL:
        if (!tab_spawn(c, from->profile, from, TAB_TUTORIAL, 0, 0, 0))
            DisplayBeep(c->own_win ? c->own_win->WScreen : 0);
        break;
    case MENU_TAB_NEXT:
        if (c->ntabs >= 2)
            tab_switch(c, (c->active + 1) % c->ntabs);
        break;
    case MENU_TAB_PREV:
        if (c->ntabs >= 2)
            tab_switch(c, (c->active + c->ntabs - 1) % c->ntabs);
        break;
    case MENU_SET_SCROLLBAR:
        /* the window's scroll bar, from its own menu or a tab's */
        c->sbar_on = from->sbar_on;
        sbar_apply(c);
        break;
    case MENU_TAB_CLOSE:
        tab_close(c, c->active);
        break;
    case MENU_PANE_CLOSE:
        pane_close(c, from);
        break;
    case MENU_PANE_CLOSE_OTHER:
        pane_close_others(c, from);
        break;
    case MENU_PANE_PREV:
    case MENU_PANE_NEXT:
        /* only in the shown slot: a key from a hidden pane moves nothing */
        if (c->active >= 0 && tabslot_find(c->slots, c->ntabs, from, 0) == c->active) {
            int zoomed = c->slots[c->active].zoom; /* a cycle ends a zoom */
            if (tabslot_cycle(c->slots, c->ntabs, from, what == MENU_PANE_NEXT ? 1 : -1) >= 0)
                slot_refocus(c, zoomed);
        }
        break;
    case MENU_PANE_FOCUS:
        /* the sender takes the keys back: a program that split the window keeps its own pane */
        if (c->active >= 0 && tabslot_find(c->slots, c->ntabs, from, 0) == c->active &&
            tabslot_focus(c->slots, c->ntabs, from) >= 0)
            slot_refocus(c, 0);
        break;
    case MENU_PANE_ZOOM:
        if (c->active >= 0 && tabslot_find(c->slots, c->ntabs, from, 0) == c->active &&
            tabslot_zoom(c->slots, c->ntabs, from) >= 0)
            slot_refocus(c, 1);
        else
            DisplayBeep(c->own_win ? c->own_win->WScreen : 0); /* one pane: nothing to zoom */
        break;
    case MENU_SPLIT_RIGHT:
    case MENU_SPLIT_DOWN:
        if (!pane_split(c, from, what == MENU_SPLIT_RIGHT ? LAY_RIGHT : LAY_DOWN, 0))
            DisplayBeep(c->own_win ? c->own_win->WScreen : 0);
        break;
    }
}

/* what, with ARG as its text (MENU_AGENT: the agent's first message). */
static void tab_command_arg(con *c, int what, const char *arg)
{
    if (c->is_tab && c->host_pub) {
        struct tab_msg *t = tab_msg(c, TM_COMMAND);
        if (t) {
            t->what = what;
            copy_str(t->task, arg ? arg : "", sizeof(t->task));
            PutMsg(c->host_pub, &t->msg);
        }
    } else
        host_command(c, what, c, arg);
}

static void tab_command(con *c, int what)
{
    tab_command_arg(c, what, 0);
}

/* The host's IDCMP with tabs: the bar and the window's own events here,
 * the rest to the active tab. 0: not handled (one tab, or the host's
 * own tab is the active one -- dispatch() takes it). */
/* The divider of the shown slot under window pixel mx, my, with 2 pixels
 * of slop either side (it is one pixel wide), or -1. None while zoomed. */
static int divider_under(con *c, WORD mx, WORD my)
{
    struct Window *win = c->own_win;
    if (!win || c->active < 0 || c->active >= c->ntabs ||
        tabslot_panes(&c->slots[c->active]) < 2 || c->slots[c->active].zoom)
        return -1;
    return lay_hit_divider(&c->slots[c->active].l, mx - win->BorderLeft, my - win->BorderTop, 2);
}

/* The drag ends: the window's pointer moves go back to what the pane
 * with the keys asked for (a selection, a program's ?1003). */
static void divider_drop(con *c)
{
    con *f = 0;
    c->drag = 0;
    if (c->active >= 0 && c->active < c->ntabs)
        f = (con *)tabslot_focused(&c->slots[c->active]);
    if (c->own_win)
        ReportMouse((BOOL)(f ? f->w.pointer_on : 0), c->own_win);
}

/* The pointer at window pixel mx, my moves the dragged divider: the panes
 * take their new places each time it passes a cell. */
static void divider_move(con *c, WORD mx, WORD my)
{
    struct Window *win = c->own_win;
    lay *l;
    int d = c->drag - 1;
    if (!win || c->active != c->drag_slot || c->active >= c->ntabs || c->slots[c->active].zoom) {
        divider_drop(c); /* the slot changed under the drag */
        return;
    }
    l = &c->slots[c->active].l;
    if (lay_drag(l, d, l->n[d].dir == LAY_RIGHT ? mx - win->BorderLeft : my - win->BorderTop))
        tab_layout(c);
}

static int tab_route(con *c, struct IntuiMessage *im, int wheel)
{
    int i;
    struct Window *win = c->own_win;
    if (tabslot_all(c->slots, c->ntabs) < 2 && !c->host_only)
        return 0;
    /* the window's owner counts it in UPTERM.active, whichever tab has the keys: a tab
     * counted on its own kept the count up after a tab switch and the window going inactive */
    if (im->Class == IDCMP_ACTIVEWINDOW || im->Class == IDCMP_INACTIVEWINDOW)
        ua_set(c, im->Class == IDCMP_ACTIVEWINDOW);
    /* Right Amiga 1-9: that tab (the digits' raw codes are the same on
     * every keymap, unlike [ and ], which a Swedish map makes letters) */
    if (im->Class == IDCMP_RAWKEY && (im->Qualifier & IEQUALIFIER_RCOMMAND) &&
        im->Code >= 0x01 && im->Code <= 0x09) {
        if (im->Code - 1 < c->ntabs)
            tab_switch(c, im->Code - 1);
        return 1;
    }
    switch (im->Class) {
    case IDCMP_CLOSEWINDOW:
        /* the gadget on a split closes the whole tab, as Close tab does
         * (which keeps the host's first slot for the next window); one
         * pane: that pane's own close, below */
        if (c->active >= 0 && c->active < c->ntabs && tabslot_panes(&c->slots[c->active]) > 1) {
            host_command(c, MENU_TAB_CLOSE, c, 0);
            return 1;
        }
        break;
    case IDCMP_NEWSIZE:
        tab_layout(c); /* every pane's new place: a RECT each, the host's own here */
        bar_draw(c);
        return 1;
    case IDCMP_REFRESHWINDOW:
        BeginRefresh(win);
        EndRefresh(win, TRUE);
        bar_draw(c);
        if (c->active >= 0 && c->active < c->ntabs)
            for (i = 0; i < LAY_MAX_PANES; i++) {
                con *p = (con *)c->slots[c->active].pane[i];
                if (!tabslot_shows(&c->slots[c->active], i))
                    continue;
                if (p == c)
                    vtwin_show(&c->w, 1);
                else
                    tab_post(c, p, TM_EVENT, 0, im, wheel);
            }
        tab_dividers(c);
        return 1;
    case IDCMP_MOUSEMOVE:
        if (c->drag) {
            divider_move(c, im->MouseX, im->MouseY);
            return 1;
        }
        break;
    case IDCMP_MOUSEBUTTONS:
        if (im->Code == SELECTDOWN && im->MouseY >= win->BorderTop &&
            im->MouseY < win->BorderTop + bar_height(c) && im->MouseX >= win->BorderLeft) {
            LONG w = win->Width - win->BorderLeft - win->BorderRight;
            tab_switch(c, (int)((LONG)(im->MouseX - win->BorderLeft) * c->ntabs / (w > 0 ? w : 1)));
            return 1;
        }
        /* a press on a divider drags it until the button comes up */
        if (im->Code == SELECTDOWN && (i = divider_under(c, im->MouseX, im->MouseY)) >= 0) {
            c->drag = i + 1;
            c->drag_slot = c->active;
            ReportMouse(TRUE, win);
            return 1;
        }
        if (im->Code == SELECTUP && c->drag) {
            divider_drop(c);
            return 1;
        }
        /* a click in a pane without the keys gives it them; the click
         * itself is not the pane's (it is hidden until the hand-over ends) */
        if (im->Code == SELECTDOWN && (i = pane_under(c, im->MouseX, im->MouseY)) >= 0 &&
            i != c->slots[c->active].focus) {
            c->slots[c->active].focus = i;
            slot_refocus(c, 0);
            return 1;
        }
        break;
    case IDCMP_RAWKEY:
        if (!vti_newmouse_wheel(im->Code, &i))
            break;
        /* fall through: NewMouse's wheel */
    case IDCMP_EXTENDEDMOUSE:
        /* the wheel scrolls the pane under the pointer, keys or not */
        if ((i = pane_under(c, im->MouseX, im->MouseY)) >= 0 &&
            (con *)c->slots[c->active].pane[i] != tab_at(c, c->active)) {
            if (c->slots[c->active].pane[i] == c)
                return 0;
            tab_post(c, (con *)c->slots[c->active].pane[i], TM_EVENT, 0, im, wheel);
            return 1;
        }
        break;
    }
    if (tab_at(c, c->active) == c)
        return 0;
    if (tab_at(c, c->active))
        tab_post(c, tab_at(c, c->active), TM_EVENT, 0, im, wheel);
    return 1;
}

/* A tab registering: a split's pane (its PANE number one of split_wait's)
 * goes next to the pane it split, anything else is a slot of its own --
 * a split whose pane left meanwhile, or that no longer fits, too. The
 * answer carries the window, the bar's height and the pane's place.
 * 1 when answered, 0 when refused (the caller answers, ok 0). */
static int tab_join(con *c, struct tab_msg *t)
{
    con *from = 0, *p = t->from;
    int k, s = -1, id, split = 0, dir = LAY_RIGHT, what = t->what;
    struct Window *win = c->own_win;
    lay_rect r;
    if (!win || (!c->ntabs && c->host_only))
        return 0;
    tab_self(c);
    for (k = 0; t->what && k < LAY_MAX_PANES; k++)
        if (c->split_wait[k].serial == t->what) {
            from = c->split_wait[k].from;
            dir = c->split_wait[k].dir;
            c->split_wait[k].serial = 0;
        }
    /* from's cell read only when from is still one of ours */
    if (from && tabslot_find(c->slots, c->ntabs, from, 0) >= 0) {
        WORD h = bar_height(c);
        if (tabslot_split(c->slots, c->ntabs, from, p, dir, from->w.r.cw, from->w.r.ch, 0, h,
                          inner_w(win), inner_h(win) - h) >= 0) {
            s = tabslot_find(c->slots, c->ntabs, p, 0);
            split = 1;
        }
    }
    if (s < 0 && (s = tabslot_add(c->slots, &c->ntabs, TAB_MAX, p)) < 0)
        return 0;
    tab_layout(c); /* a second slot brings the bar: every pane moves */
    r.x = r.y = r.w = r.h = 0;
    if (split && tabslot_find(c->slots, c->ntabs, p, &id) == s)
        lay_pane_rect(&c->slots[s].l, id, &r);
    t->ok = 1;
    t->win = win;
    t->inset = bar_height(c);
    t->rx = (WORD)r.x;
    t->ry = (WORD)r.y;
    t->rw = (WORD)r.w;
    t->rh = (WORD)r.h;
    ReplyMsg(&t->msg);
    if (split) {
        slash_state_bump(&c->st, STATE_SPLIT, 0, 0);
        if (s == c->active)
            slot_refocus(c, 0); /* the focus went to the new pane */
        else
            tab_activate(c, s);
    } else {
        slash_state_bump(&c->st, STATE_TAB_OPENED, 0, 0);
        tab_activate(c, s); /* and pushes the counters */
    }
    if (c->rest && c->rest->wait && what == c->rest->wait)
        rest_joined(c, split ? s : -1, p);
    return 1;
}

/* A split slot has one font, like the window before splits (owner,
 * 2026-10-19: font size is a whole-window command): the pane from had
 * name size, with a cell of cw x ch. The slot's layout takes the cell,
 * keeping its ratios, every other pane of the slot the font, then every
 * pane its new place. A pane in a font of its own beside the others
 * snapped to the wrong cell and left gaps at the dividers. */
static void host_font(con *c, con *from, const char *name, WORD size, WORD cw, WORD ch)
{
    int i, k;
    if ((i = tabslot_find(c->slots, c->ntabs, from, 0)) < 0 || tabslot_panes(&c->slots[i]) < 2)
        return;
    lay_set_cell(&c->slots[i].l, cw, ch);
    for (k = 0; k < LAY_MAX_PANES; k++) {
        con *p = (con *)c->slots[i].pane[k];
        struct tab_msg *t;
        if (!p || p == from)
            continue;
        if (p == c)
            vtwin_set_font(&c->w, name, size);
        else if (p->tab_port && (t = tab_msg(c, TM_FONT)) != 0) {
            copy_str(t->font, name, sizeof(t->font));
            t->font_size = size;
            PutMsg(p->tab_port, &t->msg);
        }
    }
    slash_state_bump(&c->st, STATE_SLOT_FONT, 0, 0);
    tab_layout(c);
    stat_push(c);
}

/* This pane's font changed (a menu, /font, a profile): in a split slot
 * the host gives it to the slot's other panes. */
static void slot_font_share(con *c)
{
    struct tab_msg *t;
    if (!c->w.rect_on || !c->w.t)
        return; /* one pane: the window's font is its own */
    if (!c->is_tab)
        host_font(c, c, c->w.fontname, c->w.fontsize, c->w.r.cw, c->w.r.ch);
    else if (c->host_pub && (t = tab_msg(c, TM_FONT)) != 0) {
        copy_str(t->font, c->w.fontname, sizeof(t->font));
        t->font_size = c->w.fontsize;
        t->cw = c->w.r.cw;
        t->ch = c->w.r.ch;
        PutMsg(c->host_pub, &t->msg);
    }
}

/* the host's port: tabs registering, leaving, renamed, asking */
static void host_msgs(con *c)
{
    struct tab_msg *t;
    while (c->tab_port && !c->is_tab && (t = (struct tab_msg *)GetMsg(c->tab_port)) != 0) {
        switch (t->type) {
        case TM_REGISTER:
            if (tab_join(c, t))
                continue; /* answered there */
            break;
        case TM_UNREGISTER:
            tab_remove(c, t->from);
            break;
        case TM_TITLE:
            bar_draw(c);
            break;
        case TM_COMMAND:
            host_command(c, t->what, t->from, t->task);
            break;
        case TM_FONT:
            host_font(c, t->from, t->font, t->font_size, t->cw, t->ch);
            break;
        case TM_STAT:
            stat_note(c, t->what, t->stat_arg, t->stat_name);
            break;
        case TM_KNOB:
            if (t->from && tab_at(c, c->active) == t->from) {
                c->knob_last = t->knob;
                c->knob_last_valid = 1;
                sbar_gad_set(&c->sbar, &t->knob);
            }
            break;
        }
        ReplyMsg(&t->msg);
    }
}

/* a tab: what its host sends */
static void tab_msgs(con *c)
{
    struct tab_msg *t;
    while (c->is_tab && c->tab_port && (t = (struct tab_msg *)GetMsg(c->tab_port)) != 0) {
        switch (t->type) {
        case TM_EVENT:
            dispatch(c, t->cls, t->code, t->qual, t->prev, t->secs, t->mics, t->mx, t->my, t->wheel);
            break;
        case TM_SHOW:
            c->shown = 1;
            c->focused = t->what;
            vr_set_cursor_hollow(&c->w.r, !c->focused); /* NS3.4: solid where the keys are */
            vtwin_show(&c->w, 1);
            if (c->focused && c->menustrip && c->w.win)
                SetMenuStrip(c->w.win, c->menustrip);
            break;
        case TM_HIDE:
            c->shown = 0; /* the host took our strip off the window */
            c->focused = 0;
            vtwin_show(&c->w, 0);
            break;
        case TM_RECT:
            c->w.inset_top = t->inset;
            vtwin_set_rect(&c->w, t->rx, t->ry, t->rw, t->rh);
            vtwin_set_panes(&c->w, t->panes);
            break;
        case TM_FONT:
            vtwin_set_font(&c->w, t->font, t->font_size); /* the slot's font: not passed on again */
            break;
        case TM_TYPE:
            vtwin_type(&c->w, t->text, (long)strlen(t->text)); /* as typed: its newline is Return */
            break;
        case TM_STATE:
            c->st = t->st;
            break;
        case TM_PARK: /* the host's window closes for a Workbench close: the terminal stays */
            if (c->w.win) {
                window_parts_close(c);
                ua_set(c, 0);
                vtwin_unbind(&c->w);
                if (c->locked) {
                    UnlockPubScreen(0, c->locked);
                    c->locked = 0;
                }
                c->shown = 0;
                c->tab_parked = 1;
            }
            break;
        case TM_UNPARK: /* the host's new window (t->win): the same terminal on it */
            if (c->tab_parked && t->win) {
                /* the screen the host window is on, not a lock of its own: the tab spec (FRONT, the
                 * default public screen) can name another one after a reset. The open window keeps the
                 * screen up, so the tab holds no lock of its own. */
                struct Screen *scr = t->win->WScreen;
                if (scr) {
                    c->tab_rp = *t->win->RPort;
                    c->w.own_rp = &c->tab_rp;
                    vtwin_set_screen(&c->w, scr);
                    vtwin_rebind(&c->w, t->win);
                    pens_tell(c);
                    menu_add(c, t->win);
                    sbar_apply(c);
                    c->tab_parked = 0;
                }
            }
            break;
        }
        ReplyMsg(&t->msg);
    }
}

/* tab_sync's wait: the reply of `t` has come (every other reply on the way is freed) */
struct sync_wait {
    con *c;
    struct tab_msg *t;
};

static int sync_got(void *u)
{
    struct sync_wait *w = (struct sync_wait *)u;
    struct Message *m;
    int mine = 0;
    while ((m = GetMsg(w->c->tab_reply)) != 0) {
        if (m == &w->t->msg)
            mine = 1;
        if (((struct tab_msg *)m)->type == TM_HIDE && w->c->hides)
            w->c->hides--; /* the window is going or new: tab_show_active runs after the unpark */
        FreeVec(m);
    }
    return mine;
}

static void sync_pause(int ticks)
{
    Delay(ticks);
}

/* host -> a tab, answered before this returns: the tab has done it (the window may close right after).
 * 0 when the tab did not answer within WBPARK_WAIT_TICKS (a hung tab must not stall the Workbench close
 * inside IPrefs); its message stays in flight and the late reply is freed by the next drain. */
static int tab_sync(con *c, con *to, int type, struct Window *win)
{
    struct sync_wait w;
    w.c = c;
    w.t = to->tab_port ? tab_msg(c, type) : 0;
    if (!w.t)
        return 1;
    w.t->win = win;
    PutMsg(to->tab_port, &w.t->msg);
    return wbpark_wait(sync_got, sync_pause, &w);
}

/* The Workbench closes (wb_msgs): every tab lets go of the host's window before it closes, and takes
 * the new one when it opens again; the bar and the active tab are drawn again. 0 when a tab did not
 * answer: nothing is closed, wb_tabs_abort puts the tabs back. */
static int wb_tabs_park(con *c)
{
    int i;
    if (tabslot_all(c->slots, c->ntabs) < 2)
        return 1;
    ClearMenuStrip(c->own_win);
    for (i = 0; i < c->ntabs * LAY_MAX_PANES; i++) { /* every split's every pane */
        con *p = (con *)c->slots[i / LAY_MAX_PANES].pane[i % LAY_MAX_PANES];
        if (p && p != c && !tab_sync(c, p, TM_PARK, 0))
            return 0;
    }
    return 1;
}

/* A tab did not answer TM_PARK: the window stays. Every tab gets TM_UNPARK behind the park (the hung one
 * parks when it wakes and comes straight back; one that is not parked ignores it). */
static void wb_tabs_abort(con *c)
{
    int i;
    for (i = 0; i < c->ntabs * LAY_MAX_PANES; i++) {
        con *to = (con *)c->slots[i / LAY_MAX_PANES].pane[i % LAY_MAX_PANES];
        struct tab_msg *t = to && to != c && to->tab_port ? tab_msg(c, TM_UNPARK) : 0;
        if (t) {
            t->win = c->own_win;
            PutMsg(to->tab_port, &t->msg);
        }
    }
    bar_draw(c);
    tab_show_active(c);
}

static void wb_tabs_unpark(con *c)
{
    int i;
    if (tabslot_all(c->slots, c->ntabs) < 2)
        return;
    for (i = 0; i < c->ntabs * LAY_MAX_PANES; i++) {
        con *p = (con *)c->slots[i / LAY_MAX_PANES].pane[i % LAY_MAX_PANES];
        if (p && p != c)
            tab_sync(c, p, TM_UNPARK, c->own_win);
    }
    bar_draw(c);
    tab_show_active(c);
}

/* A tab's Open: the host's window, joined. 0 when there is no such host
 * (gone, or never was): the tab opens a window of its own instead. */
static struct Window *tab_register(con *c)
{
    struct tab_msg *t;
    struct MsgPort *pub;
    struct Window *win = 0;
    if (!(c->tab_port = CreateMsgPort()))
        return 0;
    t = tab_msg(c, TM_REGISTER);
    if (!t)
        goto none;
    t->what = c->pane_serial;
    Forbid();
    pub = FindPort((STRPTR)c->tab_host);
    if (pub)
        PutMsg(pub, &t->msg);
    Permit();
    if (!pub) {
        FreeVec(t);
        goto none;
    }
    WaitPort(c->tab_reply);
    GetMsg(c->tab_reply);
    if (t->ok) {
        win = t->win;
        c->is_tab = 1;
        c->host_pub = pub;
        c->tab_rp = *win->RPort;      /* the window's layer, our own pens and font */
        c->w.own_rp = &c->tab_rp;
        c->w.inset_top = t->inset;
        vtwin_set_rect(&c->w, t->rx, t->ry, t->rw, t->rh); /* kept until the window opens on it */
        c->w.foreign_window = 1;      /* never its flags: the host's window */
        c->w.r.off = 1;               /* nothing drawn until the host shows us */
    }
    FreeVec(t);
    if (win)
        return win;
none:
    DeleteMsgPort(c->tab_port);
    c->tab_port = 0;
    return 0;
}

static void tab_unregister(con *c)
{
    struct tab_msg *t = tab_msg(c, TM_UNREGISTER);
    if (t && c->host_pub) {
        PutMsg(c->host_pub, &t->msg);
        for (;;) {
            /* the host may still be sending until it has taken us out */
            struct Message *m;
            Wait((1UL << c->tab_reply->mp_SigBit) | (1UL << c->tab_port->mp_SigBit));
            while ((m = GetMsg(c->tab_port)) != 0)
                ReplyMsg(m); /* not acted on: we are leaving */
            if ((m = GetMsg(c->tab_reply)) != 0) {
                if (m == &t->msg)
                    break;
                FreeVec(m); /* an older one of ours */
            }
        }
        FreeVec(t);
    } else if (t)
        FreeVec(t);
    tab_replies(c);
    {
        struct Message *m;
        while ((m = GetMsg(c->tab_port)) != 0)
            ReplyMsg(m);
    }
    DeleteMsgPort(c->tab_port);
    c->tab_port = 0;
    c->host_pub = 0;
    c->shown = 0;
    c->focused = 0;
    c->w.own_rp = 0;
}

static void h_titled(void *u)
{
    con *c = (con *)u;
    if (c->is_tab && c->host_pub) {
        struct tab_msg *t = tab_msg(c, TM_TITLE);
        if (t)
            PutMsg(c->host_pub, &t->msg);
    } else if (c->ntabs >= 2)
        bar_draw(c);
}

/* ---- packets ------------------------------------------------------------------------ */

/* The ROM unit's size fields are what ixemul's TIOCGWINSZ reads
 * (cu_XMax/YMax + 1, __tioctl.c:247). The ROM console recomputes them only
 * when written to, which vtcon never does, so after a resize they stayed
 * at the old size (rig, 2026-09-29: tcsh kept 47x26 in a 97-column
 * window). The grid is vtcon's: its size is written there. */
static void sync_size(con *c)
{
    upc_cu_state st;
    if (!c->rom_io || !c->w.t)
        return;
    /* the whole grid, as upcon's fill does for its own unit: size, cursor
     * (never written by the ROM, so cu_XCP/YCP stayed 0 and SuperType's dot
     * matrix was misled) and where the text is -- cu_XROrigin..YRExtant,
     * cu_XRSize/YRSize, cu_Font stayed the ROM's, so programs reading the
     * unit (SuperType's copper modes) aimed at the wrong pixels */
    memset(&st, 0, sizeof(st));
    st.font = (unsigned long)c->w.font;
    st.cols = vt_cols(c->w.t);
    st.rows = vt_rows(c->w.t);
    vt_cursor(c->w.t, &st.x, &st.y);
    st.cw = c->w.r.cw;
    st.ch = c->w.r.ch;
    st.ox = c->w.r.ox;
    st.oy = c->w.r.oy;
    upc_conunit_grid((unsigned char *)c->rom_io->io_Unit, &st);
}

/* ixemul raises SIGWINCH from an input handler at priority 10 that
 * watches the chain for IECLASS_SIZEWINDOW events on the program's window
 * (ix_sigwinch.c). On Kickstart 3.1 Intuition sends none -- a probe
 * handler at priority 10 counted 0 for a drag of the size gadget and 0
 * for one written with IND_WRITEEVENT, which enters above Intuition and
 * does not come out of it (rig, 2026-09-29). So this handler, at 20,
 * between Intuition (50) and ixemul, adds that event to the chain after
 * a resize. It runs only when some event comes out of Intuition, and for
 * an XCON: window none does: Intuition takes timer, mouse and the RAWKEY
 * the window reads by IDCMP (the probe saw 0 events in 8 s with a click
 * and a key, rig 2026-10-06), so the event waited forever (W47). An
 * IECLASS_NULL written with IND_WRITEEVENT does come out of Intuition:
 * post_sizewindow sends one as the carrier, so the event goes now. */
static struct InputEvent *winch_handler(__reg("a0") struct InputEvent *chain, __reg("a1") APTR data)
{
    con *c = (con *)data;
    /* Runs on input.device's task for any event that comes out of
     * Intuition, so it can fire while close_window is dismantling the
     * window it would name. An injected IECLASS_SIZEWINDOW
     * that reaches Intuition after the window is gone is a stale pointer. */
    if (c->winch_closing)
        return chain;
    if (c->winch_pending) {
        c->winch_pending = 0;
        c->winch_ev.ie_NextEvent = chain;
        return &c->winch_ev;
    }
    return chain;
}

static void post_sizewindow(con *c)
{
    if (!c->w.win)
        return;
    if (!c->winch_added) {
        c->input_port = CreateMsgPort();
        if (!c->input_port)
            return;
        c->input_io = (struct IOStdReq *)CreateIORequest(c->input_port, sizeof(struct IOStdReq));
        if (!c->input_io || OpenDevice((STRPTR)"input.device", 0, (struct IORequest *)c->input_io, 0)) {
            if (c->input_io)
                DeleteIORequest((struct IORequest *)c->input_io);
            c->input_io = 0;
            DeleteMsgPort(c->input_port);
            c->input_port = 0;
            return;
        }
        memset(&c->winch_ev, 0, sizeof(c->winch_ev));
        c->winch_ev.ie_Class = IECLASS_SIZEWINDOW;
        c->winch_irq.is_Code = (void (*)())winch_handler;
        c->winch_irq.is_Data = (APTR)c;
        c->winch_irq.is_Node.ln_Pri = 20;
        c->winch_irq.is_Node.ln_Type = NT_INTERRUPT;
        c->winch_irq.is_Node.ln_Name = (char *)"vtcon SIGWINCH";
        c->input_io->io_Command = IND_ADDHANDLER;
        c->input_io->io_Data = &c->winch_irq;
        DoIO((struct IORequest *)c->input_io);
        c->winch_added = 1;
    }
    c->winch_ev.ie_EventAddress = (APTR)c->w.win;
    c->winch_pending = 1;
    {
        /* the carrier that runs winch_handler now (see above) */
        struct InputEvent carrier;
        memset(&carrier, 0, sizeof(carrier));
        carrier.ie_Class = IECLASS_NULL;
        c->input_io->io_Command = IND_WRITEEVENT;
        c->input_io->io_Data = &carrier;
        c->input_io->io_Length = sizeof(carrier);
        c->input_io->io_Flags = 0;
        DoIO((struct IORequest *)c->input_io);
    }
    DBG("sigwinch", c->winch_added, 0);
}

/* Is console.device UP-Term's (the 'UPTC' magic at offset 36, DD13)? */
static int upterm_device(void)
{
    struct Library *d;
    int ours;
    Forbid();
    d = (struct Library *)FindName(&SysBase->DeviceList, (STRPTR)"console.device");
    ours = upc_is_upterm(d);
    Permit();
    return ours;
}

static struct IOStdReq *rom_console(con *c)
{
    /* DISK_INFO callers get a real console.device unit on our window, so
     * programs that read ConUnit fields (window size in characters) or
     * send it CMD_WRITE keep working. Opened on first use only; its
     * cursor is switched off at once, our renderer owns the window. */
    if (c->rom_io || !c->w.win)
        return c->rom_io;
    c->rom_port = CreateMsgPort();
    if (!c->rom_port)
        return 0;
    c->rom_io = (struct IOStdReq *)CreateIORequest(c->rom_port, sizeof(struct IOStdReq));
    if (!c->rom_io)
        return 0;
    c->rom_io->io_Data = c->w.win;
    c->rom_io->io_Length = sizeof(struct Window);
    DBG("rom open", c->w.win, 0);
    /* with UP-Term's console.device in, ask it for the ROM's unit: a second
     * engine must not draw on this window (console plan DD18, D5.1) */
    if (OpenDevice((STRPTR)"console.device", CONU_STANDARD, (struct IORequest *)c->rom_io,
                   upterm_device() ? UPCONFLAG_ROM : 0)) {
        DeleteIORequest((struct IORequest *)c->rom_io);
        c->rom_io = 0;
        return 0;
    }
    c->rom_io->io_Command = CMD_WRITE;
    c->rom_io->io_Data = (APTR)"\x9b" "0 p";
    c->rom_io->io_Length = 4;
    DBG("rom write", 0, 0);
    DoIO((struct IORequest *)c->rom_io);
    DBG("rom sync", 0, 0);
    sync_size(c);
    /* opening a console unit on a window clears it in the ROM console's
     * pens: every ixemul program asks DISK_INFO at startup, and the window
     * turned Workbench grey with black only behind the text drawn after
     * (rig, 2026-09-29). Our grid is the truth: draw it all again. */
    if (c->w.t)
        vr_redraw(&c->w.r);
    return c->rom_io;
}

static ws_time now_time(con *c)
{
    struct timeval tv;
    ws_time t;
    t.s = t.us = 0;
    if (c->timer_open) {   /* TimerBase is the opened timer.device */
        GetSysTime(&tv);
        t.s = tv.tv_secs;
        t.us = tv.tv_micro;
    }
    return t;
}

/* the WAIT_CHAR timer to the earliest deadline of the waiters, or off */
static void rearm_timer(con *c, ws_time now)
{
    long next = ws_next(&c->waitchar, now);
    stop_timer(c);
    if (!c->timer_open || next < 0)
        return;
    if (!next)
        next = 1;
    c->timer->tr_node.io_Command = TR_ADDREQUEST;
    c->timer->tr_time.tv_secs = (ULONG)next / 1000000;
    c->timer->tr_time.tv_micro = (ULONG)next % 1000000;
    SendIO((struct IORequest *)c->timer);
    c->timer_busy = 1;
}

static void packet(con *c, struct DosPacket *p)
{
    if (p->dp_Type != ACTION_WRITE && p->dp_Type != ACTION_READ)
        DBG("packet", p->dp_Type, p->dp_Arg1);
    switch (p->dp_Type) {
    case ACTION_FINDINPUT:
    case ACTION_FINDOUTPUT:
    case ACTION_FINDUPDATE: {
        struct FileHandle *fh = (struct FileHandle *)BADDR(p->dp_Arg1);
        if (!c->spec_parsed) {
            /* the first open names the window */
            UBYTE *b = (UBYTE *)BADDR(p->dp_Arg3);
            char name[256];
            int i, n = b ? b[0] : 0, colon = -1;
            for (i = 0; i < n && i < 255; i++) {
                name[i] = (char)b[i + 1];
                if (colon < 0 && name[i] == ':')
                    colon = i;
            }
            name[i] = 0;
            parse_spec(c, colon >= 0 ? name + colon + 1 : name);
            c->spec_parsed = 1;
            brk_open(&c->brk, p->dp_Port);
            DBG("open window", c->ww, c->wh);
            DBG("ixemul.library version/revision", ixemul_version(1), ixemul_version(0));
            if (!c->auto_open && !open_window(c)) {
                DBG("open failed", c->w.win, c->w.t);
                close_window(c);
                /* FIRST-NEWSHELL: this process stays CON:'s dn_Task (ending it here deadlocked the boot:
                 * IPrefs waited on its screennotify), so the next Open must parse its own spec, not
                 * take this failed one (the boot Echo's 480x30 "UP-Term rig" window). */
                c->spec_parsed = 0;
                reply(p, DOSFALSE, ERROR_NO_FREE_STORE);
                return;
            }
        }
        if (c->node && c->node->dn_Task == c->port) {
            Forbid();
            c->node->dn_Task = 0; /* the next Open starts a new process */
            Permit();
        }
        fh->fh_Port = (struct MsgPort *)DOSTRUE; /* interactive */
        fh->fh_Arg1 = (LONG)c;
        c->opens++;
        if (!c->ever_opened) {
            /* s61: the opener's path copied while it waits for this reply
             * (it may end right after: echo hi >XCON:.../CLOSE), then the
             * W22 command cache read before the first Tab. The copy's
             * DupLocks are the worker's: no DOS call here, DOS holds the
             * DosList while it waits. The worker signals on every way out,
             * and no worker means no wait. */
            BYTE s = AllocSignal(-1);
            if (s >= 0) {
                SetSignal(0, 1UL << s);
                if (complete_open(opener(c), FindTask(0), 1UL << s, &c->path))
                    Wait(1UL << s);
                FreeSignal(s);
            }
            if (!c->path)
                complete_warm(0); /* no copy: C: alone */
        }
        c->ever_opened = 1;
        reply(p, DOSTRUE, 0);
        return;
    }
    case ACTION_END:
        c->opens--;
        DBG("render mask/planar", c->w.r.mask, c->w.r.planar);
        DBG("render pens fg/bg", c->w.r.pen_default_fg, c->w.r.pen_default_bg);
        DBG("render bg ink/seen", c->w.r.bg_ink, c->w.r.seen);
        DBG("kitty decodes/placed", kitty_decodes, vt_kitty_placed(c->w.t));
        DBG("kitty own png decodes", vt_kitty_png_own(c->w.t), 0);
#ifdef VTCON_DEBUG
        DBG("prof writes/bytes", c->prof_writes, c->prof_bytes);
        DBG("prof out", c->prof_out, 0);
        DBG("prof direct/text", c->w.r.n_direct, c->w.r.n_text);
#endif
#ifdef VTCON_PROF
        {
            /* the phases in EClock ticks since the last close: total,
             * waiting, vt_feed (out), drawing (render) -- the rest is the
             * packets and the loop */
            struct EClockVal e;
            ULONG freq = ReadEClock(&e);
            PROF_LOG("PROF eclock/total", freq, e.ev_lo - c->prof_t0);
            PROF_LOG("PROF idle/out", c->prof_idle, c->prof_out);
            PROF_LOG("PROF render/frames", c->w.prof_render, c->w.prof_frames);
            PROF_LOG("PROF rows/scroll", c->w.prof_part[0], c->w.prof_part[1]);
            {
                extern ULONG vr_prof[9];
                extern ULONG vr_cp[12];
                PROF_LOG("PROF cursor/paint", c->w.prof_part[2], vr_prof[0]);
                PROF_LOG("PROF curmask/draws", c->w.prof_part[4], vr_cp[8]);
                PROF_LOG("PROF curoff/curon", c->w.prof_part[5], c->w.prof_part[6]);
                PROF_LOG("PROF curoff-text/rect", vr_cp[0], vr_cp[1]);
                PROF_LOG("PROF curoff-pen/rows", vr_cp[2], vr_cp[3]);
                PROF_LOG("PROF curon-text/rect", vr_cp[4], vr_cp[5]);
                PROF_LOG("PROF curon-pen/rows", vr_cp[6], vr_cp[7]);
                PROF_LOG("PROF curflush-off/on", vr_cp[10], vr_cp[11]);
                PROF_LOG("PROF cursame/draws", vr_cp[9], vr_cp[8]);
                {
                    int k;
                    for (k = 0; k < 12; k++)
                        vr_cp[k] = 0;
                    c->w.prof_part[4] = c->w.prof_part[5] = c->w.prof_part[6] = 0;
                }
                PROF_LOG("PROF paints/texts", vr_prof[2], c->w.r.n_text);
                PROF_LOG("PROF long/spans", vp_long_spans, 0);
                {
                    extern ULONG vr_span_ticks;
                    PROF_LOG("PROF span/painter", vr_span_ticks, vr_prof[0]);
                    vr_span_ticks = 0;
                    {
                        extern ULONG vr_tx[16], vr_txk[9], vr_txa[8], vr_txn[2], vr_tx_ticks, vr_dr_ticks, vr_dr_calls;
                        int k;
                        PROF_LOG("PROF text runs/cells", vr_txn[0], vr_txn[1]);
                        PROF_LOG("PROF text ticks/directrow ticks", vr_tx_ticks, vr_dr_ticks);
                        extern ULONG vr_fr_ticks, vr_cs_ticks;
                        PROF_LOG("PROF flushrun/cellstyle", vr_fr_ticks, vr_cs_ticks);
                        {
                            extern ULONG vr_cs_calls, vr_cs_pair, vr_cs_split[4], vr_cs_sites[16][2];
                            int k;
                            if (!vr_cs_pair) {
                                /* 1000 empty ReadEClock pairs, once */
                                struct EClockVal p0, p1;
                                ULONG sum = 0;
                                for (k = 0; k < 1000; k++) {
                                    ReadEClock(&p0);
                                    ReadEClock(&p1);
                                    sum += p1.ev_lo - p0.ev_lo;
                                }
                                vr_cs_pair = sum ? sum : 1; /* ticks per 1000 pairs */
                            }
                            PROF_LOG("PROF cs calls/pair x1000", vr_cs_calls, vr_cs_pair);
                            {
                                extern ULONG vr_pf_slow, vr_pf_fail;
                                PROF_LOG("PROF pen_for first-use/failed", vr_pf_slow, vr_pf_fail);
                                extern ULONG vr_pf_t[3], vr_pf_n[3], vr_pf_pm, vr_pass, vr_pf_by[16];
                                PROF_LOG("PROF pf exact ticks/calls", vr_pf_t[0], vr_pf_n[0]);
                                PROF_LOG("PROF pf few_obtain ticks/calls", vr_pf_t[1], vr_pf_n[1]);
                                PROF_LOG("PROF pf obtain ticks/calls", vr_pf_t[2], vr_pf_n[2]);
                                PROF_LOG("PROF pf pm_match ticks/passes", vr_pf_pm, vr_pass);
                                for (k = 0; k < 16; k++) {
                                    if (vr_pf_by[k])
                                        PROF_LOG("PROF pf pass/first-uses", k, vr_pf_by[k]);
                                    vr_pf_by[k] = 0;
                                }
                                vr_pf_t[0] = vr_pf_t[1] = vr_pf_t[2] = vr_pf_n[0] = vr_pf_n[1] = vr_pf_n[2] = vr_pf_pm = vr_pass = 0;
                                vr_pf_slow = vr_pf_fail = 0;
                            }
                            PROF_LOG("PROF cs split resolve/pens", vr_cs_split[0], vr_cs_split[1]);
                            PROF_LOG("PROF cs split area_ink/total", vr_cs_split[2], vr_cs_ticks);
                            for (k = 0; k < 16 && vr_cs_sites[k][0]; k++) {
                                PROF_LOG("PROF cs site line/calls", vr_cs_sites[k][0], vr_cs_sites[k][1]);
                                vr_cs_sites[k][0] = vr_cs_sites[k][1] = 0;
                            }
                            vr_cs_calls = vr_cs_split[0] = vr_cs_split[1] = vr_cs_split[2] = 0;
                        }
                        vr_fr_ticks = vr_cs_ticks = 0;
                        PROF_LOG("PROF directrow calls", vr_dr_calls, 0);
                        PROF_LOG("PROF txr attr/deco", vr_tx[0], vr_tx[1]);
                        PROF_LOG("PROF txr font/rgb", vr_tx[2], vr_tx[3]);
                        PROF_LOG("PROF txr noplanar/noglyph", vr_tx[4], vr_tx[5]);
                        PROF_LOG("PROF txr dither/covered", vr_tx[6], vr_tx[7]);
                        PROF_LOG("PROF txk attr/deco", vr_txk[0], vr_txk[1]);
                        PROF_LOG("PROF txk font/rgb", vr_txk[2], vr_txk[3]);
                        PROF_LOG("PROF txk dither/covered", vr_txk[6], vr_txk[7]);
                        PROF_LOG("PROF txa bit0/1", vr_txa[0], vr_txa[1]);
                        PROF_LOG("PROF txa bit2/3", vr_txa[2], vr_txa[3]);
                        PROF_LOG("PROF txa bit4/5", vr_txa[4], vr_txa[5]);
                        PROF_LOG("PROF txa bit6/7", vr_txa[6], vr_txa[7]);
                        for (k = 0; k < 16; k++)
                            vr_tx[k] = 0;
                        for (k = 0; k < 9; k++)
                            vr_txk[k] = 0;
                        for (k = 0; k < 8; k++)
                            vr_txa[k] = 0;
                        vr_txn[0] = vr_txn[1] = vr_tx_ticks = vr_dr_ticks = vr_dr_calls = 0;
                    }
                }
                PROF_LOG("PROF waitblit/vtfeed", vr_prof[1], c->w.prof_part[3]);
                c->w.prof_part[3] = 0;
                PROF_LOG("PROF fill/fills", vr_prof[3], vr_prof[4]);
                PROF_LOG("PROF blit/blits", vr_prof[5], vr_prof[6]);
                PROF_LOG("PROF beam/waits", vr_prof[7], vr_prof[8]);
                vr_prof[0] = vr_prof[1] = vr_prof[2] = vr_prof[3] = vr_prof[4] = vr_prof[5] = vr_prof[6] = 0;
                vr_prof[7] = vr_prof[8] = 0;
                c->w.r.n_text = 0;
            }
            PROF_LOG("PROF pkwrite/n", c->prof_pk[0], c->prof_npk[0]);
            PROF_LOG("PROF pkwait/n", c->prof_pk[1], c->prof_npk[1]);
            PROF_LOG("PROF pkother/n", c->prof_pk[2], c->prof_npk[2]);
            c->prof_pk[0] = c->prof_pk[1] = c->prof_pk[2] = 0;
            c->prof_npk[0] = c->prof_npk[1] = c->prof_npk[2] = 0;
            PROF_LOG("PROF writes/bytes", c->prof_writes, c->prof_bytes);
            PROF_LOG("PROF kitty decodes/placed", kitty_decodes, vt_kitty_placed(c->w.t));
            PROF_LOG("PROF kitty files read/deleted", kitty_files_read, kitty_files_deleted);
            PROF_LOG("PROF kitty own png decodes", vt_kitty_png_own(c->w.t), 0);
            PROF_LOG("PROF kitty anim switches/ticks", vt_kitty_frame_switches(c->w.t), c->w.prof_anim);
            c->w.prof_part[0] = c->w.prof_part[1] = c->w.prof_part[2] = 0;
            c->prof_idle = c->prof_out = c->prof_writes = c->prof_bytes = 0;
            c->w.prof_render = c->w.prof_frames = 0;
            c->w.prof_anim = 0;
            c->prof_t0 = e.ev_lo;
        }
#endif
        reply(p, DOSTRUE, 0);
        return;
    case ACTION_READ:
        if (!c->w.win && !wb_is_parked(c) && !open_window(c)) { /* parked: the grid takes it (wb_msgs) */
            reply(p, -1, ERROR_NO_FREE_STORE);
            return;
        }
        vtwin_render(&c->w); /* what was written is on screen before the read waits */
        if (c->nreads < READ_Q) {
            c->reader_shell = task_is_shell(c, p->dp_Port ? (struct Task *)p->dp_Port->mp_SigTask : 0);
            c->reads[c->nreads++] = p;
#ifdef VTCON_DEBUG
            dbg("READ task/nreads", (LONG)p->dp_Port->mp_SigTask, c->nreads);
#endif
            ahead_feed(c); /* the keys typed while nobody read: after the prompt it wrote */
            if (cc_default_step(&c->comp_default, 0,
                                p->dp_Port && (struct Task *)p->dp_Port->mp_SigTask == c->comp_armed,
                                c->w.t && !c->raw && c->edits == c->comp_edits))
                default_completion(c); /* the shell's own Read is held: the lookup gets its directory */
            service_reads(c);
        } else {
            reply(p, -1, ERROR_NO_FREE_STORE);
        }
        return;
    case ACTION_WRITE:
#if defined(VTCON_SERIAL)
        if (c->medium && p->dp_Arg2 && p->dp_Arg3 > 0) {
            /* T3 probe: what a V47 Shell writes in medium mode, 4 bytes a line */
            const UBYTE *wb = (const UBYTE *)p->dp_Arg2;
            LONG k;
            DBG("medwrite len", p->dp_Arg3, 0);
            for (k = 0; k < p->dp_Arg3 && k < 64; k += 4)
                DBG("medwrite", k, ((LONG)wb[k] << 24) | ((LONG)(k + 1 < p->dp_Arg3 ? wb[k + 1] : 0) << 16) |
                                       ((LONG)(k + 2 < p->dp_Arg3 ? wb[k + 2] : 0) << 8) |
                                       (LONG)(k + 3 < p->dp_Arg3 ? wb[k + 3] : 0));
        }
#endif
        if (!c->w.win && !wb_is_parked(c) && !open_window(c)) { /* parked: the grid takes it (wb_msgs) */
            reply(p, -1, ERROR_NO_FREE_STORE);
            return;
        }
        rip_write(c, p); /* draws it, holds it for a transfer, or starts one; replies the packet */
        return;
    case ACTION_FORCE: {
        /* The V47 Shell's answer to a medium-mode report (T3, measured on
         * 3.2): the command line it made -- a TAB completion, a history
         * line -- as Arg2 / Arg3; a leading 0x02 replaces the line being
         * edited, otherwise the text is typed in where the cursor is. The
         * line stays in the editor (shown, editable); Return sends it. */
        const UBYTE *b = (const UBYTE *)p->dp_Arg2;
        LONG n = p->dp_Arg3, k;
        if (n < 0 || !b)
            n = 0;
        if (n > 0 && b[0] == 0x02) {
            vt_u8 none = 0;
            while (c->le.pos < c->le.len)
                le_key(&c->le, VT_KEY_END, 0, &none, 0);
            le_replace_word(&c->le, 0, b + 1, (int)(n - 1));
        } else {
            for (k = 0; k < n; k++)
                if (b[k] >= 0x20)
                    le_key(&c->le, b[k], 0, &b[k], 1);
            le_command_now(&c->le); /* put in, not typed: no rest */
        }
        c->checked[0] = 0;
        check_command(c);
        reply(p, n, 0);
        return;
    }
    case ACTION_SCREEN_MODE:
        tty_leave(c); /* the Amiga way to set a mode: termios mode is over */
        DBG("screenmode", p->dp_Arg1, c->raw);
        if (c->medium && p->dp_Arg1 == 1) {
            /* medium -> raw (the V47 Shell lists completions): the line is
             * the Shell's already (the report carried it; it forces it back
             * after) -- dropped, not handed over as typed input */
            le_reset(&c->le);
            c->medium = 0;
            c->raw = 1;
            reply(p, DOSTRUE, 0);
            service_reads(c);
            return;
        }
        /* 2: the V47 medium mode -- lines edited as cooked, TAB (and the
         * history keys) reported to the reader at once (T3, DP5) */
        c->medium = p->dp_Arg1 == 2;
        if (p->dp_Arg1 == 2) {
            c->raw = 0;
            reply(p, DOSTRUE, 0);
            service_reads(c);
            return;
        }
        if (c->raw && !p->dp_Arg1) {
            c->raw = 0;
        } else if (!c->raw && p->dp_Arg1) {
            /* a partly typed line becomes input as it stands */
            in_append(c, c->le.buf, c->le.len);
            le_reset(&c->le);
            c->raw = 1;
        }
        reply(p, DOSTRUE, 0);
        service_reads(c);
        return;
    case ACTION_WAIT_CHAR:
        /* a newer WAIT_CHAR ends the older one of the same task: it is
         * stale (ixemul's select sends one per call, and one with no
         * timeout before it closes a file whose select is still out).
         * Other tasks' wait on: ixemul 80.x selects per process. */
        {
            struct DosPacket *old = (struct DosPacket *)ws_drop_task(&c->waitchar, p->dp_Port->mp_SigTask);
            if (old)
                reply(old, DOSFALSE, 0);
        }
        /* a program that looks for input sees its output on screen first,
         * not at the next frame (More and Ed feel it; CCON does the same;
         * and conbench's SYNC barrier is this packet: without the draw
         * our barrier numbers left a frame's work out) */
        vtwin_render(&c->w);
#ifdef VTCON_DEBUG
        dbg("WAIT task/timeout", (LONG)p->dp_Port->mp_SigTask, p->dp_Arg1);
        dbg("WAIT in/eof", c->in_len, c->eof);
        dbg("WAIT tty/pending", c->own.on, c->own.on ? ld_input_pending(&c->ld) : -1);
#endif
        ahead_feed(c); /* it looks for input: what was typed ahead is its */
        if (c->in_len || c->eof || closeeof_sticky(c->closing, c->raw, c->auto_open) ||
            (tty_active(c) && ld_input_pending(&c->ld))) {
            reply(p, DOSTRUE, 0);
        } else if (p->dp_Arg1 <= 0) {
            reply(p, DOSFALSE, 0); /* a poll */
        } else {
            ws_time now = now_time(c);
            struct DosPacket *old = (struct DosPacket *)ws_add(&c->waitchar, p, p->dp_Port->mp_SigTask,
                                                               now, (ULONG)p->dp_Arg1);
            if (old)
                reply(old, DOSFALSE, 0);   /* the set was full: the oldest goes */
            rearm_timer(c, now);
        }
        return;
    case ACTION_STACK:
    case ACTION_QUEUE: {
        /* ARexx PUSH / QUEUE (rexx/rexxio.h): a line into the input, at the
         * front (stack) or the end (queue), read as if typed but not shown
         * -- as the ROM CON: does (rig: rx "push 'echo pushed'; queue ...") */
        const vt_u8 *b = (const vt_u8 *)p->dp_Arg2;
        LONG n = p->dp_Arg3;
        if (n < 0 || !b)
            n = 0;
        if (n > IN_MAX - c->in_len)
            n = IN_MAX - c->in_len;
        if (p->dp_Type == ACTION_STACK && n > 0) {
            memmove(c->in + n, c->in, c->in_len);
            CopyMem((APTR)b, c->in, n);
            c->in_len += n;
        } else {
            in_append(c, b, (int)n);
        }
        reply(p, n, 0);
        service_reads(c);
        return;
    }
    case ACTION_VTCON_TCGETA:
        if (!p->dp_Arg2) {
            reply(p, DOSFALSE, ERROR_REQUIRED_ARG_MISSING);
            return;
        }
        if (tty_active(c)) {
            CopyMem(&c->ld.t, (APTR)p->dp_Arg2, sizeof(vt_termios));
            reply(p, DOSTRUE, 1); /* Res2 1: termios mode (vtcon_packets.h) */
        } else {
            /* what the window does now, in termios terms */
            vt_termios t;
            ld_defaults(&t);
            if (c->raw)
                t.c_lflag &= ~(ld_flag)(LD_ICANON | LD_ECHO | LD_ISIG | LD_IEXTEN);
            CopyMem(&t, (APTR)p->dp_Arg2, sizeof(t));
            reply(p, DOSTRUE, 0);
        }
        return;
    case ACTION_VTCON_TCSETA:
        if (!p->dp_Arg2) {
            reply(p, DOSFALSE, ERROR_REQUIRED_ARG_MISSING);
            return;
        }
        tty_enter(c, (struct Task *)p->dp_Port->mp_SigTask);
        ld_set(&c->ld, (const vt_termios *)p->dp_Arg2, (int)p->dp_Arg3);
        reply(p, DOSTRUE, 0);
        service_reads(c);
        return;
    case ACTION_VTCON_ENV:
        /* vsh: what this window tells its programs (/term, /colors) */
        if (!p->dp_Arg2 || p->dp_Arg3 < 2) {
            reply(p, DOSFALSE, ERROR_REQUIRED_ARG_MISSING);
            return;
        }
        {
            char *buf = (char *)p->dp_Arg2;
            buf[0] = buf[1] = 0;
            slash_env_list(c->term, c->colors, c->w.pers == VT_AMIGA ? "vtcon-amiga" : "", c->le.utf8, buf, p->dp_Arg3);
        }
        reply(p, DOSTRUE, 0);
        return;
    case ACTION_VTCON_COMMAND:
        /* C:UPTerm: a slash command for this window, its answer back */
        if (!p->dp_Arg2 || !p->dp_Arg3 || p->dp_Arg4 < 2 || !c->w.t) {
            reply(p, 0, ERROR_REQUIRED_ARG_MISSING);
            return;
        }
        {
            const char *line = (const char *)p->dp_Arg2;
            char *ans = (char *)p->dp_Arg3;
            ans[0] = 0;
            reply(p, slash_run(c, line, (int)strlen(line), ans, (int)p->dp_Arg4, 0), 0);
        }
        return;
    case ACTION_VTCON_INTR: {
        /* ixemul's reader caught a signal: give its waiting read back */
        struct DosPacket *rp = (struct DosPacket *)p->dp_Arg2;
        int i;
        for (i = 0; i < c->nreads && c->reads[i] != rp; i++)
            ;
        if (i == c->nreads) {
            reply(p, DOSFALSE, 0);
            return;
        }
        if (i == next_read(c))
            rtimer_stop(c); /* VTIME's timer was this read's */
        drop_read(c, i);
        reply(rp, -1, ERROR_BREAK);
        reply(p, DOSTRUE, 0);
        service_reads(c); /* the next read, if any, may wait on VTIME now */
        return;
    }
    case ACTION_VTCON_HISTORY:
        switch (p->dp_Arg2) {
        case VTCON_HIST_COUNT:
            reply(p, le_hist_count(&c->le), 0);
            return;
        case VTCON_HIST_GET:
            if (!p->dp_Arg4 || p->dp_Arg5 < 1) {
                reply(p, -1, ERROR_REQUIRED_ARG_MISSING);
                return;
            }
            reply(p, le_hist_get(&c->le, (int)p->dp_Arg3, (unsigned char *)p->dp_Arg4, (int)p->dp_Arg5), 0);
            return;
        case VTCON_HIST_ADD:
            if (p->dp_Arg4)
                le_hist_add(&c->le, (const unsigned char *)p->dp_Arg4,
                            (int)strlen((const char *)p->dp_Arg4));
            reply(p, DOSTRUE, 0);
            return;
        case VTCON_HIST_DEL:
            reply(p, le_hist_del(&c->le, (int)p->dp_Arg3) == 0 ? DOSTRUE : DOSFALSE, 0);
            return;
        case VTCON_HIST_CONFIG: {
            /* "HISTSIZE\nHISTFILESIZE\nHISTCONTROL": numbers (empty: the default), the control words */
            const char *t = (const char *)p->dp_Arg4;
            int old_max = c->le.hist_max > 0 ? c->le.hist_max : LE_HIST;
            long size = 0, fsize = 0;
            if (!t) {
                reply(p, DOSFALSE, ERROR_REQUIRED_ARG_MISSING);
                return;
            }
            while (*t >= '0' && *t <= '9')
                size = size * 10 + (*t++ - '0');
            if (*t == '\n')
                t++;
            while (*t >= '0' && *t <= '9')
                fsize = fsize * 10 + (*t++ - '0');
            if (*t == '\n')
                t++;
            c->le.hist_ctl = (strstr(t, "ignorespace") || strstr(t, "ignoreboth") ? LE_HC_IGNORESPACE : 0) |
                             (strstr(t, "erasedups") ? LE_HC_ERASEDUPS : 0);
            {
                /* the fourth line: "vi" or "emacs" (set -o), the keys of the line editor */
                const char *mode = strchr(t, '\n'), *keys = mode ? strchr(mode + 1, '\n') : 0;
                le_set_vi(&c->le, mode && !strncmp(mode + 1, "vi", 2));
                /* V92: the fifth line, the shell's key bindings (bind, .inputrc; le_set_binds) */
                le_set_binds(&c->le, keys ? (const unsigned char *)keys + 1 : 0);
            }
            c->hist_filesize = fsize;
            le_hist_limit(&c->le, (int)size);
            if ((c->le.hist_max > 0 ? c->le.hist_max : LE_HIST) > old_max) {
                if (c->hist_busy)
                    c->hist_reload = 1;
                else {
                    le_hist_clear(&c->le);
                    history_load(c);
                }
            }
            reply(p, DOSTRUE, 0);
            return;
        }
        case VTCON_HIST_FILE: {
            /* the shell's HISTFILE ("" its default): the list is that file's from now on */
            const char *f = p->dp_Arg4 ? (const char *)p->dp_Arg4 : "";
            char *name = 0;
            if (strlen(f) >= HF_MAX) {
                reply(p, DOSFALSE, ERROR_LINE_TOO_LONG);
                return;
            }
            if (p->dp_Arg3 && p->dp_Arg5 > 0) {
                /* the file it was, for the program that gives it back (amiga-pi) */
                const char *was = c->hist_file_switch ? c->hist_file_next : c->hist_file;
                strncpy((char *)p->dp_Arg3, was ? was : "", (size_t)p->dp_Arg5 - 1);
                ((char *)p->dp_Arg3)[p->dp_Arg5 - 1] = 0;
            }
            if (!strcmp(f, c->hist_file_switch ? (c->hist_file_next ? c->hist_file_next : "")
                                               : (c->hist_file ? c->hist_file : ""))) {
                reply(p, DOSTRUE, 0);
                return;
            }
            if (*f && !(name = (char *)AllocVec(strlen(f) + 1, MEMF_ANY))) {
                reply(p, DOSFALSE, ERROR_NO_FREE_STORE);
                return;
            }
            if (name)
                strcpy(name, f);
            if (c->hist_file_switch && c->hist_file_next)
                FreeVec(c->hist_file_next);
            c->hist_file_next = name;
            c->hist_file_switch = 1;
            hist_file_take(c);
            reply(p, DOSTRUE, 0);
            return;
        }
        case VTCON_HIST_CLEAR:
            le_hist_clear(&c->le);
            reply(p, DOSTRUE, 0);
            return;
        }
        reply(p, DOSFALSE, ERROR_ACTION_NOT_KNOWN);
        return;
    case ACTION_VTCON_NREAD:
        ahead_feed(c);
        if (tty_active(c))
            reply(p, ld_nread(&c->ld), 0);
        else
            reply(p, c->raw ? c->in_len : line_end(c), 0);
        return;
    case ACTION_VTCON_GWINSZ:
        if (!p->dp_Arg2 || !c->w.t) {
            reply(p, DOSFALSE, p->dp_Arg2 ? ERROR_OBJECT_NOT_FOUND : ERROR_REQUIRED_ARG_MISSING);
            return;
        }
        {
            vt_winsize *ws = (vt_winsize *)p->dp_Arg2;
            ws->ws_row = (unsigned short)vt_rows(c->w.t);
            ws->ws_col = (unsigned short)vt_cols(c->w.t);
            ws->ws_xpixel = (unsigned short)(ws->ws_col * c->w.r.cw);
            ws->ws_ypixel = (unsigned short)(ws->ws_row * c->w.r.ch);
        }
        reply(p, DOSTRUE, 0);
        return;
    case ACTION_VTCON_SWINSZ:
        reply(p, DOSFALSE, ERROR_ACTION_NOT_KNOWN); /* a window's size is the window's */
        return;
    case ACTION_VTCON_HOLD:
        hold_task(c, (struct Task *)p->dp_Arg2, p->dp_Arg3 != 0);
        reply(p, DOSTRUE, 0);
        service_reads(c);
        return;
    case ACTION_VTCON_WORDS:
        take_words(c, p);
        reply(p, DOSTRUE, 0);
        return;
    case ACTION_VTCON_COMPLETE:
        comp_words(c, p);
        reply(p, DOSTRUE, 0);
        return;
    case ACTION_CHANGE_SIGNAL:
        brk_change(&c->brk, (struct MsgPort *)p->dp_Arg2);
        reply(p, DOSTRUE, 0);
        return;
    case ACTION_DISK_INFO: {
        struct InfoData *id = (struct InfoData *)BADDR(p->dp_Arg1);
        LONG i;
        if (!c->w.win && !wb_is_parked(c))
            open_window(c); /* as V47's con-handler does: the caller wants the window */
        c->auto_held = 1;   /* the caller has the window: AUTO no longer shuts it */
        for (i = 0; i < (LONG)sizeof(*id); i++)
            ((UBYTE *)id)[i] = 0;
        id->id_DiskType = 0x434F4E00L; /* 'CON\0' (no NDK name; value unverified against the ROM) */
        id->id_VolumeNode = (BPTR)wbpark_disk_window(wb_is_parked(c), c->w.win);
        id->id_InUse = (LONG)rom_console(c);
        reply(p, DOSTRUE, 0);
        return;
    }
    case ACTION_UNDISK_INFO:
        /* V47: AUTO shuts the window on its close gadget again (ROM 40.x
         * does not know the packet and keeps the window for good) */
        c->auto_held = 0;
        reply(p, DOSTRUE, 0);
        return;
    case ACTION_IS_FILESYSTEM:
        reply(p, DOSFALSE, 0);
        return;
    case ACTION_FLUSH:
        reply(p, DOSTRUE, 0);
        return;
    case ACTION_SEEK:
        reply(p, -1, ERROR_ACTION_NOT_KNOWN);
        return;
    default:
        reply(p, DOSFALSE, ERROR_ACTION_NOT_KNOWN);
        return;
    }
}

/* The host's own shell ended while other tabs live: its tab goes from the
 * bar, its session (engine, menus) goes, the window stays for the others. */
static void host_retire(con *c)
{
    tab_remove(c, c);
    c->host_only = 1;
    winch_remove(c); /* this session posts no more sizes, and the node must not outlive the con */
    find_close(c);
    sel_close(c);
    kc_cyc_end(c);
    if (c->menustrip) {
        FreeMenus(c->menustrip); /* tab_remove put another tab's strip on the window */
        c->menustrip = 0;
    }
    vtwin_detach(&c->w);
    le_unbind(&c->le); /* the line editor's engine went with it */
}

/* ---- main ---------------------------------------------------------------------------- */

static LONG handler_main(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    struct DosPacket *p;
    con *c;

    WaitPort(&me->pr_MsgPort);
    p = (struct DosPacket *)GetMsg(&me->pr_MsgPort)->mn_Node.ln_Name; /* the startup packet */
    c = (con *)AllocVec(sizeof(con), MEMF_ANY | MEMF_CLEAR);
    if (!c)
        return 0; /* cannot even reply: DOS will see the process end */
    c->port = &me->pr_MsgPort;
    c->reader_shell = 1; /* until the first read says who reads */

    DOSBase = (struct DosLibrary *)OpenLibrary((STRPTR)"dos.library", 39);
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 39);
    /* diskfont.library: opened by the worker that loads a font from disk (render/vtwin.c disk_font) */
    GadToolsBase = OpenLibrary((STRPTR)"gadtools.library", 39);
    LayersBase = OpenLibrary((STRPTR)"layers.library", 39);
    /* optional: without it a Workbench reset waits on our window (wb_msgs) */
    ScreenNotifyBase = OpenLibrary((STRPTR)SCREENNOTIFY_NAME, SCREENNOTIFY_VERSION);
    wb_client_add(c);
    c->timer_port = CreateMsgPort();
    if (c->timer_port) {
        c->timer = (struct timerequest *)CreateIORequest(c->timer_port, sizeof(struct timerequest));
        if (c->timer && !OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)c->timer, 0)) {
            c->timer_open = 1;
            TimerBase = c->timer->tr_node.io_Device;
            /* VTIME's timer: the same unit, its own request */
            c->rtimer = (struct timerequest *)CreateIORequest(c->timer_port, sizeof(struct timerequest));
            if (c->rtimer) {
                c->rtimer->tr_node.io_Device = c->timer->tr_node.io_Device;
                c->rtimer->tr_node.io_Unit = c->timer->tr_node.io_Unit;
            }
            c->ztimer = (struct timerequest *)CreateIORequest(c->timer_port, sizeof(struct timerequest));
            if (c->ztimer) {
                c->ztimer->tr_node.io_Device = c->timer->tr_node.io_Device;
                c->ztimer->tr_node.io_Unit = c->timer->tr_node.io_Unit;
            }
        }
    }
    c->ld.echo = tty_echo;
    c->ld.signal = tty_signal;
    c->ld.user = c;
    ld_init(&c->ld);
    vtwin_init(&c->w, &host, c); /* the frame clock */
    c->kc_style = LE_KC_WINDOW; /* KingCON's defaults, before any profile */
    c->kc_cache = 1;
    if (!OpenDevice((STRPTR)"console.device", (ULONG)CONU_LIBRARY, (struct IORequest *)&c->lib_io, 0))
        ConsoleDevice = c->lib_io.io_Device; /* RawKeyConvert; the same device for every process */
    if (!DOSBase || !IntuitionBase || !GfxBase || !ConsoleDevice || !LayersBase) {
        if (DOSBase)
            ReplyPkt(p, DOSFALSE, ERROR_NO_FREE_STORE);
        FreeVec(c);
        return 0;
    }
    if (!vers[0])
        return 0; /* keeps the $VER string linked in */
    DBG("startup", p->dp_Type, p->dp_Arg3);
#ifdef VTCON_DEBUG
    dbg_port = c->port;
#endif
    DBG_FLUSH(); /* opens the log while no Open is pending */
    /* DOS sends the Open that started us to dn_Task, so it is set now and
     * cleared again after that first Open (see packet()): every later
     * Open of XCON: then starts its own process and window, as CON: does. */
    c->node = (struct DeviceNode *)BADDR(p->dp_Arg3);
    if (c->node)
        c->node->dn_Task = c->port;
    ReplyPkt(p, DOSTRUE, 0);
    c->conf = (upconf *)AllocVec(sizeof(upconf), MEMF_ANY | MEMF_CLEAR);
    config_load(c); /* ENVARC:up-term/up-term, read by a worker (see above) */
    watch_start(c); /* and its changes, live (watch_worker) */

    for (;;) {
        ULONG wait = 1UL << c->port->mp_SigBit, waited;
        struct Message *m;
        if (c->own_win)
            wait |= 1UL << c->own_win->UserPort->mp_SigBit;
        if (c->tab_port)
            wait |= 1UL << c->tab_port->mp_SigBit;
        if (c->tab_reply)
            wait |= 1UL << c->tab_reply->mp_SigBit;
        if (c->timer_port)
            wait |= 1UL << c->timer_port->mp_SigBit;
        if (c->comp_port)
            wait |= 1UL << c->comp_port->mp_SigBit;
        wait |= vtwin_sigmask(&c->w);
        if (c->find_port)
            wait |= 1UL << c->find_port->mp_SigBit;
        if (c->watch_port)
            wait |= 1UL << c->watch_port->mp_SigBit;
        if (c->rs && c->rs->port)
            wait |= 1UL << c->rs->port->mp_SigBit;
        if (c->sel_port)
            wait |= 1UL << c->sel_port->mp_SigBit;
        if (c->req_port)
            wait |= 1UL << c->req_port->mp_SigBit;
        if (c->sn_port)
            wait |= 1UL << c->sn_port->mp_SigBit;
        own_screen_retry(c); /* an AUTO window's screen a visitor kept open */
        screen_pending(c);   /* a /screen from C:UPTerm (a packet, not a key) */
        sync_size(c);        /* echo and keys move the cursor too */
        /* No trace lines in the loop itself: each log Write's reply re-arms
         * our DOS signal, so a trace here wakes the loop forever and filled
         * RAM: on the rig (2026-09-29). */
#ifdef VTCON_PROF
        {
            struct EClockVal e0, e1;
            ReadEClock(&e0);
            wait = Wait(wait);
            ReadEClock(&e1);
            c->prof_idle += e1.ev_lo - e0.ev_lo;
        }
#else
        wait = Wait(wait);
#endif
        while ((m = GetMsg(c->port)))
#ifdef VTCON_PROF
        {
            struct DosPacket *pk = (struct DosPacket *)m->mn_Node.ln_Name;
            struct EClockVal p0, p1;
            int k = pk->dp_Type == ACTION_WRITE ? 0 : pk->dp_Type == ACTION_WAIT_CHAR ? 1 : 2;
            ReadEClock(&p0);
            packet(c, pk);
            ReadEClock(&p1);
            c->prof_pk[k] += p1.ev_lo - p0.ev_lo;
            c->prof_npk[k]++;
        }
#else
            packet(c, (struct DosPacket *)m->mn_Node.ln_Name);
#endif
        wb_msgs(c); /* first: the library waits for our reply before the Workbench closes */
        req_service(c);
        if (!(wait & ~(1UL << c->port->mp_SigBit)) && c->w.frame_open && !c->w.dragging) {
            /* only a DOS packet woke us: no other port has a message, no
             * timer is done, the frame is not due (each has its signal in
             * the mask above). A flood of small writes paid for a dozen
             * empty checks each (conbench bytewise: 0.53 ms a write
             * against CCON's 0.37; S1) */
            service_reads(c);
            if (c->opens > 0 || !c->ever_opened)
                continue;
        } else {
        waited = vtwin_tick(&c->w); /* the frame clock: draw what is due, blink */
        copper_news(c); /* a copper refusal from a settings apply or the window's open */
        if (waited && c->tm)
            theme_menu_wait(c, waited); /* /theme's list: has the bar rested? */
        if (waited && c->le.cmd_rest_us > 0)
            command_wait(c, waited); /* W44: the command word's keys rested? */
        find_idcmp(c); /* the find prompt, while it is open */
        sel_idcmp(c);  /* KingCON's selection window, while it is open */
        watch_take(c); /* the profile file changed: this window's profile, live */
        rip_msgs(c);   /* a RIP transfer: its answers, the packets it used up */
        host_msgs(c);  /* tabs: registering, leaving, asking (the host) */
        tab_msgs(c);   /* tabs: events and show/hide from the host (a tab) */
        tab_replies(c);
        rest_poll(c);  /* a saved split: built again once the shell reads */
        idcmp(c);
        if (c->comp_port)
            finish_completion(c);
        if (c->ztimer_busy && CheckIO((struct IORequest *)c->ztimer)) {
            WaitIO((struct IORequest *)c->ztimer);
            c->ztimer_busy = 0;
            if (c->own_win && wbpark_raise_pending(&c->wb)) {
                wb_raise(c, wbpark_retry(&c->wb, wb_in_front(c->own_win),
                                         IntuitionBase->ActiveWindow == c->own_win, wb_user_other(c)));
                if (wbpark_raise_pending(&c->wb))
                    ztimer_start(c);
            }
        }
        if (c->rtimer_busy && CheckIO((struct IORequest *)c->rtimer)) {
            WaitIO((struct IORequest *)c->rtimer);
            c->rtimer_busy = 0;
            c->rtimer_fired = 1; /* VTIME is up: the waiting read takes what there is */
        }
        if (c->timer_busy && CheckIO((struct IORequest *)c->timer)) {
            /* the waiters whose time it is hear "no"; the timer goes on
             * for the next */
            struct DosPacket *d;
            ws_time now;
            WaitIO((struct IORequest *)c->timer);
            c->timer_busy = 0;
            now = now_time(c);
            while ((d = (struct DosPacket *)ws_expired(&c->waitchar, now)) != 0)
                reply(d, DOSFALSE, 0);
            rearm_timer(c, now);
        }
        service_reads(c);
        }
        /* Done when every handle is closed -- but only after the first Open:
         * before it, opens is 0 too (a wake-up between the startup packet and
         * that Open used to end the handler, leaving dn_Task at a dead port). */
        if (c->ever_opened && c->opens <= 0 && (!c->wait_close || c->closing) && !c->nreads &&
            !c->comp_busy && !c->check_busy && !c->ghost_busy && !c->hist_busy && !c->splits_busy &&
            !c->host_only) { /* a worker holds our request */
            if (c->own_win && tabslot_all(c->slots, c->ntabs) >= 2) {
                /* our own shell ended, other tabs or panes live: their
                 * window stays ours until the last one goes; our session
                 * goes now (a slot count alone closed the window under a
                 * split's other pane) */
                host_retire(c);
                continue;
            }
            break;
        }
        if (c->host_only && !c->ntabs && !c->splits_busy)
            break; /* the last tab went (and the split file is written) */
    }
    if (c->host_only) {
        /* host_retire took the session, not the window's parts: the
         * SIGWINCH input handler (is_Data = c, freed below), the ROM
         * console unit and the scroll bar go before the window does.
         * Leaving the handler on input.device's list let it read the
         * freed con on every later input event: a hang a few split
         * cycles later (thoughts/spot/crash/accum.md). */
        c->winch_closing = 1;
        window_parts_close(c);
        ua_set(c, 0); /* the window may close while it has focus: no INACTIVEWINDOW follows */
        req_drop(c);
        CloseWindow(c->own_win);
        c->own_win = 0;
        if (c->locked) {
            UnlockPubScreen(0, c->locked);
            c->locked = 0;
        }
        own_screen_close(c);
    } else {
        vtwin_render(&c->w);
        close_window(c);
    }
    while (own_screen_retry(c)) {
        /* our screen still has another program's window on it: the
         * process stays until that closes (DOS sends it nothing more: a
         * new Open starts a new process) */
        int f;
        for (f = 0; f < 25; f++)
            WaitTOF();
    }
    if (c->tab_port && !c->is_tab) {
        RemPort(c->tab_port);
        DeleteMsgPort(c->tab_port);
        c->tab_port = 0;
    }
    tab_replies(c);
    if (c->tab_reply)
        DeleteMsgPort(c->tab_reply);
    vtwin_cleanup(&c->w);
    Forbid();
    if (c->node && c->node->dn_Task == c->port)
        c->node->dn_Task = 0; /* never leave DOS a port that is going away */
    Permit();
    rip_stop(c);
    watch_stop(c);
    le_free(&c->le);
    le_ahead_free(&c->ahead);
    forget_words(c);
    kc_cyc_end(c);
    if (c->kc_snap)
        FreeVec(c->kc_snap);
    if (c->save_work)
        FreeVec(c->save_work);
    if (c->comp) {
        if (c->comp->data)
            FreeVec(c->comp->data);
        FreeVec(c->comp);
    }
    if (c->check)
        FreeVec(c->check);
    if (c->ghost)
        FreeVec(c->ghost);
    if (c->splits) {
        if (c->splits->data)
            FreeVec(c->splits->data);
        FreeVec(c->splits);
    }
    if (c->rest)
        FreeVec(c->rest);
    if (c->menu)
        FreeVec(c->menu);
    if (c->tm)
        FreeVec(c->tm);
    if (c->theme_file)
        FreeVec(c->theme_file);
    if (c->hist) {
        if (c->hist->data)
            FreeVec(c->hist->data);
        FreeVec(c->hist);
    }
    if (c->hist_file)
        FreeVec(c->hist_file);
    if (c->hist_file_next)
        FreeVec(c->hist_file_next);
    complete_warm_forget(FindTask(0)); /* its signal is the port's */
    complete_path_end(c->path); /* every lookup has ended: a warm-up may still hold it */
    c->path = 0;
    if (c->comp_port)
        DeleteMsgPort(c->comp_port);
    /* a WAIT_CHAR still held is answered, and its timer stopped, before
     * the timer goes: a request left on the closed device was written to
     * freed memory when it came due (rig: tmux, then screen, trashed the
     * Workbench), and its process waited for the answer for ever */
    finish_waitchar(c, DOSFALSE);
    stop_timer(c);
    rtimer_stop(c);
    if (c->rtimer)
        DeleteIORequest((struct IORequest *)c->rtimer);
    c->rtimer = 0;
    if (c->timer_open) {
        CloseDevice((struct IORequest *)c->timer);
        c->timer_open = 0;
    }
    if (c->timer)
        DeleteIORequest((struct IORequest *)c->timer);
    if (c->timer_port)
        DeleteMsgPort(c->timer_port);
    if (ConsoleDevice)
        CloseDevice((struct IORequest *)&c->lib_io); /* CONU_LIBRARY must be closed too (matrix 6.2) */
    if (GadToolsBase)
        CloseLibrary(GadToolsBase);
    wb_client_remove(c);
    if (ScreenNotifyBase)
        CloseLibrary(ScreenNotifyBase);
    CloseLibrary(LayersBase);
    CloseLibrary((struct Library *)GfxBase);
    CloseLibrary((struct Library *)IntuitionBase);
    CloseLibrary((struct Library *)DOSBase);
    if (c->conf)
        FreeVec(c->conf);
    if (c->theme_text)
        FreeVec(c->theme_text);
    req_drop(c);
    if (c->km_user) {
        keymap *gone = 0;
        Forbid();
        if (--g_km_users == 0) { /* the last window: the table goes, a later open loads it again */
            gone = g_km;
            g_km = 0;
            g_km_ready = 0;
            g_km_claim = 0;
        }
        Permit();
        if (gone) {
            keymap_free(gone);
            FreeVec(gone);
        }
    }
    FreeVec(c);
    return 0;
}
