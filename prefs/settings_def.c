/* settings_def: the settings table (see settings_def.h). */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "settings_def.h"
#include "prefs_core.h"
#include "../config/amconf_core.h"

#define FO(m) offsetof(prefs_fields, m)
#define FS(m) ((int)sizeof(((prefs_fields *)0)->m))
#define AO(k) (offsetof(am_prefs, val) + (size_t)(k) * UC_MAX_VALUE)
#define VALS(a) a, (int)(sizeof(a) / sizeof((a)[0]))
#define NOVALS 0, 0
#define NORANGE 0, 0

/* a check's file texts: off first, on second */
static const sd_value v_off_on[] = { { "off", "Off" }, { "on", "On" } };
static const sd_value v_copper[] = { { "off", "Off" }, { "rows", "Rows" }, { "rows+plane", "Rows and plane" } };
static const sd_value v_copper_pens[] = { { "2", "2" }, { "4", "4" }, { "8", "8" } };
static const sd_value v_ignore_scroll[] = { { "ignore", "Off" }, { "scroll", "On" } };
static const sd_value v_hide_show[] = { { "hide", "Off" }, { "show", "On" } };
static const sd_value v_scroll_mode[] = { { "lines", "Line by line" }, { "pages", "Page jumps" } };
static const sd_value v_background_extend[] = { { "background", "Off" }, { "extend", "On" } };
static const sd_value v_kc_common[] = { { "", "Off" }, { "C", "On" } };
static const sd_value v_kc_silent[] = { { "", "Off" }, { "S", "On" } };

/* the cycles, in the order of the gadget's choices */
/* presets of a typed row (SD_HAS_PRESETS): the last entry has no file text and is the typed "Custom" / "Other" one */
static const sd_value v_scrollback[] = { { "100", "100" }, { "500", "500" }, { "1000", "1000" }, { "5000", "5000" }, { "20000", "20000" },
                                         { 0, "Custom..." } };
static const sd_value v_term[] = { { "vtcon", "vtcon" }, { "xterm", "xterm" }, { "xterm-256color", "xterm-256color" }, { "ansi", "ansi" },
                                   { "vt100", "vt100" }, { "linux", "linux" }, { 0, "Other..." } };
static const sd_value v_cursor[] = { { "block", "Block" }, { "underline", "Underline" }, { "bar", "Bar" } };
static const sd_value v_bell[] = { { "none", "None" }, { "beep", "Beep" }, { "visual", "Visual" } };
static const sd_value v_meta[] = { { "amiga", "Left Amiga" }, { "alt", "Alt" } };
static const sd_value v_backspace[] = { { "del", "Delete" }, { "bs", "Backspace" } };
static const sd_value v_complete[] = { { "unix", "Unix" }, { "kingcon", "KingCON" } };
/* PREFS_KC_* order; the file text is the KingCON letters */
static const sd_value v_kc_match[] = { { "W", "Window" }, { "L", "List under the line" }, { "B", "Tab cycles" },
                                       { "LB", "List and Tab cycles" }, { "C", "Common part only" } };
static const sd_value v_screen[] = { { "workbench", "Workbench" }, { "own", "Own screen" },
                                     { "fullscreen", "Full screen" } };
/* in the order of PREFS_SPLIT_* */
static const sd_value v_rip[] = { { "off", "Off" }, { "on", "On" }, { "auto", "Automatic" } };
static const sd_value v_split[] = { { "off", "Off" }, { "layout", "Layout" }, { "programs", "Layout and programs" } };
static const sd_value v_clipboard[] = { { "write", "Set the clipboard" }, { "read-write", "Set and read the clipboard" },
                                        { "off", "Not use the clipboard" } };
/* prefs_colors_index order */
static const sd_value v_colors[] = { { "", "Not told" }, { "rgb", "Full colour (RGB)" }, { "256", "256 colours" },
                                     { "16", "16 colours" } };
static const sd_value v_icons[] = { { "generic", "Generic" }, { "amiga", "Amiga" }, { "none", "None" } };
static const sd_value v_flatsize[] = { { "stock", "Stock" }, { "thin", "Thin" } };
static const sd_value v_iconstyle[] = { { "filled", "Filled" }, { "outline", "Outline" } };
static const sd_value v_icontext[] = { { "plain", "Plain" }, { "outline", "Outline" }, { "shadow", "Shadow" } };
static const sd_value v_amcopper[] = { { "off", "Off" }, { "bar", "Bar" }, { "bar-title", "Bar and title" },
                                     { "bar-title-backdrop", "Bar, title and backdrop" } };
static const sd_value v_termmenu[] = { { "text", "Text" }, { "graphical", "Graphical" } };
static const sd_value v_mode[] = { { "graphical", "Drawn" }, { "text", "Text" }, { "minimal", "Minimal" } };

#define PAL_HELP "One of the 16 palette colours. Click to pick one; empty: the built-in."

