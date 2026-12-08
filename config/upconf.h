/* upconf: the user configuration of an UP-Term window -- a plain-text file
 * of named profiles, parsed with no OS calls so it can be host-tested
 * (tests/test_upconf.c) and used by the XCON: handler and the Prefs app
 * without pulling in an Amiga.
 *
 * The file (ENV:up-term/up-term, saved in ENVARC:; plan
 * thoughts/shared/plans/2026-10-01-terminal-preferences.md):
 *
 *   ; comments with ; or #, blank lines free
 *   [profile default]
 *   font = TOPAZ 8.8.font      ; any text: the caller's own syntax
 *   fg = C0C0C0                ; RRGGBB hex
 *   scrollback = 2000
 *   cursor = bar               ; block | underline | bar
 *   bell = visual              ; none | beep | visual
 *
 *   [profile vim]
 *   font = PARADISEC 8.8.font
 *   bell = none
 *
 * Keys and profile names are case-insensitive; comment lines are kept and
 * written back where they stood (UC_MAX_NOTES); a later [profile] section of
 * the same name adds to the earlier one (last value wins). The caller decides
 * what a value means: upconf only stores and hands back text, so a new knob
 * needs no change here. A value longer than the caps is kept truncated, not
 * dropped, and counted in overflow so a caller can warn.
 *
 * A missing or empty file is not an error: every lookup then misses and the
 * caller's built-in defaults stand, which is how a window with no config
 * behaves exactly as before this feature.
 *
 * Portable C89: declarations at block start, no // comments, no stdint.h.
 * upconf is a fixed-size struct with no pointers inside (no internal
 * allocation; a memcpy copies it): the caller provides it on the stack or
 * with its own allocator (the handler AllocVecs one).
 */
#ifndef UPCONF_H
#define UPCONF_H

/* Capacity: 8 profiles ("default" plus 7), 32 keys each, 160 bytes a value.
 * The value width is set by the palette, the longest single value the
 * format has: 16 remap entries as "II,RRGGBB," is ten bytes each, 159 with
 * the last comma dropped, which fills a 160-byte slot exactly. 64 held about
 * six of them, so a full grid could not be written.
 * UC_MAX_FILE is the file both ends agree on: the handler refuses to read
 * more, the editor refuses to write more, so a file it writes is always a
 * file the handler can read whole.
 *
 * Keys, values and comment lines are kept packed in one pool of
 * UC_MAX_FILE bytes (UC_POOL), not in slots of the largest size: a key and
 * its value take "key\0value\0", never more than their "key=value\n"
 * line in the file, and a comment its text and a NUL, as many bytes as its
 * line. So every file the handler can read fits, and the table is about
 * 18 KB where slots took 56 KB -- one per XCON: window, on 2 MB machines
 * (research/2026-10-04_window-memory.md). A set that would not fit marks
 * overflow; such a table could not be saved within UC_MAX_FILE either. */
#define UC_MAX_PROFILES 8
#define UC_MAX_KEYS     40
#define UC_NAME         32
#define UC_MAX_VALUE    160
#define UC_MAX_FILE     16384
#define UC_POOL         UC_MAX_FILE

/* Comment lines (; or #) are kept too, so a save writes back what it read:
 * each one as typed, anchored to the key it stood before (or after the
 * profile's last key, or before every section). The shipped sample is 45
 * lines, 2.9 KB; the room is twice that. Blank lines are not kept: the
 * save puts one between profiles. More comment text than this marks
 * overflow, so the editor will not write such a file back. */
#define UC_MAX_NOTES    160
#define UC_NOTE_BYTES   6144

typedef unsigned long uc_u32;

typedef struct upconf {
    char prof[UC_MAX_PROFILES][UC_NAME];
    /* key k of profile p is at pool + at[p][k]: the key, its NUL, the
     * value, its NUL (upconf.c KEY/VAL) */
    unsigned short at[UC_MAX_PROFILES][UC_MAX_KEYS];
    int  n[UC_MAX_PROFILES];    /* keys in use in this profile */
    int  nprof;                 /* profiles in use */
    int  overflow;              /* value truncated or table full: set, not fatal */
    /* the comments, in file order: note_at[i] is where line i starts in
     * the pool (NUL-terminated), note_prof[i] its profile (-1: before every
     * section), note_key[i] the key it stands before (n[]: after the last) */
    short note_at[UC_MAX_NOTES];
    signed char note_prof[UC_MAX_NOTES];
    unsigned char note_key[UC_MAX_NOTES];
    int  nnote;                 /* comment lines kept */
    int  notelen;               /* comment bytes held (NULs counted), at most UC_NOTE_BYTES */
    int  used;                  /* pool bytes in use: the live entries, packed from 0 */
    char pool[UC_POOL];
} upconf;

