/* prefs_core: the UP-Term Prefs editor's model, with no OS calls, so the
 * rules that decide what reaches the user's file are host-tested
 * (tests/test_prefs.c) and prefs/upprefs.c is only the window.
 *
 * Three rules live here:
 *   - a file the editor cannot hold whole (over UC_MAX_FILE, or more
 *     profiles / keys than upconf has room for) is loaded read-only: a Save
 *     would write back less than it read;
 *   - an edit is staged on a copy of the table and serialised there; the
 *     table the editor holds changes only after the file is in place;
 *   - the file is replaced through a temporary file and renames, so until
 *     the new file is complete and installed the old one stays where the
 *     handler reads it.
 *
 * Portable C89, as config/upconf.c.
 */
#ifndef PREFS_CORE_H
#define PREFS_CORE_H

#include "../config/upconf.h"

/* The fields of one profile as the editor shows them. The strings are the
 * file's own text (an empty one: the key is not written, the handler's
 * built-in stands); the palette is one six-digit hex field per entry. */
typedef struct prefs_fields {
    char font[UC_MAX_VALUE];
    char fallback[UC_MAX_VALUE]; /* font-fallback: outline font for glyphs the font lacks */
    char screenmode[UC_MAX_VALUE];  /* screen-mode: 0xID ("" = the Workbench's) */
    char screendepth[UC_MAX_VALUE]; /* screen-depth: n ("" = 4, or 8 on a card) */
    char sb[UC_MAX_VALUE];
    char curcol[UC_MAX_VALUE];
    char fg[UC_MAX_VALUE];
    char bg[UC_MAX_VALUE];
    char selfg[UC_MAX_VALUE];
    char selbg[UC_MAX_VALUE];
    char term[32];                  /* term: TERM for programs vsh starts in the window ("": vtcon) */
    char colors[8];                 /* colors: rgb | 256 | 16 ("": not told) -- COLORTERM, TERM for 16 */
    char linkopen[UC_MAX_VALUE];    /* link-open: the command for an OSC 8 link, %s the URL */
    char pal[16][16];
    int cursor;     /* PREFS_CURSOR_* */
    int bell;       /* PREFS_BELL_* */
    int blink, bold, meta_alt, copy_sel, wheel, reflow, music; /* 0 / 1 */
    int scrollbar;  /* the scroll bar in a sizable window's border (default on) */
    int win_title; /* window-title: with the border off, the title bar (close gadget) stays (default off: a bare window) */
    int win_border; /* window-border: the window's border, title bar and gadgets (default on; off: the text gets the whole window) */
    int completion; /* PREFS_COMPLETE_* */
    int screen;     /* PREFS_SCREEN_*: screen = workbench | own | fullscreen */
    int aspect;     /* font-aspect: the font fitted to the screen's aspect (on by default) */
    int backspace_bs; /* backspace = bs: the key sends ^H; 0: del, ^? (the default) */
    int clipboard;  /* PREFS_CLIP_*: program-clipboard, what OSC 52 may do */
    int rip;        /* PREFS_RIP_*: rip, RIP file transfers (off, on, auto; auto by default) */
    /* the Patina menu's keys: always the [default] profile's, whichever profile is edited (patina/gui.c
     * reads them there); empty = key absent */
    char am_music[UC_MAX_VALUE];    /* patina-music-drawers */
    char am_demo[UC_MAX_VALUE];     /* patina-demo-drawers */
    char am_hide[UC_MAX_VALUE];     /* patina-hide-drawers */
    char am_font[UC_MAX_VALUE];     /* patina-menu-font, "name:size" as the font key */
    char am_gtheme[UC_MAX_VALUE];   /* patina-gui-theme: the drawn menu's Omarchy theme name */
    int am_icons;                   /* patina-app-icons: UC_ICONS_* (generic glyphs, amiga .info images, none) */
    int am_termmenu;                /* menu-in-terminal: UC_TERMMENU_* (text, graphical) */
    int am_flat;                    /* flat-system-look: index of off, on */
    int am_flatgad;                 /* flat-window-gadgets: index of off, on */
    int am_flatsize;                /* flat-border-size: index of stock, thin */
    int am_iconstyle;               /* icon-style: index of filled, outline */
    int am_icontext;                /* icon-text: index of plain, outline, shadow */
    int am_uiaa;                    /* ui-antialias: index of off, on */
    int am_flatpriv;                /* flat-private-screens: index of off, on */
    int am_copper;                  /* copper-colours: index of off, bar, bar-title, bar-title-backdrop */
    int am_borderblank;             /* border-blank: index of off, on */
    int am_mode;                    /* menu-style: UC_MENU_* (graphical = drawn, text, minimal) */
    char kcmode[UC_MAX_VALUE]; /* KingCON's FNCMODE letters (W L B C S); blank: W */
    int kcinfo;     /* KingCON completion lists .info files too */
    int kccache;    /* KingCON's directory cache (DIRCACHE; on by default) */
    int amiga_keys; /* amiga-keys: Shift+Left / Right send Home / End (on by default) */
    int outline_aa; /* outline-antialias: outline glyphs drawn smoothed (on by default) */
    int blend_dest; /* outline-blend-dest: smoothed outline edges blend with the dithered background behind them (on by default) */
    int dither;     /* dither: few-pen screens dither colours no pen shows closely (W-T9; on by default) */
    int copper;     /* copper-colours: 0 off (default), 1 rows, 2 rows+plane (copper ANSI colours, thoughts/spot/copper-ansi-design.md) */
    int copper_pens; /* copper-pens: index into 2, 4, 8 copper pens per text row (1 = 4, default) */
    int scroll_pages; /* scroll-mode: pages -- a flood past the window's height jumps a page; lines (every line scrolls through) is the default */
    int pad_extend; /* padding-color: extend (W-T14) -- the strips beside the grid take the edge cells' colour; background is the default */
    int hlcat;      /* highlight-cat: vsh's cat is hl -p (on by default; see prefs_hlcat_text) */
    int split_restore; /* split-restore: PREFS_SPLIT_*, what a split tab keeps over a restart (off by default) */
} prefs_fields;