const sd_setting sd_settings[SDI_COUNT] = {
    /* General */
    { SDI_PROFILE, 0, 0, PG_PAGE_GENERAL, SD_PROFILE, "_Profile",
      "The profile being edited; each profile is one set of settings.",
      NOVALS, "", SD_UPTERM, SDF_NONE, 0, 0, NORANGE, PG_PROFILE, 0, 0, 1, 0, 0 },
    { SDI_FONT, "font", 0, PG_PAGE_GENERAL, SD_FONT, "Fon_t",
      "The window font; empty: the screen's font. Click to choose.",
      NOVALS, "", SD_UPTERM, SDF_STR, FO(font), FS(font), NORANGE, PG_FONT, 0, 0, 1, 0, 0 },
    { SDI_FALLBACK, "font-fallback", 0, PG_PAGE_GENERAL, SD_FONT, "_Fallback font",
      "Outline font for glyphs the font lacks. Click to choose.",
      NOVALS, "", SD_UPTERM, SDF_STR, FO(fallback), FS(fallback), NORANGE, PG_FALLBACK, 0, 0, 1, 0, 0 },
    /* 0 is "No scrollback"; an absent key keeps 500 */
    { SDI_SCROLLBACK, "scrollback", 0, PG_PAGE_GENERAL, SD_INT, "Scrollbac_k",
      "Lines kept above the window, 1 to 99999 (500 when not set); 0: none.",
      VALS(v_scrollback), "", SD_UPTERM, SDF_STR, FO(sb), FS(sb), 0, 99999, PG_SCROLLBACK, PG_SCROLLBACK_NONE, PG_SCROLLBACK_PRESET, 1, 0, 0 },
    { SDI_CURSOR, "cursor", 0, PG_PAGE_GENERAL, SD_CYCLE, "Curso_r",
      "The shape of the cursor.",
      VALS(v_cursor), "block", SD_UPTERM, SDF_INT, FO(cursor), 0, NORANGE, PG_CURSOR, 0, 0, 1, 0, 0 },
    { SDI_BLINK, "cursor-blink", 0, PG_PAGE_GENERAL, SD_CHECK, "Cursor bl_inks",
      "The cursor blinks.",
      VALS(v_off_on), "off", SD_UPTERM, SDF_INT, FO(blink), 0, NORANGE, PG_BLINK, 0, 0, 1, 0, 0 },
    /* a colour, or the word "inverse" (the Inverse check) */
    { SDI_CURSOR_COLOUR, "cursor-color", 0, PG_PAGE_GENERAL, SD_COLOUR, "Cursor co_lour",
      "The cursor's colour, or Inverse. Click to pick one.",
      NOVALS, "", SD_UPTERM, SDF_STR, FO(curcol), FS(curcol), NORANGE,
      PG_CURSOR_COLOUR, PG_CURSOR_COLOUR_HEX, PG_CURSOR_INVERSE, 1, 0, 0 },
    { SDI_BELL, "bell", 0, PG_PAGE_GENERAL, SD_CYCLE, "_Bell",
      "What the bell character does.",
      VALS(v_bell), "beep", SD_UPTERM, SDF_INT, FO(bell), 0, NORANGE, PG_BELL, 0, 0, 1, 0, 0 },
    { SDI_BOLD, "bold-bright", 0, PG_PAGE_GENERAL, SD_CHECK, "Bold is brig_ht",
      "Bold text uses the bright colours.",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(bold), 0, NORANGE, PG_BOLD, 0, 0, 1, 0, 0 },
    { SDI_SCROLLBAR, "scrollbar", 0, PG_PAGE_GENERAL, SD_CHECK, "Scroll b_ar",
      "Show the scroll bar in the window border.",
      VALS(v_hide_show), "show", SD_UPTERM, SDF_INT, FO(scrollbar), 0, NORANGE, PG_SCROLLBAR, 0, 0, 1, 0, 0 },
    { SDI_WINBORDER, "window-border", 0, PG_PAGE_GENERAL, SD_CHECK, "_Window border",
      "Off: no border, title bar or gadgets; the text gets the whole window.",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(win_border), 0, NORANGE, PG_WINBORDER, 0, 0, 1, 0, 0 },
    { SDI_WINTITLE, "window-title", 0, PG_PAGE_GENERAL, SD_CHECK, "Window titl_e bar",
      "With the border off: on keeps the title bar, off leaves a bare window.",
      VALS(v_off_on), "off", SD_UPTERM, SDF_INT, FO(win_title), 0, NORANGE, PG_WINTITLE, 0, 0, 1, 0, 0 },
    /* Colors */
    { SDI_FG, "fg", 0, PG_PAGE_COLORS, SD_COLOUR, "_Text colour",
      "The colour of text. Click to pick one.",
      NOVALS, "", SD_UPTERM, SDF_STR, FO(fg), FS(fg), NORANGE, PG_FG, PG_FG_HEX, 0, 1, 0, 0 },
    { SDI_BG, "bg", 0, PG_PAGE_COLORS, SD_COLOUR, "_Background",
      "The window's background colour. Click to pick one.",
      NOVALS, "", SD_UPTERM, SDF_STR, FO(bg), FS(bg), NORANGE, PG_BG, PG_BG_HEX, 0, 1, 0, 0 },
    { SDI_SELFG, "selection-fg", 0, PG_PAGE_COLORS, SD_COLOUR, "Selected te_xt",
      "The colour of selected text; empty swaps the colours. Click to pick one.",
      NOVALS, "", SD_UPTERM, SDF_STR, FO(selfg), FS(selfg), NORANGE, PG_SELFG, PG_SELFG_HEX, 0, 1, 0, 0 },
    { SDI_SELBG, "selection-bg", 0, PG_PAGE_COLORS, SD_COLOUR, "Se_lection",
      "The colour behind selected text; empty swaps the colours. Click to pick one.",
      NOVALS, "", SD_UPTERM, SDF_STR, FO(selbg), FS(selbg), NORANGE, PG_SELBG, PG_SELBG_HEX, 0, 1, 0, 0 },
    { SDI_THEME, 0, 0, PG_PAGE_COLORS, SD_THEME, "T_heme...",
      "Take the colours of a theme file.",
      NOVALS, "", SD_UPTERM, SDF_NONE, 0, 0, NORANGE, PG_THEME, 0, 0, 1, 0, 0 },
    { SDI_DITHER, "dither", 0, PG_PAGE_COLORS, SD_CHECK, "_Dither on few colours",
      "On a screen of few colours, mix two colours for one that is missing.",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(dither), 0, NORANGE, PG_DITHER, 0, 0, 1, 0, 0 },
    { SDI_COPPER, "copper-colours", 0, PG_PAGE_COLORS, SD_CYCLE, "Co_pper colours",
      "Few-colour native screens: the copper recolours pens per text row (a hack).",
      VALS(v_copper), "rows", SD_UPTERM, SDF_INT, FO(copper), 0, NORANGE, PG_COPPER, 0, 0, 1, 0, 0 },
    { SDI_COPPER_PENS, "copper-pens", 0, PG_PAGE_COLORS, SD_CYCLE, "Copper pe_ns",
      "Pens the copper recolours on each text row when Copper colours is on.",
      VALS(v_copper_pens), "4", SD_UPTERM, SDF_INT, FO(copper_pens), 0, NORANGE, PG_COPPER_PENS, 0, 0, 1, 0, 0 },
    { SDI_OUTLINE_AA, "outline-antialias", 0, PG_PAGE_COLORS, SD_CHECK, "_Antialias outline glyphs",
      "Fallback font glyphs get soft edges in shades between text and background.",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(outline_aa), 0, NORANGE, PG_OUTLINE_AA, 0, 0, 1, 0, 0 },
    { SDI_PADDING, "padding-color", 0, PG_PAGE_COLORS, SD_CHECK, "Padding _extends edges",
      "The strips beside the text take the colour of the edge cells.",
      VALS(v_background_extend), "background", SD_UPTERM, SDF_INT, FO(pad_extend), 0, NORANGE,
      PG_PADDING, 0, 0, 1, 0, 0 },
    { SDI_TERM, "term", 0, PG_PAGE_COLORS, SD_STRING, "Ter_minal type",
      "TERM for programs vsh starts; empty: vtcon. /term sets it for one window.",
      VALS(v_term), "", SD_UPTERM, SDF_STR, FO(term), FS(term), NORANGE, PG_TERM, PG_TERM_PRESET, 0, 1, 0, 0 },
    { SDI_COLORS, "colors", 0, PG_PAGE_COLORS, SD_CYCLE, "Colour m_ode",
      "The colours programs are told they have. /colors sets it for one window.",
      VALS(v_colors), "", SD_UPTERM, SDF_STR, FO(colors), FS(colors), NORANGE, PG_COLORS, 0, 0, 1, 0, 0 },
    /* Palette: the key holds all 16 entries */
    { SDI_PALETTE, "palette", 0, PG_PAGE_PALETTE, SD_PALETTE, "Palette",
      PAL_HELP,
      NOVALS, "", SD_UPTERM, SDF_STR, FO(pal), 16, NORANGE, PG_PAL, PG_PAL_HEX, 0, 16, 0, 0 },
    /* Keyboard */
    { SDI_META, "meta", 0, PG_PAGE_KEYBOARD, SD_CYCLE, "Meta ke_y",
      "Which key acts as Meta.",
      VALS(v_meta), "alt", SD_UPTERM, SDF_INT, FO(meta_alt), 0, NORANGE, PG_META, 0, 0, 1, 0, 0 },
    { SDI_AMIGAKEYS, "amiga-keys", 0, PG_PAGE_KEYBOARD, SD_CHECK, "AmigaShell _keys",
      "Shift with Left and Right sends Home and End.",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(amiga_keys), 0, NORANGE, PG_AMIGAKEYS, 0, 0, 1, 0, 0 },
    { SDI_BACKSPACE, "backspace", 0, PG_PAGE_KEYBOARD, SD_CYCLE, "_Backspace key sends",
      "What the Backspace key sends to programs.",
      VALS(v_backspace), "del", SD_UPTERM, SDF_INT, FO(backspace_bs), 0, NORANGE, PG_BACKSPACE, 0, 0, 1, 0, 0 },
    { SDI_COMPLETE, "completion", 0, PG_PAGE_KEYBOARD, SD_CYCLE, "_Tab completion",
      "How the Tab key completes names.",
      VALS(v_complete), "unix", SD_UPTERM, SDF_INT, FO(completion), 0, NORANGE, PG_COMPLETE, 0, 0, 1, 0, 0 },
    /* the three KingCON rows share one key: its letters hold the match, the common part and the beeps */
    { SDI_KC_MATCH, "kingcon-mode", 0, PG_PAGE_KEYBOARD, SD_CYCLE, "Wh_en several names match",
      "What Tab does when several names match (KingCON completion).",
      VALS(v_kc_match), "W", SD_UPTERM, SDF_KC_MATCH, FO(kcmode), FS(kcmode), NORANGE, PG_KC_MATCH, 0, 0, 1, 0, 0 },
    { SDI_KC_COMMON, "kingcon-mode", 0, PG_PAGE_KEYBOARD, SD_CHECK, "Complete the co_mmon part first",
      "Tab first completes what all matching names share.",
      VALS(v_kc_common), "", SD_UPTERM, SDF_KC_COMMON, FO(kcmode), FS(kcmode), NORANGE, PG_KC_COMMON, 0, 0, 1, 0, 0 },
    { SDI_KC_SILENT, "kingcon-mode", 0, PG_PAGE_KEYBOARD, SD_CHECK, "No bee_ps",
      "KingCON completion never beeps.",
      VALS(v_kc_silent), "", SD_UPTERM, SDF_KC_SILENT, FO(kcmode), FS(kcmode), NORANGE, PG_KC_SILENT, 0, 0, 1, 0, 0 },
    { SDI_KC_INFO, "kingcon-info", 0, PG_PAGE_KEYBOARD, SD_CHECK, ".info in _lists",
      "KingCON lists show .info files too.",
      VALS(v_hide_show), "hide", SD_UPTERM, SDF_INT, FO(kcinfo), 0, NORANGE, PG_KC_INFO, 0, 0, 1, 0, 0 },
    { SDI_KC_CACHE, "kingcon-cache", 0, PG_PAGE_KEYBOARD, SD_CHECK, "_Directory cache",
      "KingCON keeps directory listings for the next Tab.",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(kccache), 0, NORANGE, PG_KC_CACHE, 0, 0, 1, 0, 0 },
    { SDI_COPY, "copy-on-select", 0, PG_PAGE_KEYBOARD, SD_CHECK, "C_opy on select",
      "Selecting text copies it to the clipboard.",
      VALS(v_off_on), "off", SD_UPTERM, SDF_INT, FO(copy_sel), 0, NORANGE, PG_COPY, 0, 0, 1, 0, 0 },
    { SDI_WHEEL, "wheel", 0, PG_PAGE_KEYBOARD, SD_CHECK, "_Wheel scrolls",
      "The mouse wheel scrolls the window.",
      VALS(v_ignore_scroll), "scroll", SD_UPTERM, SDF_INT, FO(wheel), 0, NORANGE, PG_WHEEL, 0, 0, 1, 0, 0 },
    /* Advanced */
    { SDI_SCREEN, "screen", 0, PG_PAGE_ADVANCED, SD_CYCLE, "Scree_n",
      "Open on the Workbench, on a screen of its own, or on the whole screen.",
      VALS(v_screen), "workbench", SD_UPTERM, SDF_INT, FO(screen), 0, NORANGE, PG_SCREEN, 0, 0, 1, 0, 0 },
    { SDI_SCREEN_MODE, "screen-mode", "screen-depth", PG_PAGE_ADVANCED, SD_SCREENMODE, "Screen _mode",
      "The display mode and depth of an own screen. Click to choose.",
      NOVALS, "", SD_UPTERM, SDF_STR, FO(screenmode), FS(screenmode), NORANGE, PG_SCREEN_MODE, 0, 0, 1, FO(screendepth), 0 },
    { SDI_ASPECT, "font-aspect", 0, PG_PAGE_ADVANCED, SD_CHECK, "Font follows screen _aspect",
      "Swap the font for its pair that keeps its shape on this screen.",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(aspect), 0, NORANGE, PG_ASPECT, 0, 0, 1, 0, 0 },
    { SDI_CLIPBOARD, "program-clipboard", 0, PG_PAGE_ADVANCED, SD_CYCLE, "_Programs may",
      "What programs may do with the clipboard (OSC 52).",
      VALS(v_clipboard), "write", SD_UPTERM, SDF_INT, FO(clipboard), 0, NORANGE, PG_CLIPBOARD, 0, 0, 1, 0, 0 },
    { SDI_RIP, "rip", 0, PG_PAGE_ADVANCED, SD_CYCLE, "RIP Grap_hics",
      "RIP file transfers: Off ignores them, Automatic also spots unannounced ones.",
      VALS(v_rip), "auto", SD_UPTERM, SDF_INT, FO(rip), 0, NORANGE, PG_RIP, 0, 0, 1, 0, 0 },
    { SDI_HLCAT, "highlight-cat", 0, PG_PAGE_ADVANCED, SD_CHECK, "Highlight _files shown with cat",
      "vsh's cat colours the file through hl.",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(hlcat), 0, NORANGE, PG_HLCAT, 0, 0, 1, 0, 0 },
    { SDI_REFLOW, "reflow", 0, PG_PAGE_ADVANCED, SD_CHECK, "_Reflow text",
      "Re-wrap the lines when the window changes size.",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(reflow), 0, NORANGE, PG_REFLOW, 0, 0, 1, 0, 0 },
    { SDI_MUSIC, "ansi-music", 0, PG_PAGE_ADVANCED, SD_CHECK, "ANS_I Music",
      "Plays ANSI music sent by BBSes (PC-ANSI personality).",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(music), 0, NORANGE, PG_MUSIC, 0, 0, 1, 0, 0 },
    { SDI_LINK, "link-open", 0, PG_PAGE_ADVANCED, SD_STRING, "_Link command",
      "The command a Ctrl-clicked link runs; %s is the address.",
      NOVALS, "", SD_UPTERM, SDF_STR, FO(linkopen), FS(linkopen), NORANGE, PG_LINK, 0, 0, 1, 0, 0 },
    { SDI_SPLIT_RESTORE, "split-restore", 0, PG_PAGE_ADVANCED, SD_CYCLE, "_Keep splits",
      "What a split tab keeps when the window opens again.",
      VALS(v_split), "off", SD_UPTERM, SDF_INT, FO(split_restore), 0, NORANGE, PG_SPLIT_RESTORE, 0, 0, 1, 0, 0 },
    { SDI_BLEND_DEST, "outline-blend-dest", 0, PG_PAGE_ADVANCED, SD_CHECK, "_Blend edges",
      "Outline glyph edges blend with the dithered background behind them.",
      VALS(v_off_on), "on", SD_UPTERM, SDF_INT, FO(blend_dest), 0, NORANGE, PG_BLEND_DEST, 0, 0, 1, 0, 0 },
    { SDI_SCROLL_MODE, "scroll-mode", 0, PG_PAGE_KEYBOARD, SD_CYCLE, "Sc_roll mode",
      "Line by line scrolls every line of long output. Page jumps is faster.",
      VALS(v_scroll_mode), "lines", SD_UPTERM, SDF_INT, FO(scroll_pages), 0, NORANGE, PG_SCROLL_MODE, 0, 0, 1, 0, 0 },
    /* Patina: the keys of ENVARC:Patina/prefs, in am_keys[] order of the Prefs page */
    { SDI_AM_MUSIC, "patina-music-drawers", 0, PG_PAGE_PATINA, SD_STRING, "_Music drawers",
      "More drawers, comma separated, listed under Music in the Winner menu.",
      NOVALS, "", SD_PATINA, SDF_AMSTR, AO(AM_MUSIC), UC_MAX_VALUE, NORANGE, PG_AM_MUSIC, 0, 0, 1, 0, AM_OWN_SHARED },
    { SDI_AM_DEMO, "patina-demo-drawers", 0, PG_PAGE_PATINA, SD_STRING, "_Demo drawers",
      "More drawers, comma separated, listed under Demos in the Winner menu.",
      NOVALS, "", SD_PATINA, SDF_AMSTR, AO(AM_DEMO), UC_MAX_VALUE, NORANGE, PG_AM_DEMO, 0, 0, 1, 0, AM_OWN_SHARED },
    { SDI_AM_HIDE, "patina-hide-drawers", 0, PG_PAGE_PATINA, SD_STRING, "_Hidden drawers",
      "Drawers, comma separated, the Winner menu leaves out of its lists.",
      NOVALS, "", SD_PATINA, SDF_AMSTR, AO(AM_HIDE), UC_MAX_VALUE, NORANGE, PG_AM_HIDE, 0, 0, 1, 0, AM_OWN_SHARED },
    { SDI_AM_ICONS, "patina-app-icons", 0, PG_PAGE_PATINA, SD_CYCLE, "App _icons",
      "Generic: drawn glyphs. Amiga: .info icons of apps and games. None: no icons.",
      VALS(v_icons), "generic", SD_PATINA, SDF_AMSTR, AO(AM_ICONS), UC_MAX_VALUE, NORANGE,
      PG_AM_ICONS, 0, 0, 1, 0, AM_OWN_SHARED },
    { SDI_AM_MODE, "menu-style", 0, PG_PAGE_PATINA, SD_CYCLE, "Menu mod_e",
      "Drawn: icons, border. Text: terminal menu. Minimal: text only, two colours.",
      VALS(v_mode), "graphical", SD_PATINA, SDF_AMSTR, AO(AM_STYLE), UC_MAX_VALUE, NORANGE,
      PG_AM_MODE, 0, 0, 1, 0, AM_OWN_SHARED },
    { SDI_AM_TERMMENU, "menu-in-terminal", 0, PG_PAGE_PATINA, SD_CYCLE, "Menu in _terminal",
      "Menu over a UP-Term window: Text or Graphical. Full screen: always Text.",
      VALS(v_termmenu), "text", SD_PATINA, SDF_AMSTR, AO(AM_TERMMENU), UC_MAX_VALUE, NORANGE,
      PG_AM_TERMMENU, 0, 0, 1, 0, AM_OWN_SHARED },
    { SDI_AM_GTHEME, "patina-gui-theme", 0, PG_PAGE_PATINA, SD_DYNLIST, "Me_nu theme",
      "Colours of the drawn menu: a shipped theme or one of your own.",
      NOVALS, "tokyo-night", SD_PATINA, SDF_AMSTR, AO(AM_GTHEME), UC_MAX_VALUE, NORANGE,
      PG_AM_GTHEME, 0, 0, 1, 0, AM_OWN_SHARED },
    { SDI_AM_FONT, "patina-menu-font", 0, PG_PAGE_PATINA, SD_FONT, "Menu _font",
      "The Winner menu font; empty: the built-in choice. Click to choose.",
      NOVALS, "", SD_PATINA, SDF_AMSTR, AO(AM_FONT), UC_MAX_VALUE, NORANGE, PG_AM_FONT, 0, 0, 1, 0, AM_OWN_SHARED },
    { SDI_AM_FLAT, "flat-system-look", 0, PG_PAGE_FLAT, SD_CHECK, "Flat system _look",
      "Flat frames and flat pen roles, your colours stay. Off: stock pens.",
      VALS(v_off_on), SD_FLAT_DEFAULT, SD_PATINA, SDF_AMSTR, AO(AM_FLAT), UC_MAX_VALUE, NORANGE, PG_AM_FLAT, 0, 0, 1, 0, AM_OWN_LOOK },
    { SDI_AM_FLATGAD, "flat-window-gadgets", 0, PG_PAGE_FLAT, SD_CHECK, "Flat _window gadgets",
      "Draw the close, depth and zoom gadgets of windows as flat glyphs.",
      VALS(v_off_on), SD_FLAT_DEFAULT, SD_PATINA, SDF_AMSTR, AO(AM_FLATGAD), UC_MAX_VALUE, NORANGE, PG_AM_FLATGAD, 0, 0, 1, 0, AM_OWN_LOOK },
    { SDI_AM_FLATSIZE, "flat-border-size", 0, PG_PAGE_FLAT, SD_CYCLE, "_Border and title size",
      "Stock: the size of the system. Thin: slimmer window borders and title bars.",
      VALS(v_flatsize), "stock", SD_PATINA, SDF_AMSTR, AO(AM_FLATSIZE), UC_MAX_VALUE, NORANGE,
      PG_AM_FLATSIZE, 0, 0, 1, 0, AM_OWN_LOOK },
    { SDI_AM_ICONSTYLE, "icon-style", 0, PG_PAGE_FLAT, SD_CYCLE, "Icon st_yle",
      "Filled: solid icons. Outline: thin lines. Applies at once; Restore undoes.",
      VALS(v_iconstyle), "filled", SD_PATINA, SDF_AMSTR, AO(AM_ICONSTYLE), UC_MAX_VALUE, NORANGE,
      PG_AM_ICONSTYLE, 0, 0, 1, 0, AM_OWN_LOOK },
    { SDI_AM_ICONTEXT, "icon-text", 0, PG_PAGE_FLAT, SD_CYCLE, "Icon label _text",
      "Plain, or an outline or shadow in the backdrop colour.",
      VALS(v_icontext), "plain", SD_PATINA, SDF_AMSTR, AO(AM_ICONTEXT), UC_MAX_VALUE, NORANGE,
      PG_AM_ICONTEXT, 0, 0, 1, 0, AM_OWN_LOOK },
    { SDI_AM_BORDERBLANK, "border-blank", 0, PG_PAGE_FLAT, SD_CHECK, "Blac_k screen border",
      "Native screens: black outside the picture, not colour 0. Off: stock border.",
      VALS(v_off_on), "on", SD_PATINA, SDF_AMSTR, AO(AM_BORDERBLANK), UC_MAX_VALUE, NORANGE, PG_AM_BORDERBLANK, 0, 0, 1, 0, AM_OWN_SHARED },
    { SDI_AM_UIAA, "ui-antialias", 0, PG_PAGE_FLAT, SD_CHECK, "Antialiase_d text",
      "Smooth text in menus, titles, gadgets, windows, icons; bitmap fonts too.",
      VALS(v_off_on), "on", SD_PATINA, SDF_AMSTR, AO(AM_UIAA), UC_MAX_VALUE, NORANGE, PG_AM_UIAA, 0, 0, 1, 0, AM_OWN_LOOK },
    { SDI_AM_FLATPRIV, "flat-private-screens", 0, PG_PAGE_FLAT, SD_CHECK, "Flat _private screens",
      "Flat frames on every screen. Screen theme exclude rules keep a screen stock.",
      VALS(v_off_on), "on", SD_PATINA, SDF_AMSTR, AO(AM_FLATPRIV), UC_MAX_VALUE, NORANGE, PG_AM_FLATPRIV, 0, 0, 1, 0, AM_OWN_LOOK },
    { SDI_AM_COPPER, "copper-colours", 0, PG_PAGE_FLAT, SD_CYCLE, "C_opper colours",
      "Native screens: exact theme colours by copper. A hack; turn off if wrong.",
      VALS(v_amcopper), "off", SD_PATINA, SDF_AMSTR, AO(AM_COPPER), UC_MAX_VALUE, NORANGE,
      PG_AM_COPPER, 0, 0, 1, 0, AM_OWN_LOOK },
    { SDI_AM_FLATSTATUS, 0, 0, PG_PAGE_FLAT, SD_INFO, "Flat st_atus",
      "What patina-flat reports: on, off, held, absent. Read only.",
      NOVALS, "", SD_UPTERM, SDF_NONE, 0, 0, NORANGE, PG_AM_FLATSTATUS, 0, 0, 1, 0, 0 },
};
const int sd_nsettings = SDI_COUNT;