/* Parse a whole NUL-terminated file. 0 when buf is NULL (the conf is then
 * left empty and every lookup misses: defaults stand), 1 otherwise. What does
 * not fit the caps is kept truncated; overflow marks it. */
int  upconf_parse(upconf *c, const char *buf, long len);
/* Does profile hold the same keys with the same values in a and b (order
 * and key case aside; a profile absent from both is equal)? A window's
 * live update: only a window whose own profile changed is redrawn. */
int  upconf_profile_equal(const upconf *a, const upconf *b, const char *profile);
/* Where a window's colours come from: the Patina theme table THEME (one profile section holding fg, ENV:up-term/theme-active)
 * when it is one, else the profile P of PROF. Sets *sec to the section; *is_theme is 1 for the theme (a theme replaces every
 * colour, a profile only the ones it sets). Owner 2026-10-29: the active Patina theme beats the up-term profile's. */
const upconf *upconf_colour_source(const upconf *prof, const char *p, const upconf *theme, const char **sec, int *is_theme);
/* The "NAME:SIZE" font a window takes: the theme's (its one profile section, ENV:up-term/theme-active) when it has a font line,
 * else profile P's of PROF, else 0. Sits beside upconf_colour_source: built-in < profile < Patina theme (TE-7b.2). */
const char *upconf_font_source(const upconf *prof, const char *p, const upconf *theme);
/* What a window does with the watcher's theme report: CHANGED is whether the theme file was re-read for this message, TEXT what
 * the read gave (0 when the file is gone). 0 keep the window's theme, 1 take TEXT, 2 the theme is gone: drop it, the profile's
 * layers show again. A gone file is a change, not "no change" (deleting ENV:up-term/theme-active left the old theme on open
 * windows). */
int upconf_theme_report(int changed, const char *text);
/* What a live font change does when the layers (theme Shell Font, profile font) now give newname/newsize and the window has
 * oldname/oldsize: 0 keep, 1 open the named font, 2 no layer names one any more -> the built-in font (what a window opened with
 * an empty fontname gets). A window whose spec set the font (font_spec) never falls back (TE-7b.2 follow-up). */
int upconf_font_change(const char *oldname, long oldsize, const char *newname, long newsize, int font_spec);
/* The rows of one section, in file order, duplicate keys included: upconf's
 * table keeps one value per key, a keymap needs every line. Reads the raw
 * text through the same line rules as upconf_parse (comments, CRLF, the
 * "[name]" / "[profile name]" sections, rows before any section belong to
 * "default"); section is compared case-insensitively. fn gets the 1-based
 * line number, the key and the value (the rest of the line, ends trimmed;
 * both are only valid during the call). Lines too long for upconf_parse are
 * left out and counted in *dropped (may be NULL). Returns the rows passed. */
typedef int (*upconf_row_fn)(void *ud, int lineno, const char *key, const char *value);
int  upconf_rows(const char *buf, long len, const char *section, upconf_row_fn fn, void *ud, int *dropped);
/* The menu program setting: "menu-style = graphical | text | minimal" in the default profile (rows before any
 * section count), the last row wins, case-insensitive. Anything else, or no row: graphical. Reads the
 * raw text through upconf_rows, so the commodity needs no table. */
#define UC_MENU_GRAPHICAL 0
#define UC_MENU_TEXT      1
#define UC_MENU_MINIMAL   2     /* patina-gui with text-only rows and two pens (it is the drawn program) */
/* patina-app-icons = generic | amiga | none (absent: generic), the icons of the index rows */
#define UC_ICONS_GENERIC  0
#define UC_ICONS_AMIGA    1
#define UC_ICONS_NONE     2
int  upconf_app_icons(const char *value);
int  upconf_menu_style(const char *buf, long len);
/* "scroll-mode = lines | pages" in the default profile, the last row wins, case-insensitive: 1 for pages, else 0.
 * For console.device units (a program's own window), which hold no profile table; the handler reads it through
 * sd_conf_key_index. */
int  upconf_scroll_pages(const char *buf, long len);
/* One menu-style value to UC_MENU_*: the single parser the rows above and the Prefs editor share. */
int  upconf_menu_style_value(const char *value);
/* "menu-in-terminal = text | graphical" (absent or anything else: text): the menu style Super+Space opens while the
 * active window is an UP-Term terminal (windowed; a full-screen terminal always gets the text menu). */
