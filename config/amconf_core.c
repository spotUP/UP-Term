/* amconf_core (see amconf_core.h). */
#include <stdlib.h>
#include "app_names.h"
#include <string.h>
#include "amconf_core.h"
#include "render/desk_core.h"


/* one parse table: the whole file is never held twice */
static upconf g_conf;
static char g_buf[UC_MAX_FILE];

void amconf_defaults(am_prefs *out)
{
    int k;
    memset(out, 0, sizeof *out);
    for (k = 0; k < AM_NKEYS; k++)
        strcpy(out->val[k], am_keys[k].def);
}

int amconf_own = AMCONF_OWN;

/* the keys whose owner is in own, from text already parsed into g_conf */
static void take_keys(am_prefs *out, int own)
{
    int k;
    for (k = 0; k < AM_NKEYS; k++)
        if (am_keys[k].owner & own) {
            const char *v = upconf_str(&g_conf, "default", am_keys[k].name, am_keys[k].def);
            strncpy(out->val[k], v, UC_MAX_VALUE - 1);
            out->val[k][UC_MAX_VALUE - 1] = 0;
        }
}

int amconf_parse(const char *buf, long len, am_prefs *out)
{
    amconf_defaults(out);
    upconf_clear(&g_conf);
    upconf_parse(&g_conf, buf, len);
    take_keys(out, AM_OWN_ALL);
    return 1;
}

int amconf_legacy(const char *upterm_buf, long len, am_prefs *out)
{
    return amconf_parse(upterm_buf, len, out);
}

#define AM_HDR(name) "; " name " preferences. Written by the " name " preferences window (Exchange: Show Interface).\n"

long amconf_merge(const am_prefs *p, int own, const char *hdr, const char *old, long old_len, char *buf, long cap)
{
    long n = 0, body;
    int k;
    upconf_clear(&g_conf);
    if (old_len >= 0) {
        upconf_parse(&g_conf, old, old_len);
        if (g_conf.overflow)
            return -1;
    } else {
        n = (long)strlen(hdr);
        if (n >= cap)
            return -1;
        memcpy(buf, hdr, (size_t)n);
    }
    for (k = 0; k < AM_NKEYS; k++)
        if (am_keys[k].owner & own) {
            if (strcmp(p->val[k], am_keys[k].def) != 0)
                upconf_set(&g_conf, "default", am_keys[k].name, p->val[k]);
            else
                upconf_del(&g_conf, "default", am_keys[k].name);
        }
    body = upconf_save(&g_conf, buf + n, cap - n);
    return body < 0 ? -1 : n + body;
}

long amconf_serialize(const am_prefs *p, char *buf, long cap)
{
    return amconf_merge(p, AM_OWN_ALL, AM_HDR(APP_NAME), 0, -1, buf, cap);
}

void amconf_to_fields(const am_prefs *p, prefs_fields *f)
{
    strncpy(f->am_music, p->val[AM_MUSIC], sizeof f->am_music - 1);
    strncpy(f->am_demo, p->val[AM_DEMO], sizeof f->am_demo - 1);
    strncpy(f->am_hide, p->val[AM_HIDE], sizeof f->am_hide - 1);
    strncpy(f->am_font, p->val[AM_FONT], sizeof f->am_font - 1);
    strncpy(f->am_gtheme, p->val[AM_GTHEME], sizeof f->am_gtheme - 1);
    f->am_icons = amconf_icons(p);
    f->am_mode = amconf_style(p);
    f->am_termmenu = amconf_term_menu(p);
    f->am_flat = amconf_flat_index(p, AM_FLAT);
    f->am_flatgad = amconf_flat_index(p, AM_FLATGAD);
    f->am_flatsize = amconf_flat_index(p, AM_FLATSIZE);
    f->am_iconstyle = amconf_icon_outline(p);
    f->am_icontext = amconf_icon_text(p);
    f->am_borderblank = amconf_flat_index(p, AM_BORDERBLANK);
    f->am_uiaa = amconf_flat_index(p, AM_UIAA);
    f->am_flatpriv = amconf_flat_index(p, AM_FLATPRIV);
    f->am_copper = amconf_copper(p);
}