/* The Patina keys no control of Prefs edits: they live in the file for the index (patina-index) and are
 * set by hand. They have no page, label or help; the rows above are all that Prefs shows. */
const sd_setting sd_hidden[SD_NHIDDEN] = {
    { -1, "patina-index-skip", 0, -1, SD_STRING, 0, 0, NOVALS, "", SD_PATINA, SDF_AMSTR, AO(AM_SKIP),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_WM },
    { -1, "patina-index-volumes", 0, -1, SD_STRING, 0, 0, NOVALS, "", SD_PATINA, SDF_AMSTR, AO(AM_VOLUMES),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_WM },
    { -1, "tile-gap", 0, -1, SD_STRING, 0, 0, NOVALS, "4", SD_PATINA, SDF_AMSTR, AO(AM_TILEGAP),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_WM },
    { -1, "tile-layout", 0, -1, SD_STRING, 0, 0, NOVALS, "dwindle", SD_PATINA, SDF_AMSTR, AO(AM_TILELAYOUT),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_WM },
    { -1, "tile-ratio", 0, -1, SD_STRING, 0, 0, NOVALS, "55", SD_PATINA, SDF_AMSTR, AO(AM_TILERATIO),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_WM },
    { -1, "tile-nmaster", 0, -1, SD_STRING, 0, 0, NOVALS, "1", SD_PATINA, SDF_AMSTR, AO(AM_TILENMASTER),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_WM },
    { -1, "ai-agent", 0, -1, SD_STRING, 0, 0, NOVALS, "claude", SD_PATINA, SDF_AMSTR, AO(AM_AGENT),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_SHARED },
    { -1, "shot-dir", 0, -1, SD_STRING, 0, 0, NOVALS, "RAM:Shots", SD_PATINA, SDF_AMSTR, AO(AM_SHOTDIR),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_WM },
    { -1, "desktop-theme", 0, -1, SD_STRING, 0, 0, NOVALS, "on", SD_PATINA, SDF_AMSTR, AO(AM_DESK),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_LOOK },
    { -1, "desktop-palette", 0, -1, SD_STRING, 0, 0, NOVALS, "on", SD_PATINA, SDF_AMSTR, AO(AM_DESKPAL),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_LOOK },
    { -1, "desktop-backdrop", 0, -1, SD_STRING, 0, 0, NOVALS, "on", SD_PATINA, SDF_AMSTR, AO(AM_DESKBACK),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_LOOK },
    { -1, "desktop-pointer", 0, -1, SD_STRING, 0, 0, NOVALS, "on", SD_PATINA, SDF_AMSTR, AO(AM_DESKPTR),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_LOOK },
    { -1, "desktop-labels", 0, -1, SD_STRING, 0, 0, NOVALS, "on", SD_PATINA, SDF_AMSTR, AO(AM_DESKLBL),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_LOOK },
    { -1, "welcome-shown", 0, -1, SD_STRING, 0, 0, NOVALS, "off", SD_PATINA, SDF_AMSTR, AO(AM_WELCOME),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_LOOK },
    { -1, "screen-themes", 0, -1, SD_STRING, 0, 0, NOVALS, "on", SD_PATINA, SDF_AMSTR, AO(AM_SCREENTHEMES),
      UC_MAX_VALUE, NORANGE, 0, 0, 0, 1, 0, AM_OWN_LOOK },
};

