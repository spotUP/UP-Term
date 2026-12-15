/* settings_def: every setting of UP-Term Prefs' six pages as one row of one table (plan
 * 2026-10-26-patina-prefs-inline.md): the file key, the kind, the label with its `_` shortcut, the help, the
 * choices of a cycle as file text plus display text, the default, which file stores it and where its value
 * sits in the field set. The Prefs window, the Patina menu and the file parse and serialise read this one
 * table instead of keeping a copy each. No OS calls: the host tests walk it (tests/test_settings_def.c).
 *
 * A row is a setting, not a gadget: the swatch and its hex field, "Scrollback" and "No scrollback", the
 * cursor colour and "Inverse" are one row each (gadget, aux, aux2 name the pg_items ids of the row; the
 * palette is one row for its 16 swatches and 16 hex fields). Portable C89, as prefs_core. */
#ifndef SETTINGS_DEF_H
#define SETTINGS_DEF_H

#include <stddef.h>

#include "prefs_ui.h"
#include "../config/upconf.h"

/* the rows, in the order of the pages and, within a page, of pg_items */
enum {
    /* General */
    SDI_PROFILE, SDI_FONT, SDI_FALLBACK, SDI_SCROLLBACK, SDI_CURSOR, SDI_BLINK, SDI_CURSOR_COLOUR,
    SDI_BELL, SDI_BOLD, SDI_SCROLLBAR, SDI_WINBORDER, SDI_WINTITLE,
    /* Colors */
    SDI_FG, SDI_BG, SDI_SELFG, SDI_SELBG, SDI_THEME, SDI_DITHER, SDI_COPPER, SDI_COPPER_PENS, SDI_OUTLINE_AA, SDI_PADDING,
    SDI_TERM, SDI_COLORS,
    /* Palette */
    SDI_PALETTE,
    /* Keyboard */
    SDI_META, SDI_AMIGAKEYS, SDI_BACKSPACE, SDI_COMPLETE, SDI_KC_MATCH, SDI_KC_COMMON, SDI_KC_SILENT,
    SDI_KC_INFO, SDI_KC_CACHE, SDI_COPY, SDI_WHEEL,
    /* Advanced */
    SDI_SCREEN, SDI_SCREEN_MODE, SDI_ASPECT, SDI_CLIPBOARD, SDI_RIP, SDI_HLCAT, SDI_REFLOW, SDI_MUSIC, SDI_LINK,
    SDI_SPLIT_RESTORE, SDI_BLEND_DEST, SDI_SCROLL_MODE,
    /* Patina */
    SDI_AM_MUSIC, SDI_AM_DEMO, SDI_AM_HIDE, SDI_AM_ICONS, SDI_AM_MODE, SDI_AM_TERMMENU, SDI_AM_GTHEME,
    SDI_AM_FONT, SDI_AM_FLAT, SDI_AM_FLATGAD, SDI_AM_FLATSIZE, SDI_AM_ICONSTYLE, SDI_AM_ICONTEXT, SDI_AM_BORDERBLANK, SDI_AM_UIAA, SDI_AM_FLATPRIV, SDI_AM_COPPER, SDI_AM_FLATSTATUS,
    SDI_COUNT
};

/* what a setting is; the menu row and the gadget are made from it */
enum {
    SD_CHECK,       /* on / off: values[0] is off, values[1] is on */
    SD_CYCLE,       /* one of values[] */
    SD_INT,         /* a number min..max, kept as text in the field set */
    SD_STRING,      /* free text */
    SD_COLOUR,      /* RRGGBB, or empty */
    SD_FONT,        /* name:size, or empty; the font requester picks it */
    SD_SCREENMODE,  /* mode id (key) and depth (key2); the screen mode requester picks them */
    SD_PALETTE,     /* the 16 colour entries (count rows of size bytes each) */
    SD_DYNLIST,     /* one of a list read at run time (the GUI themes, gt_scan); the file text is the chosen name */
    SD_THEME,       /* takes the colours of a theme file; holds no value */
    SD_PROFILE,     /* the profile being edited; holds no value */
    SD_INFO,        /* a read-only text the program fills in at run time; holds no value */
    SD_SWATCH,      /* TE-4: a swatch of the theme being edited (aux = swatch): text "#rrggbb" */
    SD_SWATCHREF,   /* TE-4: a group state's colour reference (aux = group, aux2 = state): text in the ref grammar */
    SD_ELEMENT,     /* TE-4: an element state's override (aux = element, aux2 = state): the ref grammar, empty follows the group */
    SD_GACTION      /* TE-4: an editor action (aux = GTA_*, aux2 = its element when it has one) */
};

/* which file holds it */
enum { SD_UPTERM, SD_PATINA, SD_GTHEME /* TE-4: the theme edit buffer (gthemes_core.h gte_*) */ };