/* the choices, in the order the window's cycle gadgets list them */
enum { PREFS_CURSOR_BLOCK, PREFS_CURSOR_UNDERLINE, PREFS_CURSOR_BAR };
enum { PREFS_BELL_NONE, PREFS_BELL_BEEP, PREFS_BELL_VISUAL };
enum { PREFS_SPLIT_OFF, PREFS_SPLIT_LAYOUT, PREFS_SPLIT_PROGRAMS };
/* Tab completion: unix (common prefix, a list under the line, cycling) or
 * kingcon (KingCON's keys and its selection window;
 * thoughts/shared/research/2026-10-02_kingcon-completion.md) */
enum { PREFS_COMPLETE_UNIX, PREFS_COMPLETE_KINGCON };
enum { PREFS_SCREEN_WORKBENCH, PREFS_SCREEN_OWN, PREFS_SCREEN_FULL };
/* OSC 52: programs may set the clipboard (the default), set and read it,
 * or neither */
enum { PREFS_RIP_OFF, PREFS_RIP_ON, PREFS_RIP_AUTO };
enum { PREFS_CLIP_WRITE, PREFS_CLIP_READ_WRITE, PREFS_CLIP_OFF };

/* The built-in values (what a window with no file shows). */
void prefs_defaults(prefs_fields *f);
/* The profile's values; an absent key takes its built-in. */
void prefs_from_conf(prefs_fields *f, const upconf *c, const char *profile);

/* The fields the file cannot hold as typed: 0 when all are good, else
 * PREFS_BAD_PAL + i (palette entry i), or the PREFS_BAD_* of the colour. Every
 * colour field is strictly RRGGBB (prefs_hex_parse), blank allowed; the
 * cursor colour may also be "inverse". */
#define PREFS_BAD_PAL    1
#define PREFS_BAD_SELFG  17
#define PREFS_BAD_SELBG  18
#define PREFS_BAD_FG     19
#define PREFS_BAD_BG     20
#define PREFS_BAD_CURCOL 21
#define PREFS_BAD_TERM   22 /* term is not a name slash_term_ok takes */
int prefs_validate(const prefs_fields *f);
/* W46: the colour mode (profile key colors) as the Prefs cycle's index:
 * 0 "" (not told), 1 rgb, 2 256, 3 16; a value /colors does not take is 0. */
#define PREFS_COLORS_N 4
int prefs_colors_index(const char *colors);
const char *prefs_colors_value(int index);
/* The label of the field a prefs_validate result names, as the window
 * shows it ("Text colour", "Palette entry Bright Red"); out: cap bytes. */