void amconf_from_fields(am_prefs *p, const prefs_fields *f)
{
    strcpy(p->val[AM_MUSIC], f->am_music);
    strcpy(p->val[AM_DEMO], f->am_demo);
    strcpy(p->val[AM_HIDE], f->am_hide);
    strcpy(p->val[AM_FONT], f->am_font);
    strcpy(p->val[AM_GTHEME], f->am_gtheme[0] ? f->am_gtheme : am_keys[AM_GTHEME].def);
    strcpy(p->val[AM_ICONS], f->am_icons == UC_ICONS_AMIGA ? "amiga" : f->am_icons == UC_ICONS_NONE ? "none" : "generic");
    strcpy(p->val[AM_STYLE], f->am_mode == UC_MENU_TEXT ? "text" : f->am_mode == UC_MENU_MINIMAL ? "minimal" : "graphical");
    strcpy(p->val[AM_TERMMENU], f->am_termmenu == UC_TERMMENU_GRAPHICAL ? "graphical" : "text");
    strcpy(p->val[AM_FLAT], f->am_flat ? "on" : "off");
    strcpy(p->val[AM_FLATGAD], f->am_flatgad ? "on" : "off");
    strcpy(p->val[AM_FLATSIZE], f->am_flatsize ? "thin" : "stock");
    strcpy(p->val[AM_ICONSTYLE], f->am_iconstyle ? "outline" : "filled");
    strcpy(p->val[AM_ICONTEXT], f->am_icontext == 1 ? "outline" : f->am_icontext == 2 ? "shadow" : "plain");
    strcpy(p->val[AM_BORDERBLANK], f->am_borderblank ? "on" : "off");
    strcpy(p->val[AM_UIAA], f->am_uiaa ? "on" : "off");
    strcpy(p->val[AM_FLATPRIV], f->am_flatpriv ? "on" : "off");
    strcpy(p->val[AM_COPPER], f->am_copper == 1 ? "bar" : f->am_copper == 2 ? "bar-title" : f->am_copper == 3 ? "bar-title-backdrop" : "off");
}

int amconf_icons(const am_prefs *p)
{
    return upconf_app_icons(p->val[AM_ICONS]);
}

int amconf_style(const am_prefs *p)
{
    return upconf_menu_style_value(p->val[AM_STYLE]);
}

int amconf_flat_index(const am_prefs *p, int key)
{
    const char *v = p->val[key];
    return !strcmp(v, "on") || !strcmp(v, "thin") || !strcmp(v, "block");
}

int amconf_icon_outline(const am_prefs *p)
{
    return !strcmp(p->val[AM_ICONSTYLE], "outline");
}

int amconf_icon_text(const am_prefs *p)
{
    return !strcmp(p->val[AM_ICONTEXT], "outline") ? 1 : !strcmp(p->val[AM_ICONTEXT], "shadow") ? 2 : 0;
}

int amconf_copper(const am_prefs *p)
{
    const char *v = p->val[AM_COPPER];
    return !strcmp(v, "bar") ? 1 : !strcmp(v, "bar-title") ? 2 : !strcmp(v, "bar-title-backdrop") ? 3 : 0;
}

int amconf_term_menu(const am_prefs *p)
{
    return upconf_term_menu_value(p->val[AM_TERMMENU]);
}

const char *amconf_agent(const am_prefs *p)
{
    const char *s = p->val[AM_AGENT];
    return *s ? s : am_keys[AM_AGENT].def;
}

const char *amconf_shot_dir(const am_prefs *p)
{
    const char *s = p->val[AM_SHOTDIR];
    return *s ? s : am_keys[AM_SHOTDIR].def;
}

static int amconf_on(const am_prefs *p, int k)
{
    const char *s = p->val[k];
    if (!*s)
        s = am_keys[k].def;
    return !strcmp(s, "on");
}

int amconf_desk_master(const am_prefs *p)
{
    return amconf_on(p, AM_DESK);
}