#define UC_TERMMENU_TEXT       0
#define UC_TERMMENU_GRAPHICAL  1
int  upconf_term_menu_value(const char *value);
/* The last value of key in profile, 0 when absent. Case-insensitive. */
const char *upconf_get(const upconf *c, const char *profile, const char *key);
/* font-fallback (NERD-FALLBACK-DEFAULT): the outline font for glyphs the bitmap font lacks. Key not set (absent or
 * empty): UC_FALLBACK_DEFAULT when default_present (FONTS:<it>.ttf exists), else none. A name wins as written;
 * "none" (any case) is off. out gets the font name, "" for none. */
#define UC_FALLBACK_DEFAULT "SymbolsNerdFontMono"
void upconf_font_fallback(const upconf *c, const char *profile, int default_present, char *out, int cap);
/* The profile a window takes (R3C-UD6-NERD-QMARK): want when the file has it, else "default" when it has that, else 0
 * (no file, or the shipped sample whose sections are all comments). c may be 0. A window with no profile still gets
 * every built-in default, font-fallback's included: upconf_font_fallback takes profile 0 and c 0. */
const char *upconf_window_profile(const upconf *c, const char *want);
/* upconf_get, or def when the key is absent or its value is empty. */
const char *upconf_str(const upconf *c, const char *profile, const char *key, const char *def);
/* upconf_str as a number; def when absent, empty or not a number.
 * A negative value is returned as is (scrollback -1 = none). */
long upconf_int(const upconf *c, const char *profile, const char *key, long def);
/* A hex number, 0xRRGGBB: def when absent, empty or not hex. Accepts
 * rrggbb with or without a leading # or 0x; trailing junk stops the number. */
uc_u32 upconf_hex(const char *v, uc_u32 def);
/* Exactly six hex digits and nothing else (leading # or 0x and trailing
 * spaces allowed); 0 with *rgb untouched otherwise. */
int  upconf_hex6(const char *s, uc_u32 *rgb);
/* upconf_str as 0xRRGGBB; def when the key is absent or its value is not hex. */
uc_u32 upconf_rgb(const upconf *c, const char *profile, const char *key, uc_u32 def);
/* Parse a "palette" value, "index,RRGGBB,index,RRGGBB,...": out16 (room for
 * 16) is zeroed first, each valid entry becomes 0x01RRGGBB and the rest stay
 * 0 (not remapped). The index is decimal 0-15, the colour hex with an
 * optional 0x or # prefix; a malformed pair stops the list. The entries set. */
int  upconf_palette_parse(const char *s, uc_u32 *out16);
/* The inverse: the 0x01RRGGBB entries of in16 (16) as "index,RRGGBB,...".
 * The length written (without a terminating NUL), or -1 when it does not fit;
 * the buffer is not NUL-terminated, so the caller keeps room for the NUL. */
long upconf_palette_str(const uc_u32 *in16, char *out, long cap);
/* 1 when the key is present at all (an empty value counts). */
int  upconf_has(const upconf *c, const char *profile, const char *key);
/* The profile names in the order set, into the caller's array of room for
 * UC_MAX_PROFILES + 1 (the last is ""). Returns the count (0 when none). */
int  upconf_profiles(const upconf *c, const char **names);

/* Set a value: adds the profile and the key when new, replaces when the key
 * exists. 1 on success, 0 when the table is full (overflow marked). Used by
 * the Prefs app and the tests; the parser fills the same table. */
int  upconf_set(upconf *c, const char *profile, const char *key, const char *value);
/* Delete a key; the profile's other keys keep their order and the comments
 * their place. 1 when it was there. */
int  upconf_del(upconf *c, const char *profile, const char *key);
/* Delete a whole profile by name (case-insensitive), its comments with it;
 * the later profiles keep their order. 1 when it was there. */
int  upconf_rmprof(upconf *c, const char *profile);
/* Empty the table. */
void upconf_clear(upconf *c);

/* Write the whole table back, in the format the parser reads: the comments
 * before every section first, then every profile as a "[profile <name>]"
 * line, its keys in the order set as "key = value" lines with its comments
 * where they stood, a blank line between profiles. Values are left bare: the parser
 * reads to end-of-line, so no quoting is needed. Returns the length written
 * (without the terminating NUL), or -1 when it does not fit. */
long upconf_save(const upconf *c, char *buf, long cap);

#endif