void prefs_bad_label(int bad, char *out, int cap);

/* ---- colours ------------------------------------------------------------ */
/* "RRGGBB", with "#" or "0x" before it when wanted and nothing else (no
 * blanks, not 3 digits): 1 and *rgb, else 0 and *rgb untouched. */
int prefs_hex_parse(const char *s, uc_u32 *rgb);
/* rgb as "RRGGBB" (7 bytes at least) */
void prefs_hex_format(uc_u32 rgb, char *out);
/* The name of palette entry i (0..15) as the window labels it: the ANSI
 * names, Black, Red ... White, Bright Black ... Bright White. */
const char *prefs_pal_name(int i);

/* ---- the colour window's wheel ------------------------------------------ */
/* Hue, saturation and brightness as colorwheel.gadget holds them: each a
 * 32-bit fraction, 0 to 0xFFFFFFFF (hue is the angle round the wheel). */
typedef struct prefs_hsb {
    uc_u32 hue, sat, bri;
} prefs_hsb;
void prefs_rgb_to_hsb(uc_u32 rgb, prefs_hsb *out);
uc_u32 prefs_hsb_to_rgb(const prefs_hsb *hsb);
/* The brightness slider's pen list as gradientslider.gadget reads it
 * (GRAD_PenArray: a UWORD array ended by 0xFFFF). out holds 3 entries.
 * 1 with {p0, p1, 0xFFFF} when both pens are real; 0 with {0xFFFF} (an empty
 * list, nothing to release) when either is missing (negative) or too big. */
int prefs_grad_pens(unsigned short out[3], long p0, long p1);

/* ---- KingCON's completion style (kingcon-mode) -------------------------- */
/* What the window offers for the FNCMODE letters: one choice for what
 * happens when several names match, and two switches. Decoded through
 * le_kc_fncmode (handler/kcmode.c), the function the handler runs, so the
 * window and the handler cannot read a letter set differently. */
enum {
    PREFS_KC_WINDOW,      /* a selection window (W) */
    PREFS_KC_LIST,        /* the list under the line (L) */
    PREFS_KC_CYCLE,       /* Tab cycles through the names (B) */
    PREFS_KC_LISTCYCLE,   /* the list, and Tab cycles (LB) */
    PREFS_KC_COMMON_ONLY  /* only the common part (C with none of W, L, B) */
};
typedef struct prefs_kc {
    int match;   /* PREFS_KC_* */
    int common;  /* the common part first (C); always on for PREFS_KC_COMMON_ONLY */
    int silent;  /* no beeps (S) */
} prefs_kc;
void prefs_kc_decode(const char *letters, prefs_kc *out);
/* Normalised letters, cap bytes at least 6: the match letters (W, L, B in
 * that order; "C" alone for common-only), then C, then S. The default (a
 * window, nothing else) is "" -- the key is then not written. */
void prefs_kc_encode(const prefs_kc *k, char *out, int cap);

/* ---- font strings ------------------------------------------------------- */
/* A font requester's result (ta_Name "topaz.font", size 8) as the profile's
 * font value "topaz:8" (".font" cut, any case). 0 and out "" when the name
 * is empty, holds a colon or the result does not fit cap; a size under 1
 * gives the bare name. A blank is kept ("Vera Mono:14"): both readers split
 * at the last separator only, the Patina menu by prefs_font_parse, the
 * terminal handler by winspec_font. */
int prefs_font_compose(const char *name, long size, char *out, int cap);
/* The profile's font value back into what a requester starts from: name
 * with ".font" ("topaz:8" -> "topaz.font"), size 0 when none. 0 on "". */
int prefs_font_parse(const char *spec, char *name, int cap, long *size);
/* An outline font's .otag file (a requester's drawer + file, or a bare
 * file) as the font-fallback value: the file name without drawer and
 * ".otag". 0 and out "" when the file is not an .otag. */
int prefs_otag_basename(const char *path, char *out, int cap);
/* a comma list of drawers (Music, Demo, Hidden drawers): the last entry ("" when empty) */
const char *prefs_list_last(const char *list);
/* toggle path in the comma list: drop the entry when present, else append it. out gets the result (cap bytes);
 * 0 when it does not fit. */
int prefs_list_toggle(const char *list, const char *path, char *out, int cap);

