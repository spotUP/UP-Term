/* amconf_core: Patina's own settings file (ENVARC:Patina/prefs, ENV:Patina/prefs), in the upconf syntax of
 * the UP-Term file. This table is the one list of the keys and their defaults: the commodity, patina-gui,
 * patina-index, the preferences window, the migration and UP-Term Prefs' legacy strip all walk it. No DOS
 * calls: the file operations come in as callbacks (plan 2026-10-25-patina-own-prefs.md). */
#ifndef AMCONF_CORE_H
#define AMCONF_CORE_H

#include "../config/upconf.h"
#include "../prefs/prefs_core.h"

enum {
    AM_MUSIC,   /* patina-music-drawers: path list */
    AM_DEMO,    /* patina-demo-drawers: path list */
    AM_HIDE,    /* patina-hide-drawers: path list */
    AM_FONT,    /* patina-menu-font: name:size, empty = the built-in font */
    AM_ICONS,   /* patina-app-icons: generic, amiga, none */
    AM_STYLE,   /* menu-style: graphical, text, minimal */
    AM_SKIP,    /* patina-index-skip: path list */
    AM_VOLUMES, /* patina-index-volumes: volume list */
    AM_TERMMENU, /* menu-in-terminal: text, graphical */
    AM_GTHEME,  /* patina-gui-theme: the drawn menu's Omarchy theme name (gthemes_core.h) */
    AM_TILEGAP, /* tile-gap: AmTile's gap between tiled windows, pixels (0..AM_TILEGAP_MAX), no Prefs gadget */
    AM_TILELAYOUT, /* tile-layout: AmTile's layout word (dwindle, master-stack, ...); validated by tile_layout_parse, no Prefs gadget */
    AM_TILERATIO,  /* tile-ratio: AmTile's main-window share in percent (AM_TILERATIO_MIN..MAX), no Prefs gadget */
    AM_TILENMASTER, /* tile-nmaster: AmTile's number of master windows (1..AM_TILENM_MAX), no Prefs gadget */
    AM_AGENT,   /* ai-agent: the AI agent super+l opens (claude, pi); the word-to-tab table is handler/tabprog.h, no Prefs gadget */
    AM_SHOTDIR, /* shot-dir: the drawer the screenshots (CAP screen|window|region) land in; empty = RAM:Shots, no Prefs gadget */
    AM_DESK,    /* desktop-theme: master switch of the native desktop theme (off/on, default on: a fresh install gets pointer.prefs and icontrol.prefs); no Prefs gadget */
    AM_DESKPAL, /* desktop-palette: part switch (default on under the master); these four are in desk_core target order */
    AM_DESKBACK, /* desktop-backdrop */
    AM_DESKPTR, /* desktop-pointer */
    AM_DESKLBL, /* desktop-labels */
    AM_FLAT,    /* flat-system-look: the flat window frame glyphs (patina-flat, off/on, default on: a header-only prefs file after install is the full flat look) */
    AM_FLATGAD, /* flat-window-gadgets: the flat window gadgets (off/on, default on) */
    AM_FLATSIZE, /* flat-border-size: stock, thin (the window border and title size) */
    AM_ICONSTYLE, /* icon-style: filled (default, Phosphor Fill) or outline (Lucide); the set patina-icons APPLY splices */
    AM_ICONTEXT, /* icon-text: the icon label text mode in the WB font prefs, plain (default), outline or shadow (desk_font_pens) */
    AM_BORDERBLANK, /* border-blank: native screens show black outside the picture (off/on, default on); borderblank_patch.c */
    AM_UIAA,    /* ui-antialias: UI text (menus, titles, gadget labels, window text, icon labels, bitmap fonts) drawn smoothed (off/on, default on) */
    AM_FLATPRIV, /* flat-private-screens: windows on every screen get flat frames, private screens too (off/on, default on); a screen-themes exclude rule matching the screen title keeps stock frames */
    AM_WELCOME, /* welcome-shown: the first-start welcome window was shown and ticked "don't show again" (off/on, default off); no Prefs gadget */
    AM_SCREENTHEMES, /* screen-themes: per-screen themes from ENVARC:Patina/screen-themes (off/on, default on; off = only Workbench gets the main theme); no Prefs gadget */
    AM_COPPER,  /* copper-colours: off (default), bar, bar-title, bar-title-backdrop; Patina's piccopper bands (copper/cband.h, thoughts/spot/patina-copper-pens-design.md) */
    AM_NKEYS
};

/* Who owns a key (settings_def.c, the owner field of each Patina row), and so which file holds it:
 * look and shared keys live in prefs_paths_look (ENVARC:Patina/prefs), WM keys in prefs_paths_wm
 * (ENVARC:Dovetail/prefs). Shared keys have no copy: the WM reads them from the look file. */