unsigned amconf_desk_mask(const am_prefs *p)
{
    unsigned m = 0;
    int t;
    if (!amconf_on(p, AM_DESK))
        return 0;
    for (t = 0; t < AM_DESKLBL - AM_DESKPAL + 1; t++)
        if (amconf_on(p, AM_DESKPAL + t))
            m |= 1u << t;
    /* FLAT-P1-2: the thin border and title size is the IControl geometry; stock writes nothing (an off switch restores the snapshot) */
    if (amconf_flat_index(p, AM_FLATSIZE))
        m |= 1u << DT_ICONTROL;
    return m;
}

int amconf_desk_flat_pens(const am_prefs *p)
{
    return amconf_flat_index(p, AM_FLAT);
}

int amconf_tile_gap(const am_prefs *p)
{
    const char *s = p->val[AM_TILEGAP];
    long v = 0;
    if (!*s)
        s = am_keys[AM_TILEGAP].def;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') {
            v = -1;
            break;
        }
        v = v * 10 + (*s - '0');
        if (v > AM_TILEGAP_MAX)
            break;
    }
    if (v < 0 || v > AM_TILEGAP_MAX)
        return (int)(am_keys[AM_TILEGAP].def[0] - '0');
    return (int)v;
}

/* whole digits only, value in lo..hi, else the key's default (same rule as amconf_tile_gap) */
static int digits_in(const char *s, int lo, int hi, int key)
{
    long v = 0;
    const char *d = s;
    if (!*d)
        return atoi(am_keys[key].def);
    for (; *d; d++) {
        if (*d < '0' || *d > '9')
            return atoi(am_keys[key].def);
        v = v * 10 + (*d - '0');
        if (v > hi)
            return atoi(am_keys[key].def);
    }
    return v < lo ? atoi(am_keys[key].def) : (int)v;
}

const char *amconf_tile_layout(const am_prefs *p)
{
    const char *s = p->val[AM_TILELAYOUT];
    return *s ? s : am_keys[AM_TILELAYOUT].def;
}

int amconf_tile_ratio(const am_prefs *p)
{
    return digits_in(p->val[AM_TILERATIO], AM_TILERATIO_MIN, AM_TILERATIO_MAX, AM_TILERATIO);
}

int amconf_tile_nmaster(const am_prefs *p)
{
    return digits_in(p->val[AM_TILENMASTER], 1, AM_TILENM_MAX, AM_TILENMASTER);
}

int amconf_need_migrate(int envarc_new_exists)
{
    return !envarc_new_exists;
}

/* the text of the first of ENV:, ENVARC: in paths, into g_buf; its length, -1 for neither. *t the one read. */
static long read_first(const amconf_io *io, const prefs_paths *paths, int *t)
{
    for (*t = PREFS_T_ENV; *t <= PREFS_T_ENVARC; (*t)++) {
        long n = io->read(io->fs->ctx, paths->path[*t], g_buf, (long)sizeof g_buf);
        if (n >= 0)
            return n;
    }
    return -1;
}

static int read_keys(const amconf_io *io, const prefs_paths *paths, am_prefs *out, int own)
{
    int t;
    long n = read_first(io, paths, &t);
    if (n < 0)
        return -1;
    upconf_clear(&g_conf);
    upconf_parse(&g_conf, g_buf, n);
    take_keys(out, own);
    return t;
}

int amconf_load_with(const amconf_io *io, am_prefs *out)
{
    int look, wm;
    amconf_defaults(out);
    look = read_keys(io, &prefs_paths_look, out, AM_OWN_LOOK | AM_OWN_SHARED);
    wm = read_keys(io, &prefs_paths_wm, out, AM_OWN_WM);
    if (wm < 0 && look >= 0)
        read_keys(io, &prefs_paths_look, out, AM_OWN_WM); /* before the split the WM keys were in the look file */
    if (look >= 0 || wm >= 0)
        return (look >= 0 ? look : wm) == PREFS_T_ENV ? AMCONF_ENV : AMCONF_ENVARC;
    wm = read_keys(io, &prefs_paths_upterm, out, AM_OWN_ALL);
    if (wm >= 0)
        return wm == PREFS_T_ENV ? AMCONF_LEGACY_ENV : AMCONF_LEGACY_ENVARC;
    return AMCONF_DEFAULTS;
}