/* ---- scrollback, screen mode and depth ---------------------------------- */
#define PREFS_SB_DEFAULT 500   /* the lines of a window with no scrollback key */
#define PREFS_SB_MAX     99999
/* scrollback: blank (and anything that is no number) is the built-in, 0 or
 * negative "none", else 1..PREFS_SB_MAX (more is cut). *lines is what the
 * integer gadget shows (PREFS_SB_DEFAULT when blank), *none the checkbox. */
void prefs_sb_parse(const char *s, long *lines, int *none);
/* The value to write: "0" for none, "" when lines is the built-in's, else
 * the number (clamped). out: 8 bytes at least. */
void prefs_sb_format(long lines, int none, char *out);
/* screen-mode "0x00029000" (the 0x optional, 1 to 8 hex digits and nothing
 * else): 1 and *id, else 0. */
int prefs_mode_parse(const char *s, unsigned long *id);
/* "0x%08lx"; 11 bytes at least. id 0 gives "" (the Workbench's mode). */
void prefs_mode_format(unsigned long id, char *out);
/* screen-depth: 4..8 (a deeper or shallower number is cut to it, as the
 * handler does); 0 when blank or no number. */
#define PREFS_DEPTH_MIN 4
#define PREFS_DEPTH_MAX 8
int prefs_depth_parse(const char *s);
/* the depth as a value: "" for 0, else "4".."8"; 2 bytes at least */
void prefs_depth_format(int depth, char *out);

/* 1 when the two sets of fields would write the same profile (the window's
 * "unsaved changes" test): every field, the strings by their text. */
int prefs_equal(const prefs_fields *a, const prefs_fields *b);

/* A theme file (UP-Term's themes drawer, one .conf per theme: one profile section) applied to
 * f: its colours -- fg, bg, cursor-color, selection-fg/bg, palette --
 * replace f's, a colour it does not set is cleared, everything else in f
 * stays. work is scratch for the parse (an upconf is too big for a 68k
 * stack). 1 when the file held a colour, else 0 and f is untouched. */
int prefs_apply_theme(prefs_fields *f, upconf *work, const char *text, long len);

/* 1 when the table has a profile of that name (case-insensitive). */
int prefs_profile_exists(const upconf *c, const char *profile);

/* Rename profile `from` to `to` in the table, keys and comments staying with
 * it. PREFS_RENAME_OK, or why not: _MISSING (no such profile), _EMPTY (no
 * name once cleaned), _EXISTS (another profile has that name, any case).
 * `to` as typed: prefs_clean_name is applied. */
enum { PREFS_RENAME_OK, PREFS_RENAME_MISSING, PREFS_RENAME_EMPTY, PREFS_RENAME_EXISTS };
int prefs_rename_profile(upconf *c, const char *from, const char *to);

/* The profile name as typed: blanks trimmed, [ and ] dropped, cut to cap. */
void prefs_clean_name(const char *in, char *out, int cap);

/* The file as read. got is what a read of up to cap + 1 bytes returned
 * (< 0: the read failed, 0: no file or empty), buf holds it NUL-terminated.
 * PREFS_LOAD_OK and PREFS_LOAD_NONE leave c holding the whole file (empty
 * for NONE) and allow a save; the others leave c empty and forbid one. */
enum {
    PREFS_LOAD_OK,      /* parsed whole */
    PREFS_LOAD_NONE,    /* no file: the defaults stand, a save creates it */
    PREFS_LOAD_TOOBIG,  /* longer than cap: the editor would cut it */
    PREFS_LOAD_LOSSY,   /* more profiles / keys / longer values than upconf holds */
    PREFS_LOAD_ERROR    /* the read failed */
};
int prefs_load(upconf *c, const char *buf, long got, long cap);
/* 1 when a load result lets the editor write the file back. */
int prefs_load_writable(int load_result);

/* Stage a save: *work becomes *cur with the editor's keys of the named
 * profile set from f, each in place (an empty string field deletes its key);
 * every other key of the profile, the other profiles and the comments stay
 * as read. *work is written into buf (cap bytes, NUL-terminated on
 * success). The length, or PREFS_STAGE_LOSSY (*cur is not the whole
 * file), PREFS_STAGE_FULL (the table has no room: a key or the profile would be
 * dropped) or PREFS_STAGE_SIZE (the file would be over cap). *cur is never
 * touched; the caller copies *work over it once the file is in place.
 * f must have passed prefs_validate. */