enum { AM_OWN_LOOK = 1, AM_OWN_WM = 2, AM_OWN_SHARED = 4 };
#define AM_OWN_ALL (AM_OWN_LOOK | AM_OWN_WM | AM_OWN_SHARED)
/* The keys this program writes: a save leaves every other key, in either file, as it stands.
 * Set on the compiler line (Patina: -DAMCONF_OWN=5, look and shared); UP-Term and Dovetail write all. */
#ifndef AMCONF_OWN
#define AMCONF_OWN AM_OWN_ALL
#endif
extern int amconf_own; /* AMCONF_OWN; the host tests change it */

typedef struct am_key {
    const char *name;
    const char *def; /* the value of an absent key; a key at its default is not written */
    int owner;       /* AM_OWN_* */
} am_key;
/* The keys, in AM_* order, read from the settings table (prefs/settings_def.c) on the first use: the table
 * is the one place a key's name and default are written. am_keys[k] reads as an array. */
const am_key *amconf_keys(void);
#define am_keys (amconf_keys())

/* every key's value as text; the enumerated ones read through amconf_icons / amconf_style */
typedef struct am_prefs {
    char val[AM_NKEYS][UC_MAX_VALUE];
} am_prefs;

void amconf_defaults(am_prefs *out);
/* the keys of the default profile of buf (len bytes), the others at their defaults. A file in the Patina
 * file's format, and the UP-Term file's keys alike: both keep the keys in "[profile default]". Always 1. */
int amconf_parse(const char *buf, long len, am_prefs *out);
/* amconf_parse by its other name where the text is the old UP-Term file (the migration reads it so) */
int amconf_legacy(const char *upterm_buf, long len, am_prefs *out);
/* the file text for p: a header line, then the keys that differ from their defaults. Length (no NUL), -1
 * when cap is too small */
long amconf_serialize(const am_prefs *p, char *buf, long cap);
/* The file text for p merged into old (old_len < 0: no file yet, a header line starts it): only the keys whose
 * owner is in own change, each where it stands (set, or removed at its default); every other key, comment
 * and profile of old is written back as read (prefs_stage's rule). Length, -1 when cap is too small or old
 * did not fit the parse table (a save would lose what did not fit). */
long amconf_merge(const am_prefs *p, int own, const char *hdr, const char *old, long old_len, char *buf, long cap);
/* the enumerated keys as UC_ICONS_* and UC_MENU_*, by the shared readers */
int amconf_icons(const am_prefs *p);
int amconf_style(const am_prefs *p);
int amconf_term_menu(const am_prefs *p);   /* UC_TERMMENU_* */
/* the flat rows as their index into the value list (0 off / stock / line, 1 on / thin / block) */
int amconf_flat_index(const am_prefs *p, int key);
/* 1 when icon-style is "outline" (the Lucide set), 0 for "filled" and anything else */
int amconf_icon_outline(const am_prefs *p);
/* icon-text as DK_ICONTEXT_* value (0 plain, 1 outline, 2 shadow); anything else is plain */
int amconf_icon_text(const am_prefs *p);
/* copper-colours as an index: 0 off, 1 bar, 2 bar and title, 3 bar, title and backdrop (unknown: off) */
int amconf_copper(const am_prefs *p);
/* ai-agent as the raw word; empty -> the default "claude". handler/tabprog.h (tabprog_agent_tab) maps it to a tab */
const char *amconf_agent(const am_prefs *p);
/* shot-dir as the raw path; empty -> the default "RAM:Shots" */
const char *amconf_shot_dir(const am_prefs *p);
/* the desktop targets to write: 0 when desktop-theme is off, else bit t (desk_core target t) for each part switched on; the icontrol
 * bit (4) when flat-border-size is thin */
unsigned amconf_desk_mask(const am_prefs *p);
/* 1 when the desktop-theme master switch is on (whatever its parts) */
int amconf_desk_master(const am_prefs *p);
/* FLAT-PENS-LIVE: 1 when the palette write carries the flat pen map: flat-system-look on (the old patina-flat-pens key is folded
 * into it); else 0, the stock map. Independent of desktop-theme: desk_dos_apply writes the pens itself (desk_pens_sync) */
int amconf_desk_flat_pens(const am_prefs *p);
#define AM_TILEGAP_MAX 64
/* tile-gap as a number: whole digits 0..AM_TILEGAP_MAX, anything else the default of the key */
int amconf_tile_gap(const am_prefs *p);
#define AM_TILERATIO_MIN 20
#define AM_TILERATIO_MAX 80
#define AM_TILENM_MAX 8
/* tile-layout as the raw word; empty -> the default "dwindle". tile_layout_parse validates it (no tile_core dependency here) */
const char *amconf_tile_layout(const am_prefs *p);
/* tile-ratio: whole digits AM_TILERATIO_MIN..MAX, anything else the default of the key */
int amconf_tile_ratio(const am_prefs *p);
/* tile-nmaster: whole digits 1..AM_TILENM_MAX, anything else the default of the key */
int amconf_tile_nmaster(const am_prefs *p);