const sd_setting *sd_patina_key(int k)
{
    size_t off = AO(k);
    int i;
    for (i = 0; i < sd_nsettings; i++)
        if (sd_settings[i].store == SD_PATINA && sd_settings[i].off == off)
            return &sd_settings[i];
    for (i = 0; i < SD_NHIDDEN; i++)
        if (sd_hidden[i].off == off)
            return &sd_hidden[i];
    return 0;
}

static int sd_ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z')
            x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z')
            y = (char)(y - 'A' + 'a');
        if (x != y)
            return 0;
    }
    return *a == *b;
}

const sd_setting *sd_find_key(int store, const char *key)
{
    int i;
    for (i = 0; i < sd_nsettings; i++)
        if (sd_settings[i].store == store && sd_settings[i].key && !strcmp(sd_settings[i].key, key))
            return &sd_settings[i];
    return 0;
}

const sd_setting *sd_find_gadget(int id)
{
    int i, n;
    for (i = 0; i < sd_nsettings; i++) {
        const sd_setting *s = &sd_settings[i];
        for (n = 0; n < s->count; n++)
            if (id == s->gadget + n || (s->aux && id == s->aux + n) || (s->aux2 && id == s->aux2 + n))
                return s;
    }
    return 0;
}

int sd_value_index(const sd_setting *s, const char *file)
{
    int i;
    for (i = 0; i < s->nvalues; i++)
        if (s->values[i].file && sd_ieq(s->values[i].file, file))
            return i;
    return -1;
}