#define PREFS_STAGE_FULL (-1L)
#define PREFS_STAGE_SIZE (-2L)
/* *cur did not hold the whole file (its overflow is set: the window's own
 * read keeps what fits): writing it back would lose the rest */
#define PREFS_STAGE_LOSSY (-3L)
long prefs_stage(upconf *work, const upconf *cur, const char *profile,
                 const prefs_fields *f, char *buf, long cap);
/* The same for the look alone (a Theme, Font or Background chosen in the
 * window's menu becomes the profile's, STYLE-SAVED-DEFAULT): only font,
 * fg, bg, cursor-color, selection-fg, selection-bg and palette are set;
 * every other key stays as read, absent ones stay absent. Same results. */
long prefs_stage_style(upconf *work, const upconf *cur, const char *profile,
                       const prefs_fields *f, char *buf, long cap);

/* The switch vsh's startup file reads (dist/vshrc): a variable of the
 * profile drawers (ENV:up-term/highlight-cat, and ENVARC:'s copy) holding
 * "on" or "off", written beside the profile file by every save; absent
 * means on. */
#define PREFS_HLCAT_VAR "highlight-cat"
const char *prefs_hlcat_text(int on);
/* The file operations the install needs; the Amiga's are DOS calls, the
 * tests' a table in memory. Each answers 1 on success. */
typedef struct prefs_fs {
    void *ctx;
    /* create (or truncate) path and write all len bytes, closed after */
    int (*write_file)(void *ctx, const char *path, const char *buf, long len);
    int (*exists)(void *ctx, const char *path);
    /* path is gone afterwards (1 also when it was not there) */
    int (*remove)(void *ctx, const char *path);
    /* from becomes to; fails when to exists (AmigaDOS Rename) */
    int (*rename)(void *ctx, const char *from, const char *to);
} prefs_fs;

enum {
    PREFS_INSTALL_OK,
    PREFS_INSTALL_WRITE,   /* the new file could not be written: old untouched */
    PREFS_INSTALL_BACKUP,  /* the old file could not be moved to orig: old untouched */
    PREFS_INSTALL_PLACE,   /* the new file could not be renamed in: old put back */
    PREFS_INSTALL_STRANDED /* that, and the old one could not be put back: it is
                            * in orig, the new one in tmp (both kept) */
};
/* Replace path with buf: write tmp, move the old file to orig (its previous
 * backup goes), rename tmp to path. The old file is never deleted, only
 * moved, and only after the new one is complete. */
int prefs_install(const prefs_fs *fs, const char *path, const char *tmp,
                  const char *orig, const char *buf, long len);

/* The two places the profile file lives: ENV: (what the windows read) and
 * ENVARC: (what the next boot copies to ENV:). */
enum { PREFS_T_ENV, PREFS_T_ENVARC };

/* One program's settings file: where it lives in ENV: and ENVARC:, and the
 * names the ENVARC: install uses. UP-Term Prefs has one set, Patina its own;
 * every writer goes through prefs_install_target_at with its set. */
typedef struct prefs_paths {
    const char *dir[2];   /* the drawer of each target, made when missing */
    const char *path[2];  /* the file of each target */
    const char *tmp;      /* ENVARC: install: the new file before it is renamed in */
    const char *orig;     /* ENVARC: install: where the old file goes */
} prefs_paths;
extern const prefs_paths prefs_paths_upterm;  /* ENV:up-term/up-term, ENVARC:up-term/up-term */
extern const prefs_paths prefs_paths_patina; /* APP_ENV/prefs, APP_ENVARC/prefs (config/app_names.h) */
extern const prefs_paths prefs_paths_look;   /* ENV:Patina/prefs: the look and shared amconf keys */
extern const prefs_paths prefs_paths_wm;     /* ENV:Dovetail/prefs: the window manager amconf keys */
/* What the Patina commodity watches for a live reload: the ENV: copies only. Every writer (prefs_save_at,
 * the Installer) writes ENVARC: first and ENV: after it, so ENV: changes last. Watching ENVARC: too made the
 * reload open ENV:Patina/prefs for reading just before the writer opened it for writing; the RAM handler
 * refused that with error 202 and the theme save failed. */
#define PREFS_NNOTIFY_PATINA 3
extern const char *const prefs_notify_patina[PREFS_NNOTIFY_PATINA];
#define prefs_conf_dir  (prefs_paths_upterm.dir)   /* ENV:up-term, ENVARC:up-term */
#define prefs_conf_path (prefs_paths_upterm.path)  /* .../up-term */