/* The Prefs editor's view of the file: the six keys its Patina page shows, to and from its field set. The
 * keys it does not show (index skip, volumes) stay as they were in the am_prefs it writes back. */
void amconf_to_fields(const am_prefs *p, prefs_fields *f);
void amconf_from_fields(am_prefs *p, const prefs_fields *f);

/* the migration decision: the marker is the ENVARC: file of the new name being absent (never the ENV: one,
 * OS 3.2 answers a lookup there with the ENVARC: copy) */
int amconf_need_migrate(int envarc_new_exists);

/* Remove the eight legacy keys from the "default" profile of an UP-Term upconf (UP-Term Prefs Save does, so
 * the old file stops carrying settings Patina no longer reads there). Returns how many were present. */
int amconf_strip_legacy(upconf *c);

/* Callbacks of the DOS side (and the tests' memory file system). */
typedef long (*amconf_read_fn)(void *ctx, const char *path, char *buf, long cap); /* length, -1 missing */
typedef struct amconf_io {
    const prefs_fs *fs;
    amconf_read_fn read;
    int (*dir)(const prefs_paths *, int t); /* make the drawer of a target */
    /* every file name in drawer dir, each handed to add(ud, name); 1 when the drawer was read. 0 (unset)
     * where nothing lists drawers: the theme list is then empty. */
    int (*list)(const char *dir, void (*add)(void *ud, const char *file), void *ud);
    /* the memory of a borrowed am_prefs (amconf_borrow_with): the DOS side fills AllocVec / FreeVec; left 0, malloc / free */
    void *(*alloc)(unsigned long n);
    void (*release)(void *p);
} amconf_io;

/* where the values came from */
enum { AMCONF_DEFAULTS = -1, AMCONF_ENV, AMCONF_ENVARC, AMCONF_LEGACY_ENV, AMCONF_LEGACY_ENVARC };
/* Each key from its home file: the look and shared keys from ENV:Patina/prefs, else ENVARC:Patina/prefs; the
 * WM keys from ENV:Dovetail/prefs, else ENVARC:, else (no WM file yet, before the split) the look file; with
 * neither file, the UP-Term file (ENV: then ENVARC:). The source taken: the look file's, else the WM file's. */
int amconf_load_with(const amconf_io *io, am_prefs *out);

/* Save p to ENVARC: then ENV: (keep 0: ENV: only, "Use"), each key the program owns (amconf_own) merged
 * into its home file. The WM file is not made while its keys still equal the values read from the look file
 * (Dovetail's first start copies the old drawer only when ENVARC:Dovetail is absent). A prefs_save_at
 * result; *failed the target. */
int amconf_save_with(const amconf_io *io, const am_prefs *p, int keep, int *failed);

/* The Prefs editor's save of its Patina page: the six fields over *cur (the keys the page does not show stay as
 * loaded), written to Patina's file when they changed or when *src says they were only read from the old UP-Term
 * file (the save of that file drops them, so they must already be in their store). On success *cur and *src
 * are what the files now hold. A prefs_save_at result. Call it BEFORE saving the UP-Term file. */
int amconf_save_fields_with(const amconf_io *io, am_prefs *cur, int *src, const prefs_fields *f, int keep, int *failed);

/* An am_prefs is 4640 bytes; a function holding one by value keeps a 4.6 KB frame while it runs and the frames add up
 * along a call chain (a restart overran a 16 KB stack, rig 177). Invariant: no function holds a settings struct by
 * value. A caller borrows a loaded copy from the heap and gives it back on every path out (one exit, or return before
 * the work that follows): p = amconf_borrow_with(io); ... amconf_return_with(io, p);
 * Never NULL: when no memory is left the defaults come back in a shared static (read it, do not rely on a write
 * surviving). A borrow is private to its caller. amconf_return_with(io, 0) is a no-op. */
am_prefs *amconf_borrow_with(const amconf_io *io);
void amconf_return_with(const amconf_io *io, am_prefs *p);

enum { AMCONF_MIG_NONE, AMCONF_MIG_DONE, AMCONF_MIG_FAILED };
/* Startup migration: the ENVARC: file absent: the legacy keys (or defaults) written to it and to ENV:, the
 * file existing even with no key so the next start does nothing. Both there: nothing, the new file wins. A
 * failed write returns AMCONF_MIG_FAILED (the caller logs one line; the load chain keeps reading legacy). */
int amconf_migrate_with(const amconf_io *io);

#endif