const char *sd_shown_string(const sd_setting *s, const char *t)
{
    return (!t || !*t) && s->kind == SD_STRING && s->nvalues > 1 ? s->values[0].file : t;
}

const char *sd_preset_next(const sd_setting *s, const char *cur)
{
    int i, n = s->nvalues - 1;      /* the typed entry has no file text */
    long c;
    cur = sd_shown_string(s, cur);
    c = atol(cur);
    for (i = 0; i < n; i++)
        if (sd_ieq(s->values[i].file, cur))
            return s->values[(i + 1) % n].file;
    if (s->kind == SD_INT)
        for (i = 0; i < n; i++)
            if (atol(s->values[i].file) > c)
                return s->values[i].file;
    return s->values[0].file;
}

int sd_conf_index(const sd_setting *s, const upconf *c, const char *p)
{
    int x = sd_value_index(s, upconf_str(c, p, s->key, s->def));
    return x < 0 ? sd_def_index(s) : x;
}

int sd_conf_key_index(const char *key, const upconf *c, const char *p)
{
    const sd_setting *s = sd_find_key(SD_UPTERM, key);
    return s && s->nvalues && !SD_HAS_PRESETS(s) ? sd_conf_index(s, c, p) : 0;
}

const int sd_write_order[] = {
    SDI_FALLBACK, SDI_SCREEN, SDI_SCREEN_MODE, SDI_SCROLLBACK, SDI_ASPECT, SDI_BACKSPACE, SDI_AMIGAKEYS,
    SDI_DITHER, SDI_COPPER, SDI_COPPER_PENS, SDI_OUTLINE_AA, SDI_PADDING, SDI_BLEND_DEST, SDI_SCROLL_MODE, SDI_HLCAT, SDI_SPLIT_RESTORE, SDI_CLIPBOARD, SDI_RIP, SDI_LINK, SDI_TERM, SDI_COLORS,
    SDI_CURSOR, SDI_BLINK, SDI_BELL, SDI_BOLD, SDI_META, SDI_COPY, SDI_WHEEL, SDI_REFLOW, SDI_MUSIC, SDI_SCROLLBAR, SDI_WINBORDER, SDI_WINTITLE,
    SDI_COMPLETE, SDI_KC_MATCH, SDI_KC_INFO, SDI_KC_CACHE,
    /* the look */
    SDI_FONT, SDI_CURSOR_COLOUR, SDI_FG, SDI_BG, SDI_SELFG, SDI_SELBG, SDI_PALETTE
};
const int sd_nwrite = (int)(sizeof(sd_write_order) / sizeof(sd_write_order[0]));
const int sd_nstyle = 7;