/* buf into target t's file. ENVARC: by prefs_install (tmp, then the old file
 * to orig, then tmp to the file). ENV: is written in place: OS 3.2's
 * ram-handler (47.x, the A1200 2026-10-26) answers a lookup of a name ENV:
 * lacks with ENVARC:'s file of that name, so the rename onto orig (ENVARC:
 * has its own up-term.orig) or back onto the file always finds its target
 * "already there", and Save and Use failed every time ("no backup
 * possible"). A RAM file has no half-written state to guard against, and
 * ENVARC: holds the copy that survives. A prefs_install result. */
int prefs_install_target_at(const prefs_fs *fs, const prefs_paths *p, int t, const char *buf, long len);
/* buf into path set p's ENV: file and, when keep, its ENVARC: file first (ENVARC: is the one that
 * survives). dir(p, t) makes the drawer of target t (1 when it is there; the Amiga's is a CreateDir);
 * *failed is the target that failed. PREFS_INSTALL_OK, PREFS_SAVE_NODIR or a prefs_install result. */
#define PREFS_SAVE_NODIR (-100)
int prefs_save_at(const prefs_fs *fs, int (*dir)(const prefs_paths *, int), const prefs_paths *p,
                  const char *buf, long len, int keep, int *failed);
/* The variable of target t (PREFS_T_*) written in place through fs.write_file, no backup: the one write
 * prefs_dos_save and the Patina menu's setting rows share. PREFS_INSTALL_OK or PREFS_INSTALL_WRITE. */
int prefs_write_hlcat(const prefs_fs *fs, int t, int on);
/* prefs_install_target_at with UP-Term's file. */
int prefs_install_target(const prefs_fs *fs, int t, const char *buf, long len);

/* ---- W30: the themes drawer ------------------------------------------------
 *
 * The kit installs the themes in PREFS_THEMES_DIR (dist/install.dos) and
 * copies it to PREFS_THEMES_ENV for the boot. Every theme requester (UP-Term
 * Prefs' Theme..., the window's Settings > Theme...) and every theme looked
 * up by name (/theme NAME, /theme's list) asks prefs_theme_drawer where to
 * look, so none of them names the drawer itself. */
#define PREFS_THEMES_DIR "ENVARC:up-term/themes"
#define PREFS_THEMES_ENV "ENV:up-term/themes"

/* The drawer to open: the first that fs->exists finds of
 *   1. the drawer of `given` -- the theme file the window or the editor has
 *      now (0 or "": none; a bare name has no drawer and is skipped),
 *   2. PREFS_THEMES_DIR, 3. PREFS_THEMES_ENV,
 *   4. `home`'s "themes" -- the program's own drawer (0 or "": none): the
 *      unpacked kit's Files/themes, the rig's VTC:themes,
 *   5. `home` itself;
 * "" when none is there (a requester then opens where it likes: the
 * symptom of W30, a missing kit drawer). out: cap bytes. */
void prefs_theme_drawer(const prefs_fs *fs, const char *given, const char *home, char *out, int cap);

/* The new name of a theme renamed to fit 30 characters (name's first len characters, no ".conf"), else 0:
 * a config or /theme naming the old one keeps working. prefs_theme_file and prefs_theme_index apply it. */
const char *prefs_theme_alias(const char *name, int len);
/* The theme file /theme NAME means: name itself when it is a path (holds a
 * ':' or a '/'), else name in drawer; ".conf" added when it does not end
 * so (any case). out: cap bytes, cut to fit. */
void prefs_theme_file(const char *drawer, const char *name, char *out, int cap);

/* A drawer's listing to theme names: file (a name from the listing) goes
 * into names (*len bytes used of cap, NUL after each name) when it ends in
 * ".conf" (any case), without it, in order ignoring case; a name already
 * there (ignoring case) is not added again. 1 added, 0 not a theme or a
 * repeat, -1 no room (names unchanged). */
int prefs_theme_add(char *names, int *len, int cap, const char *file);

/* Which of names (n theme names, NUL-separated, as prefs_theme_add makes
 * them) file is -- a path or a name, with ".conf" or without, any case:
 * its index, or -1 (0 or "": -1). /theme's list marks the window's theme. */
int prefs_theme_index(const char *names, int n, const char *file);

#endif