/* where the value sits, in the store the row names (prefs_fields for SD_UPTERM, am_prefs for SD_PATINA) */
enum {
    SDF_NONE,       /* no value (profile, theme, info) */
    SDF_INT,        /* an int at off: the index into values[] */
    SDF_STR,        /* a char array of size bytes at off in prefs_fields */
    SDF_AMSTR,      /* a char array of size bytes at off in am_prefs */
    SDF_KC_MATCH,   /* the match part of the KingCON letters at off (PREFS_KC_*) */
    SDF_KC_COMMON,  /* the common-part flag of the KingCON letters at off */
    SDF_KC_SILENT   /* the silent flag of the KingCON letters at off */
};

typedef struct sd_value {
    const char *file;   /* the text in the file */
    const char *text;   /* the text a gadget or menu row shows */
} sd_value;

typedef struct sd_setting {
    int id;                 /* SDI_* */
    const char *key;        /* the file key; 0: the row is no key of the file (profile, theme) */
    const char *key2;       /* a second key the row writes (screen-depth), else 0 */
    int page;               /* PG_PAGE_* */
    int kind;               /* SD_* */
    const char *label;      /* "_" before the Prefs shortcut letter; the menu cuts it out */
    const char *help;
    const sd_value *values; /* SD_CHECK and SD_CYCLE */
    int nvalues;
    const char *def;        /* the file text of an absent key; "" for a key that is then not written */
    int store;              /* SD_UPTERM or SD_PATINA */
    int ftype;              /* SDF_* */
    size_t off;
    int size;               /* SDF_STR and SDF_AMSTR: bytes of one array */
    long min, max;          /* SD_INT */
    int gadget;             /* the PG_* id of the row's control in Prefs */
    int aux, aux2;          /* its other controls (hex field, "No scrollback", "Inverse"), else 0 */
    int count;              /* 1; 16 for the palette: gadget + i and aux + i */
    size_t off2;            /* key2's char array of size bytes in prefs_fields (screen-depth), else 0 */
    int owner;              /* SD_PATINA: AM_OWN_* (whose file the key lives in, who writes it); else 0 */
} sd_setting;

extern const sd_setting sd_settings[SDI_COUNT];
extern const int sd_nsettings;

/* The Patina keys with no control in Prefs (index skip list, index volumes): rows of the same kind, no page. */
#define SD_NHIDDEN 15
extern const sd_setting sd_hidden[SD_NHIDDEN];
/* The row, of sd_settings or sd_hidden, that stores the am_prefs value k (AM_*); every k has one. */
const sd_setting *sd_patina_key(int k);

/* The order prefs_stage writes the keys of a profile that has none yet (a key already in the file is set in
 * place, whatever the order): the ids of the SD_UPTERM rows that own a file key, with the three KingCON rows
 * as SDI_KC_MATCH alone. It is the order of the files already on disks, kept so a save writes the bytes it
 * always wrote; the table above is in page order. The last sd_nstyle ids are the look (font, colours,
 * palette), which prefs_stage_style writes alone. */
extern const int sd_write_order[];
extern const int sd_nwrite;
extern const int sd_nstyle;

/* The row of a file key within a store (SD_UPTERM or SD_PATINA), 0 when none; a key two rows share
 * (kingcon-mode) gives the first. */
const sd_setting *sd_find_key(int store, const char *key);
/* The row whose controls include the pg_items id, 0 when none (buttons, the common gadgets). */
const sd_setting *sd_find_gadget(int id);

/* SD_CHECK and SD_CYCLE: the index into values[] of the value in store (a prefs_fields or an am_prefs, as
 * row->store says); a text no value names gives the default's. */
int sd_index(const sd_setting *s, const void *store);
int sd_def_index(const sd_setting *s);
/* The index into values[] of the file text (case-insensitive), -1 when no value names it. */
int sd_value_index(const sd_setting *s, const char *file);
/* The index into values[] that profile p of c gives the row: the file text's, the default's when the key is
 * absent or its text names no value (a garbage "bold-bright = zzz" is the default, on). The one parse of a
 * check or cycle: prefs_from_conf and the handler's window setup both read through it. */
int sd_conf_index(const sd_setting *s, const upconf *c, const char *p);
/* The same for the key of an SD_UPTERM row; 0 when no row has the key. */
int sd_conf_key_index(const char *key, const upconf *c, const char *p);
void sd_set_index(const sd_setting *s, void *store, int index);
/* The other kinds: the text of entry n (0 unless the row is the palette) in store, 0 when the row has no
 * text. s->size bytes. */
char *sd_string(const sd_setting *s, void *store, int n);
/* The one range check of a typed value, for the menu rows (Prefs' own gadgets cut to the same bounds): SD_INT
 * text is blank (the built-in) or a whole number min..max; SD_STRING text is one line of printable characters
 * that fits the field (s->size - 1). SD_TEXT_OK or the reason; SD_TEXT_KIND for any other kind. */