int sd_def_index(const sd_setting *s)
{
    int i = sd_value_index(s, s->def);
    return i < 0 ? 0 : i;
}

int sd_index(const sd_setting *s, const void *store)
{
    const char *at = (const char *)store + s->off;
    prefs_kc k;
    int i;
    switch (s->ftype) {
    case SDF_INT:
        i = *(const int *)at;
        return i >= 0 && i < s->nvalues ? i : sd_def_index(s);
    case SDF_STR:
    case SDF_AMSTR:
        i = sd_value_index(s, at);
        return i < 0 ? sd_def_index(s) : i;
    case SDF_KC_MATCH:
        prefs_kc_decode(at, &k);
        return k.match;
    case SDF_KC_COMMON:
        prefs_kc_decode(at, &k);
        return k.common != 0;
    case SDF_KC_SILENT:
        prefs_kc_decode(at, &k);
        return k.silent != 0;
    }
    return 0;
}

void sd_set_index(const sd_setting *s, void *store, int index)
{
    char *at = (char *)store + s->off;
    prefs_kc k;
    if (index < 0 || index >= s->nvalues)
        return;
    switch (s->ftype) {
    case SDF_INT:
        *(int *)at = index;
        break;
    case SDF_STR:
    case SDF_AMSTR:
        strncpy(at, s->values[index].file, (size_t)s->size - 1);
        at[s->size - 1] = 0;
        break;
    case SDF_KC_MATCH:
    case SDF_KC_COMMON:
    case SDF_KC_SILENT:
        prefs_kc_decode(at, &k);
        if (s->ftype == SDF_KC_MATCH)
            k.match = index;
        else if (s->ftype == SDF_KC_COMMON)
            k.common = index;
        else
            k.silent = index;
        prefs_kc_encode(&k, at, s->size);
        break;
    }
}