static am_prefs borrow_fallback;
am_prefs *amconf_borrow_with(const amconf_io *io)
{
    am_prefs *p = (am_prefs *)(io->alloc ? io->alloc(sizeof *p) : malloc(sizeof *p));
    if (!p) {
        amconf_defaults(&borrow_fallback);
        return &borrow_fallback;
    }
    amconf_load_with(io, p);
    return p;
}

void amconf_return_with(const amconf_io *io, am_prefs *p)
{
    if (!p || p == &borrow_fallback)
        return;
    if (io->release)
        io->release(p);
    else
        free(p);
}

/* no WM file yet, and p's WM keys are still what the load took from the look file (or the UP-Term file) */
static int wm_unchanged(const amconf_io *io, const am_prefs *p)
{
    static am_prefs was; /* off the stack: small Amiga stacks */
    int k;
    amconf_defaults(&was);
    if (read_keys(io, &prefs_paths_look, &was, AM_OWN_WM) < 0)
        read_keys(io, &prefs_paths_upterm, &was, AM_OWN_WM);
    for (k = 0; k < AM_NKEYS; k++)
        if ((am_keys[k].owner & AM_OWN_WM) && strcmp(p->val[k], was.val[k]) != 0)
            return 0;
    return 1;
}

int amconf_save_with(const amconf_io *io, const am_prefs *p, int keep, int *failed)
{
    static char out[UC_MAX_FILE];
    static const struct {
        const prefs_paths *paths;
        int owners;
        const char *hdr;
    } files[2] = {
        { &prefs_paths_look, AM_OWN_LOOK | AM_OWN_SHARED, AM_HDR(APP_LOOK_DIR) },
        { &prefs_paths_wm, AM_OWN_WM, AM_HDR(APP_WM_DIR) }
    };
    int f, t, r;
    for (f = 0; f < 2; f++) {
        int own = amconf_own & files[f].owners;
        long old, n;
        if (!own)
            continue;
        old = read_first(io, files[f].paths, &t);
        if (old < 0 && files[f].paths == &prefs_paths_wm && wm_unchanged(io, p))
            continue;
        n = amconf_merge(p, own, files[f].hdr, g_buf, old, out, (long)sizeof out);
        if (n < 0) {
            *failed = PREFS_T_ENV;
            return PREFS_INSTALL_WRITE;
        }
        r = prefs_save_at(io->fs, io->dir, files[f].paths, out, n, keep, failed);
        if (r != PREFS_INSTALL_OK)
            return r;
    }
    return PREFS_INSTALL_OK;
}

int amconf_save_fields_with(const amconf_io *io, am_prefs *cur, int *src, const prefs_fields *f, int keep, int *failed)
{
    am_prefs *next = (am_prefs *)(io->alloc ? io->alloc(sizeof *next) : malloc(sizeof *next));
    int r;
    if (!next)
        return PREFS_INSTALL_WRITE;
    *next = *cur;
    amconf_from_fields(next, f);
    if (memcmp(next, cur, sizeof *next) == 0 && *src < AMCONF_LEGACY_ENV) {
        r = PREFS_INSTALL_OK;
    } else {
        r = amconf_save_with(io, next, keep, failed);
        if (r == PREFS_INSTALL_OK) {
            *cur = *next;
            *src = keep ? AMCONF_ENVARC : AMCONF_ENV;
        }
    }
    amconf_return_with(io, next);
    return r;
}

int amconf_migrate_with(const amconf_io *io)
{
    am_prefs *p;
    int failed, r;
    if (!amconf_need_migrate(io->fs->exists(io->fs->ctx, prefs_paths_look.path[PREFS_T_ENVARC])))
        return AMCONF_MIG_NONE;
    p = amconf_borrow_with(io); /* nothing of the new name exists yet: the legacy keys, or the defaults */
    r = amconf_save_with(io, p, 1, &failed);
    amconf_return_with(io, p);
    return r == PREFS_INSTALL_OK ? AMCONF_MIG_DONE : AMCONF_MIG_FAILED;
}