enum { SD_TEXT_OK = 0, SD_TEXT_NAN, SD_TEXT_RANGE, SD_TEXT_LONG, SD_TEXT_CTRL, SD_TEXT_KIND };
int sd_text_check(const sd_setting *s, const char *text);
/* The words of a refusal, for the menu's message line. */
const char *sd_text_reason(int check);

/* A row that opens a picker level of its own (the 16 palette entries, plus Custom for a swatch). */
/* Theme and Profile rows open a list of names with New / Rename / Delete rows (seg "N", "R", "D") */
#define SD_HAS_LIST(s) ((s)->kind == SD_THEME || (s)->kind == SD_PROFILE)
/* TE-4: the editor'"'"'s colour rows open the same picker; they write the theme being edited, not a prefs file. */
#define SD_IS_THEME_COLOUR(s) ((s)->kind == SD_SWATCH || (s)->kind == SD_SWATCHREF || (s)->kind == SD_ELEMENT)
#define SD_HAS_PICKER(s) ((s)->kind == SD_COLOUR || (s)->kind == SD_PALETTE || SD_IS_THEME_COLOUR(s))
/* A typed row (SD_INT, SD_STRING) with presets: values[] lists them, the last entry (no file text) is the typed one.
 * The menu opens a choice level; Prefs steps the field with sd_preset_next. */
#define SD_HAS_PRESETS(s) (((s)->kind == SD_INT || (s)->kind == SD_STRING) && (s)->nvalues > 1)
/* The file text of the preset after cur (cur is a preset: the next, wrapping; a number between presets: the next larger;
 * else the first). Never 0 for a row with presets. */
const char *sd_preset_next(const sd_setting *s, const char *cur);
/* S87-TERM-EMPTY: the value a string row with presets stands for: empty means its first preset (term: empty = vtcon),
 * so the row label, the "*" mark and the Prefs stepper show what is in effect, not "(empty)". */
const char *sd_shown_string(const sd_setting *s, const char *t);
/* Entry numbers of the picker's rows (seg of a MN_ROW_CHOICE row): 0..15 the palette entries, then this. */
#define SD_PICK_CUSTOM 16
/* TI-3: a pointer colour row also offers Default, which clears the override (gte_row_has_default) */
#define SD_PICK_DEFAULT 17
/* A group or element colour row lists the open theme's swatches instead of the palette: Follow group (element rows
 * only, entry SD_PICK_DEFAULT, sets empty), then entry SD_PICK_SWATCH + n for swatch n, then Custom (labelled "Expression..."). */
#define SD_PICK_SWATCH 18
/* S88: a theme swatch picker lists three bar rows first, entries SD_PICK_BAR + 0..2 (Red, Green, Blue, 0..255 each) */
#define SD_PICK_BAR 90
#define SD_PICK_BARS 3
/* S89: the terminal colour rows (fg, bg, selection, cursor) use entries SD_PICK_BAR..+2 the same way; the palette row lists,
 * per palette entry n, its row then three bars, entries SD_PICK_PALBAR + 3 * n + channel */
#define SD_PICK_PALBAR 100
#define SD_IS_REFROW(s) ((s)->kind == SD_SWATCHREF || (s)->kind == SD_ELEMENT)

/* The menu's page groups: `settings:<name>` in the keymap [menu] names a page of Prefs. The PG_PAGE_* of a
 * name, -1 when none; the name of a page, 0 when out of range. */
int sd_page_by_name(const char *name);
const char *sd_page_name(int page);

/* The label without the Prefs shortcut `_`, copied to out (n bytes, always terminated); the length. */
int sd_label_plain(const sd_setting *s, char *out, int n);
/* One menu row, "Label: Value" for every kind, the label without its `_`. store is the row's own store
 * (a prefs_fields for SD_UPTERM, an am_prefs for SD_PATINA, as s->store says). width is the size of buf in
 * bytes: when label and value do not fit, the value is cut (ending in "..") and the label is kept whole.
 * Shown values: a check or cycle the display text of its value, an int, string, colour, font, screen mode
 * and theme name as stored ("default" when empty, "(empty)" for an empty string), the palette, theme and
 * profile rows "...". The length of the text. */
int sd_row_label(const sd_setting *s, const void *store, char *buf, int width);
/* The screen mode row shows the mode's name, not its 0xID: the Amiga layer registers a lookup (the display
 * database name of mode id into out, cap bytes; 1 when there is one). Without a lookup, or when it answers 0,
 * the row shows the stored hex id. */
typedef int (*sd_mode_namer_fn)(unsigned long id, char *out, int cap);
void sd_set_mode_namer(sd_mode_namer_fn fn);

#endif