char *sd_string(const sd_setting *s, void *store, int n)
{
    if ((s->nvalues && !SD_HAS_PRESETS(s)) || (s->ftype != SDF_STR && s->ftype != SDF_AMSTR) || n < 0 || n >= s->count)
        return 0;
    return (char *)store + s->off + (size_t)n * (size_t)s->size;
}

int sd_text_check(const sd_setting *s, const char *text)
{
    long v = 0;
    const char *p;
    if (s->kind != SD_INT && s->kind != SD_STRING)
        return SD_TEXT_KIND;
    if (s->kind == SD_STRING) {
        if ((s->nvalues && !SD_HAS_PRESETS(s)) || (s->ftype != SDF_STR && s->ftype != SDF_AMSTR))
            return SD_TEXT_KIND;
        if (strlen(text) >= (size_t)s->size)
            return SD_TEXT_LONG;
        for (p = text; *p; p++)
            if ((unsigned char)*p < ' ' || *p == 0x7f)
                return SD_TEXT_CTRL;
        return SD_TEXT_OK;
    }
    if (!*text)
        return SD_TEXT_OK;
    for (p = text; *p; p++) {
        if (*p < '0' || *p > '9')
            return SD_TEXT_NAN;
        if (v <= s->max)
            v = v * 10 + (*p - '0');
    }
    return v < s->min || v > s->max ? SD_TEXT_RANGE : SD_TEXT_OK;
}

const char *sd_text_reason(int check)
{
    switch (check) {
    case SD_TEXT_NAN:   return "not a whole number";
    case SD_TEXT_RANGE: return "out of range";
    case SD_TEXT_LONG:  return "too long";
    case SD_TEXT_CTRL:  return "no control characters";
    default:            return "not a text or number setting";
    }
}

/* ---- menu rows ---- */

static const char *const sd_page_names[PG_NPAGES_ALL] = {
    "general", "colors", "palette", "keyboard", "advanced", "patina", "flat",
    "theme", "theme-swatches", "theme-groups", "theme-elements", "theme-type", "theme-shape", "theme-states", "theme-desktop",
    "theme-files", "theme-screens"
};

int sd_page_by_name(const char *name)
{
    int i;
    for (i = 0; name && i < PG_NPAGES_ALL; i++)
        if (!strcmp(name, sd_page_names[i]))
            return i >= PG_NPAGES_SHOWN && i < PG_NPAGES ? -1 : i; /* a hidden Prefs page (prefs_ui.h) is not there */
    return -1;
}

const char *sd_page_name(int page)
{
    return page >= 0 && page < PG_NPAGES_ALL ? sd_page_names[page] : 0;
}

int sd_label_plain(const sd_setting *s, char *out, int n)
{
    const char *p;
    int len = 0;
    if (n < 1)
        return 0;
    for (p = s->label ? s->label : ""; *p && len < n - 1; p++)
        if (*p != '_')
            out[len++] = *p;
    out[len] = 0;
    return len;
}

static sd_mode_namer_fn sd_mode_namer;

void sd_set_mode_namer(sd_mode_namer_fn fn)
{
    sd_mode_namer = fn;
}

/* the text a row shows for its value; "" for a kind that shows "..." */
static const char *row_value(const sd_setting *s, const void *store, char *hex)
{
    char *t;
    switch (s->kind) {
    case SD_CHECK:
    case SD_CYCLE:
        return s->values[sd_index(s, store)].text;
    case SD_PALETTE:
    case SD_THEME:
    case SD_PROFILE:
        return "...";
    }
    t = (char *)sd_shown_string(s, sd_string(s, (void *)store, 0));
    if (!t || !*t)
        return s->kind == SD_STRING ? "(empty)" : "default";
    if (s->kind == SD_COLOUR) {
        hex[0] = '#';
        strncpy(hex + 1, t, UC_MAX_VALUE);
        hex[UC_MAX_VALUE + 1] = 0;
        return hex;
    }
    if (s->kind == SD_SCREENMODE && sd_mode_namer) {
        unsigned long id;
        if (prefs_mode_parse(t, &id) && id && sd_mode_namer(id, hex, UC_MAX_VALUE + 2))
            return hex;
    }
    return t;
}

int sd_row_label(const sd_setting *s, const void *store, char *buf, int width)
{
    char hex[UC_MAX_VALUE + 2];
    const char *v = row_value(s, store, hex);
    int len = sd_label_plain(s, buf, width), room, vl = (int)strlen(v);
    if (len + 2 >= width)
        return len;
    if (len + 2 + vl >= width && width - 1 - 2 - vl >= 3) {
        /* the whole row does not fit but the value does with a shortened label: cut the label (".." marks
         * it), keep the value, which is what the user is changing */
        int head = width - 1 - 2 - vl;
        buf[head - 2] = '.';
        buf[head - 1] = '.';
        len = head;
    }
    buf[len++] = ':';
    buf[len++] = ' ';
    room = width - 1 - len;
    if (vl > room) {
        /* cut the value, never the label; "..", or a bare cut when there is no room for them */
        if (room >= 4) {
            memcpy(buf + len, v, (size_t)(room - 2));
            buf[len + room - 2] = '.';
            buf[len + room - 1] = '.';
        } else
            memcpy(buf + len, v, (size_t)room);
        vl = room;
    } else
        memcpy(buf + len, v, (size_t)vl);
    buf[len + vl] = 0;
    return len + vl;
}
