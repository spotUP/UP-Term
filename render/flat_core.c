/* patina-flat core: see flat_core.h. */
#include <string.h>
#include <stdio.h>
#include "flat_core.h"
#include "flat_glyph.h"
#include "iconpen_core.h"
#include "gthemes_core.h"
#include "../device/romspan.h"

void flat_init(flat_state *s)
{
    memset(s, 0, sizeof *s);
    s->version = FLAT_VERSION;
    s->size = FLAT_STATE_SIZE;
}

int flat_check(const void *p, size_t avail)
{
    const flat_state *s = (const flat_state *)p;
    if (!p || avail < 4)
        return FLAT_ERR_SIZE;
    if (s->version != FLAT_VERSION)
        return FLAT_ERR_VERSION;
    if (s->size != FLAT_STATE_SIZE || avail < FLAT_STATE_SIZE)
        return FLAT_ERR_SIZE;
    return FLAT_OK;
}

const char *flat_status_word(const flat_state *s, int found)
{
    if (!found || !s)
        return "absent";
    if (s->held)
        return "held";
    return s->enabled ? "on" : "off";
}

int flat_status_line(const void *p, size_t avail, int found, char *out, size_t cap)
{
    int rc = found ? flat_check(p, avail) : FLAT_OK, n;
    const flat_state *s = (const flat_state *)p;
    if (cap < 48)
        return 0;
    if (!found || rc != FLAT_OK)
        n = snprintf(out, cap, "flat=absent%s", !found ? "" : rc == FLAT_ERR_VERSION ? " bad=version" : " bad=size");
    else
        n = snprintf(out, cap, "flat=%s calls=%lu chained=%d%s%s", flat_status_word(s, 1), (unsigned long)s->calls,
                     s->still_chained ? 1 : 0, s->held ? " why=" : "", s->held ? flat_held_name(s->held) : "");
    return n > 0 && (size_t)n < cap ? n : 0;
}

int flat_loop_line(unsigned long beat, unsigned stage, unsigned refuse, unsigned long nrefuse, char *out, size_t cap)
{
    static const char *const stg[FLAT_STG_COUNT] = {
        "none", "wait", "pens_sync", "install", "lock_wb", "pens", "draw_sync", "reap_list", "reap_icl", "marker", "scan",
        "status", "unpatch", "tx_remove", "rf_remove", "hook_remove", "free", "cg_remove"
    };
    static const char *const ref[FLAT_REF_COUNT] = { "none", "dopus", "text", "rectfill", "hook", "record", "gadtools" };
    int n;
    if (cap < 64)
        return 0;
    n = snprintf(out, cap, "loop beat=%lu stage=%s refused=%s refusals=%lu", beat, stage < FLAT_STG_COUNT ? stg[stage] : "bad",
                 refuse < FLAT_REF_COUNT ? ref[refuse] : "bad", nrefuse);
    return n > 0 && (size_t)n < cap ? n : 0;
}

int flat_can_exit(const flat_state *s)
{
    return !s || !s->still_chained;
}

void flat_swap_init(flat_swap *w)
{
    memset(w, 0, sizeof *w);
}

int flat_swap_install(flat_swap *w, uintptr_t *slot, uintptr_t ours)
{
    if (!w || !slot || !ours)
        return FLAT_ERR_ARG;
    if (w->installed || *slot == ours)
        return FLAT_ERR_DOUBLE;
    w->saved = *slot;
    w->ours = ours;
    *slot = ours;
    w->installed = 1;
    w->inert = 0;
    return FLAT_OK;
}

int flat_swap_remove(flat_swap *w, uintptr_t *slot, flat_state *st)
{
    if (!w || !slot || !w->installed)
        return FLAT_NOT_INSTALLED;
    if (*slot != w->ours) {                 /* a foreign hook sits on top: never write our saved value over it */
        if (st)
            st->still_chained = 1;
        w->inert = 1;
        return FLAT_STILL_CHAINED;
    }
    *slot = w->saved;
    w->installed = 0;
    w->inert = 0;
    if (st)
        st->still_chained = 0;
    return FLAT_REMOVED;
}

static void put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

void flat_tramp_build(unsigned char *out, uint32_t counter_addr, uint32_t saved_addr)
{
    static const unsigned char code[16] = {
        0x2F, 0x08,             /*  0 move.l a0,-(sp) */
        0x20, 0x7A, 0x00, 0x0C, /*  2 movea.l 16(pc),a0   (ext word at 4, data at 16) */
        0x52, 0x90,             /*  6 addq.l #1,(a0) */
        0x20, 0x5F,             /*  8 movea.l (sp)+,a0 */
        0x2F, 0x3A, 0x00, 0x08, /* 10 move.l 20(pc),-(sp) (ext word at 12, data at 20) */
        0x4E, 0x75              /* 14 rts: jumps to the saved routine, returns to the original caller */
    };
    memcpy(out, code, sizeof code);
    put32(out + 16, counter_addr);
    put32(out + 20, saved_addr);
}

int flat_conv(unsigned intuition_version)
{
    return intuition_version < 44 ? FLAT_CONV_STACK : FLAT_CONV_REG;
}

/* ---- FLAT-D4 ---- */
static const flat_dopus_build dopus_table[] = {
    { 73, 8, { 0x780fd46bu, 0xba2cf172u, 0xbdaa116au, 0xf8b63678u }, 0xde34u },   /* DOpus 5.104 (LIB_VERSION 73, LIB_REVISION 8), measured on rig 5 (OS 3.2) by STATUS "sums=" (flat_sum_reloc, same at two load addresses); s66 bevel 0x166d8: sum and offset from the 5.104 code hunk (0x2450c - 0x166d8); DT-11 RenderImage 0x10d88 (LVO -654 jump target): sum from the same hunk, same tool that reproduces the DrawBox and FieldBox sums */
    { 68, 16, { 0x05a329c5u, 0xaa2c535eu, 0 }, 0 },  /* DOpus 5.82 (Magellan II; LIB_VERSION 68, LIB_REVISION 16), measured on rig 95 (OS 3.1 master) by STATUS "sums=" (flat_sum_reloc, same after a second boot, see thoughts/shared/s61-evidence/b8-dopus-582-flat.md) */
};

const flat_dopus_build *flat_dopus_table(int *n)
{
    if (n)
        *n = (int)(sizeof dopus_table / sizeof dopus_table[0]);
    return dopus_table;
}

uint32_t flat_sum(const void *p, size_t len)
{
    const unsigned char *b = (const unsigned char *)p;
    uint32_t sum = 0;
    size_t i;
    for (i = 0; i + 4 <= len; i += 4)
        sum += ((uint32_t)b[i] << 24) | ((uint32_t)b[i + 1] << 16) | ((uint32_t)b[i + 2] << 8) | b[i + 3];
    return sum ? sum : 1;
}

/* A routine's bytes carry absolute addresses (relocations) that differ with every load address, so a plain sum of the
 * first bytes changes from boot to boot. Skip the long that follows an opcode word with an absolute-long operand
 * (source EA 7/1, or the destination EA of a MOVE), and fingerprint the rest. */
uint32_t flat_sum_reloc(const void *p, size_t len)
{
    const unsigned char *b = (const unsigned char *)p;
    uint32_t sum = 0;
    size_t i = 0;
    while (i + 2 <= len) {
        unsigned op = ((unsigned)b[i] << 8) | b[i + 1];
        sum = (sum << 5 | sum >> 27) ^ op;
        i += 2;
        if ((op & 0x3f) == 0x39 || (op < 0x4000 && ((op >> 6) & 7) == 7 && ((op >> 9) & 7) == 1))
            i += 4;                     /* absolute-long operand: relocated, not part of the fingerprint */
    }
    return sum ? sum : 1;
}

uint32_t flat_jmp_target(const unsigned char *e)
{
    if (!e || e[0] != 0x4E || e[1] != 0xF9)
        return 0;
    return ((uint32_t)e[2] << 24) | ((uint32_t)e[3] << 16) | ((uint32_t)e[4] << 8) | e[5];
}

uint32_t flat_fieldbox_body(const unsigned char *s, uint32_t stub_addr)
{
    static const unsigned char head[4] = {0x2f, 0x0a, 0x2f, 0x39}, tail[8] = {0x2f, 0x0a, 0x2f, 0x09, 0x2f, 0x08, 0x4e, 0xba};
    /* 5.82: subq.w #4,sp; move.l a4,-(sp); lea 48(a6),a4; move.l <global>(a4),-(sp); a2/a1/a0 pushed; a6 to 20(sp);
     * bsr.w body. Same four stack arguments at 4..16(sp) on entry, so the same body hook fits. */
    static const unsigned char head82[6] = {0x59, 0x4f, 0x2f, 0x0c, 0x49, 0xee},
                               tail82[12] = {0x2f, 0x0a, 0x2f, 0x09, 0x2f, 0x08, 0x2f, 0x4e, 0x00, 0x14, 0x61, 0x00};
    int16_t d;
    if (!s)
        return 0;
    if (!memcmp(s, head82, 6) && !memcmp(s + 12, tail82, 12)) {
        d = (int16_t)(((unsigned)s[24] << 8) | s[25]);
        return stub_addr + 24 + (uint32_t)(int32_t)d;
    }
    if (memcmp(s, head, 4) || memcmp(s + 8, tail, 8))
        return 0;
    d = (int16_t)(((unsigned)s[16] << 8) | s[17]);
    return stub_addr + 16 + (uint32_t)(int32_t)d;
}

int flat_body_prologue(int el, const unsigned char *body)
{
    static const unsigned char box[6] = {0x48, 0xe7, 0x30, 0x12, 0x24, 0x08};
    static const unsigned char field[8] = {0x48, 0xe7, 0x20, 0x32, 0x41, 0xef, 0x00, 0x14};
    static const unsigned char field82[6] = {0x59, 0x4f, 0x48, 0xe7, 0x00, 0x36}; /* 5.82: subq.w #4,sp; movem.l a2/a3/a5/a6,-(sp) */
    static const unsigned char bevel[8] = {0x48, 0xe7, 0x38, 0x32, 0x41, 0xef, 0x00, 0x20};
    if (!body)
        return 0;
    if (el == FLAT_EL_DRAWBOX)
        return memcmp(body, box, sizeof box) ? 0 : (int)sizeof box;
    if (el == FLAT_EL_FIELDBOX)
        return !memcmp(body, field, sizeof field) ? (int)sizeof field : !memcmp(body, field82, sizeof field82) ? (int)sizeof field82 : 0;
    if (el == FLAT_EL_BEVEL)
        return memcmp(body, bevel, sizeof bevel) ? 0 : (int)sizeof bevel;
    return 0;
}

int flat_dopus_arrow_name(const char *name)
{
    static const char want[] = "toolbararrow.image";
    const char *b = name, *p;
    size_t i;
    if (!name)
        return 0;
    for (p = name; *p; p++)
        if (*p == ':' || *p == '/')
            b = p + 1;
    for (i = 0; i < sizeof want - 1; i++) {
        char c = b[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if (c != want[i])
            return 0;
    }
    return b[i] == 0;
}

uint32_t flat_bevel_body(const flat_dopus_build *tab, int n, unsigned version, unsigned revision, uint32_t drawbox_body)
{
    int i;
    for (i = 0; tab && drawbox_body && i < n; i++)
        if (tab[i].version == version && tab[i].revision == revision)
            return tab[i].bevel_off && tab[i].bevel_off < drawbox_body ? drawbox_body - tab[i].bevel_off : 0;
    return 0;
}

void flat_jmp_build(unsigned char *out, uint32_t t)
{
    out[0] = 0x4e; out[1] = 0xf9;
    out[2] = (unsigned char)(t >> 24); out[3] = (unsigned char)(t >> 16);
    out[4] = (unsigned char)(t >> 8); out[5] = (unsigned char)t;
}

int flat_body_tramp_build(unsigned char *out, const unsigned char *prologue, int len, uint32_t resume)
{
    if (!out || !prologue || len < FLAT_JMP_BYTES || len > FLAT_PRO_MAX || (len & 1))
        return 0;
    memcpy(out, prologue, (size_t)len);
    flat_jmp_build(out + len, resume);
    return len + FLAT_JMP_BYTES;
}

int flat_body_install(flat_swap *w, unsigned char *body, int len, unsigned char *tramp, unsigned char *orig, uintptr_t ours)
{
    if (!w || !body || !tramp || !orig || !ours)
        return FLAT_ERR_ARG;
    if (w->installed)
        return FLAT_ERR_DOUBLE;
    if (!flat_body_tramp_build(tramp, body, len, (uint32_t)((uintptr_t)body + (unsigned)len)))
        return FLAT_ERR_ARG;
    memcpy(orig, body, (size_t)len);
    w->saved = (uintptr_t)tramp;
    w->ours = ours;
    flat_jmp_build(body, (uint32_t)ours);
    w->installed = 1;
    w->inert = 0;
    return FLAT_OK;
}

int flat_body_remove(flat_swap *w, unsigned char *body, const unsigned char *orig, int len, flat_state *st)
{
    if (!w || !body || !orig || !w->installed)
        return FLAT_NOT_INSTALLED;
    if (body[0] != 0x4e || body[1] != 0xf9 || flat_jmp_target(body) != (uint32_t)w->ours) {
        if (st)
            st->still_chained = 1;
        w->inert = 1;
        return FLAT_STILL_CHAINED;
    }
    memcpy(body, orig, (size_t)len);
    w->installed = 0;
    w->inert = 0;
    if (st)
        st->still_chained = 0;
    return FLAT_REMOVED;
}

int flat_dopus_gate(const flat_dopus_build *tab, int n, unsigned version, unsigned revision,
                    const uint32_t sums[FLAT_EL_COUNT], int *reason)
{
    int i, el, mask = 0, measured = 0;
    int why = FLAT_GATE_UNKNOWN;
    for (i = 0; tab && i < n; i++) {
        if (tab[i].version != version || tab[i].revision != revision)
            continue;
        why = FLAT_GATE_UNMEASURED;
        for (el = 0; el < FLAT_EL_COUNT; el++) {
            if (!tab[i].sum[el])
                continue;
            measured = 1;
            if (sums && sums[el] == tab[i].sum[el])
                mask |= 1 << el;
        }
        if (measured)
            why = mask ? FLAT_GATE_OK : FLAT_GATE_SUM;
        break;
    }
    if (reason)
        *reason = why;
    return mask;
}

int flat_dopus_decide(const flat_state *s, int element, int recessed, int pen_shine, int pen_back,
                      long rgb_shine, long rgb_back)
{
    (void)recessed;                         /* a recessed box swaps the two halves; the shadow half is the L either way */
    if (!s || element < 0 || element >= FLAT_EL_COUNT)
        return FLAT_DRAW_STOCK;
    if (!s->enabled || s->held)
        return FLAT_DRAW_STOCK;
    /* FLAT-INPUT-NOT-FLAT (2026-11-25): an input field is always ours under flat on, whatever the pens: the stock pens of a
     * themed Workbench (SHINE a9b1d6, BACKGROUND 1a1b26 on rig 7) left the DOpus 5.82 getstring field a stock ridge */
    if (pen_shine == pen_back || element == FLAT_EL_FIELDBOX)
        return FLAT_DRAW_SKIP;
    /* B10 (a): different pens, same colour is flat too; an unknown colour (-1) leaves the pen numbers to decide */
    if (rgb_shine >= 0 && rgb_back >= 0 && rgb_shine == rgb_back)
        return FLAT_DRAW_SKIP;
    return FLAT_DRAW_STOCK;
}

int flat_dopus_image_which(int type)
{
    return type == 6 ? FLAT_W_ICONIFY : type == 8 ? FLAT_W_LOCK : -1;
}

int flat_dopus_ring(int element, int recessed)
{
    if (element == FLAT_EL_FIELDBOX)
        return 0;
    return !(element == FLAT_EL_DRAWBOX && !recessed);
}

int flat_dopus_recessed(long d0)
{
    return (short)d0 != 0;
}

int flat_dopus_face_pen(long read, int pen_back)
{
    return read >= 0 ? (int)read : pen_back;
}

int flat_input_pen(const flat_state *s, int depth)
{
    if (!s || !s->pen_sel || depth < 3 || depth > 8 || s->pen_sel >= (1 << depth))
        return -1;
    return s->pen_sel;
}

/* A string gadget's StringInfo.Extension is valid when Gadget.Flags holds GFLG_STRINGEXTEND (0x0400) or Gadget.Activation holds
 * GACT_STRINGEXTEND (0x2000) (NDK intuition.h). 0x0800 is GACT_LONGINT, not an extension flag. */
int flat_string_has_extend(unsigned flags, unsigned activation)
{
    return (flags & 0x0400) != 0 || (activation & 0x2000) != 0;
}

int flat_input_text_pen(int dri_text_pen, int depth)
{
    return (depth >= 3 && depth <= 8 && dri_text_pen >= 0 && dri_text_pen < (1 << depth)) ? dri_text_pen : -1;
}

int flat_string_ext(unsigned gadget_type, unsigned flags, unsigned activation, int has_info, int has_ext, int strg_chain)
{
    unsigned t = gadget_type & 0x7;
    /* GTYP_STRGADGET, or a GTYP_CUSTOMGADGET (boopsi: DOpus dopusstrgclass) whose class chain holds strgclass; GACT_STRINGEXTEND */
    return (t == 4 || (t == 5 && strg_chain)) && flat_string_has_extend(flags, activation) && has_info && has_ext;
}

int flat_plain_string_fill(unsigned gadget_type, int has_info, int gx, int gy, int gw, int gh, int x0, int y0, int x1, int y1)
{
    return (gadget_type & 0x7) == 4 && has_info && gw > 0 && gh > 0 && x0 <= x1 && y0 <= y1
           && x0 >= gx && y0 >= gy && x1 < gx + gw && y1 < gy + gh;
}

int flat_string_render_write(unsigned long method, int has_info, unsigned flags, unsigned activation, int has_ext, int pen)
{
    return method == FLAT_GM_RENDER && has_info && flat_string_has_extend(flags, activation) && has_ext && pen >= 0;
}

static int near_by(int a, int b, int lim)
{
    return a - b <= lim && b - a <= lim;
}

int flat_string_frame(int fx, int fy, int fw, int fh, int gx, int gy, int gw, int gh)
{
    return gw > 0 && gh > 0 && near_by(fx, gx, 6) && near_by(fy, gy, 4) && near_by(fx + fw, gx + gw, 6) && near_by(fy + fh, gy + gh, 4);
}

int flat_frame_decide(const flat_state *s, unsigned long method, int pen_shine, int pen_back, int themed)
{
    if (!s || !s->enabled || s->held)
        return FLAT_DRAW_STOCK;
    if (method != 0x202UL && method != FLAT_IM_DRAWFRAME)
        return FLAT_DRAW_STOCK;
    return pen_shine == pen_back || themed ? FLAT_DRAW_SKIP : FLAT_DRAW_STOCK;
}

int flat_screen_themed(int listed, int private_on, int excluded)
{
    return !excluded && (listed || private_on);
}

int flat_dopus_status_line(int found, unsigned version, unsigned revision, int reason, int mask, int installed,
                           unsigned long calls, unsigned long flat, const uint32_t sums[FLAT_EL_COUNT], char *out, size_t cap)
{
    int n, k;
    if (cap < 96)
        return 0;
    if (!found)
        n = snprintf(out, cap, "dopus=absent");
    else if (!installed)
        n = snprintf(out, cap, "dopus=%u.%u inert=%s", version, revision,
                     reason == FLAT_GATE_UNKNOWN ? "unknown" : reason == FLAT_GATE_UNMEASURED ? "unmeasured" : "sum");
    else
        n = snprintf(out, cap, "dopus=%u.%u patched=%d calls=%lu flat=%lu", version, revision, mask, calls, flat);
    if (found && sums && n > 0 && (size_t)n < cap) {        /* the measured routine sums: how the table is filled */
        k = snprintf(out + n, cap - (size_t)n, " sums=%08lx,%08lx,%08lx,%08lx", (unsigned long)sums[0], (unsigned long)sums[1],
                     (unsigned long)sums[2], (unsigned long)sums[3]);
        n = k > 0 ? n + k : -1;
    }
    return n > 0 && (size_t)n < cap ? n : 0;
}

int flat_frame_status_line(int installed, unsigned long calls, unsigned long flat, unsigned long busy, unsigned long nostk,
                           char *out, size_t cap)
{
    int n;
    if (cap < 48)
        return 0;
    if (!installed)
        n = snprintf(out, cap, "frame=absent");
    else
        n = snprintf(out, cap, "frame=hooked calls=%lu flat=%lu busy=%lu nostk=%lu", calls, flat, busy, nostk);
    return n > 0 && (size_t)n < cap ? n : 0;
}

int flat_which_from_gtype(unsigned gadget_type)
{
    switch (gadget_type & 0xF0u) {
    case 0x40: return 0;        /* GTYP_WDEPTH */
    case 0x50: return 0;        /* GTYP_SDEPTH: the screen title bar's depth gadget (type 0xc055), FLAT-C7 */
    case 0x60: return 1;        /* GTYP_WZOOM */
    case 0x10: return 2;        /* GTYP_SIZING */
    case 0x80: return 3;        /* GTYP_CLOSE */
    default: return -1;
    }
}

int flat_gadget_which(unsigned gadget_type, const void *gadget_render, const void *select_render, const void *image)
{
    if (!(gadget_type & 0x8000u) || !image || (gadget_render != image && select_render != image))   /* GTYP_SYSGADGET */
        return -1;
    return flat_which_from_gtype(gadget_type);
}

int flat_arrow_border(unsigned gadget_type, unsigned activation, const void *gadget_render, const void *select_render, const void *image)
{
    if ((gadget_type & 0x8000u) || (gadget_type & 7u) != 5u || !image || (gadget_render != image && select_render != image))   /* GTYP_CUSTOMGADGET only */
        return 0;
    return (activation & 0x10u) ? 1 : (activation & 0x80u) ? 2 : 0;     /* GACT_RIGHTBORDER, GACT_BOTTOMBORDER (NDK intuition.h) */
}

int flat_arrow_which(int border, int has_other, int other_greater)
{
    if (!has_other || (border != 1 && border != 2))
        return -1;
    if (border == 1)
        return other_greater ? FLAT_W_UP : FLAT_W_DOWN;
    return other_greater ? FLAT_W_LEFT : FLAT_W_RIGHT;
}

int flat_zoom_hijacked(unsigned gadget_type, const void *gadget_render, const void *select_render, const void *image, int top, int height, int border_top, int has_sys_zoom, int has_sys_depth)
{
    return !(gadget_type & 0x8000u) && image && (gadget_render == image || select_render == image) && top >= 0 && top + height <= border_top && !has_sys_zoom && has_sys_depth;
}

static int img_put(flat_img_rec *t, int n, const void *obj, unsigned long which, unsigned long size);

int flat_img_record(flat_img_rec *t, int n, const void *obj, unsigned long which, unsigned long size)
{
    if (!obj || (which != 0x01u && which != FLAT_W_CHECKIMAGE && which != FLAT_W_MXIMAGE && which != FLAT_W_PROPKNOB && (which < 0x0Au || which > 0x0Du)))   /* ZOOMIMAGE, CHECKIMAGE (sysiclass answers no OM_GET: S74-CHECKBOX-GROUND), a prop knob frame or an arrow */
        return 0;
    return img_put(t, n, obj, which, size);
}

int flat_img_record_pal(flat_img_rec *t, int n, const void *obj, unsigned long which, unsigned long size)
{
    static const unsigned char ext[] = { FLAT_W_DEPTH, FLAT_W_SIZE, FLAT_W_CLOSE, 0x05, FLAT_W_MENUCHECK, FLAT_W_AMIGAKEY };
    unsigned i;
    for (i = 0; obj && i < sizeof ext; i++)
        if (which == ext[i])
            return img_put(t, n, obj, which, size);
    return flat_img_record(t, n, obj, which, size);
}

/* PALETTE-AMIGAKEY-FLAT: Palette's menu sample draws its Amiga-key image with the sample's own DrawInfo, whose pens are the
 * edited palette (rig 12: a 00ffff box around a 0000ff key). Flat: the key in the accent pen on the paper, no box colour of its own. */
int flat_pal_glyph_pens(const flat_state *st, unsigned long which, int *frame, int *text)
{
    if (!st || which != FLAT_W_AMIGAKEY)
        return 0;
    *frame = st->pen_back;
    *text = st->pen_line;
    return 1;
}

static int img_put(flat_img_rec *t, int n, const void *obj, unsigned long which, unsigned long size)
{
    int i, free_i = -1;
    for (i = 0; i < n; i++) {
        if (t[i].obj == obj) { free_i = i; break; }
        if (!t[i].obj && free_i < 0)
            free_i = i;
    }
    if (free_i < 0)
        return 0;
    t[free_i].obj = obj;
    t[free_i].which = (unsigned char)which;
    t[free_i].size = (unsigned char)size;
    return 1;
}

void flat_img_forget(flat_img_rec *t, int n, const void *obj)
{
    int i;
    for (i = 0; obj && i < n; i++)
        if (t[i].obj == obj)
            t[i].obj = 0;
}

int flat_img_which(const flat_img_rec *t, int n, const void *obj, unsigned long *size)
{
    int i;
    for (i = 0; obj && i < n; i++)
        if (t[i].obj == obj) {
            if (size)
                *size = t[i].size;
            return t[i].which;
        }
    return -1;
}

unsigned long flat_which_alias(unsigned long which)
{
    return which == 0x05 ? 0x00 : which;    /* SYSIA_Which SDEPTHIMAGE draws the depth glyph */
}

/* ---- FLAT-C4: kill switches (see flat_core.h) ---- */
static int ci_prefix(const char *name, const char *pre)
{
    for (; *pre; name++, pre++) {
        char c = *name;
        if (!c)
            return 0;
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        if (c != *pre)
            return 0;
    }
    return 1;
}

int flat_other_task(const char *name)
{
    if (!name)
        return FLAT_HELD_NONE;
    if (ci_prefix(name, "visualprefs"))
        return FLAT_HELD_VISUALPREFS;
    if (ci_prefix(name, "birdie"))
        return FLAT_HELD_BIRDIE;
    return FLAT_HELD_NONE;
}

int flat_other_hook(unsigned long entry, unsigned long lo, unsigned long hi)
{
    return rom_addr_outside(entry, lo, hi) ? FLAT_HELD_HOOK : FLAT_HELD_NONE;
}

int flat_marker_parse(const char *buf, unsigned len)
{
    unsigned hl = (unsigned)strlen(FLAT_MARKER_HEAD);
    int n = 1;
    if (buf && len > hl && memcmp(buf, FLAT_MARKER_HEAD, hl) == 0 && buf[hl] >= '1' && buf[hl] <= '9')
        n = buf[hl] - '0';
    return n > FLAT_MARKER_STRIKES ? FLAT_MARKER_STRIKES : n;
}

unsigned flat_marker_format(int count, char *out)
{
    unsigned hl = (unsigned)strlen(FLAT_MARKER_HEAD);
    if (count < 1)
        count = 1;
    if (count > FLAT_MARKER_STRIKES)
        count = FLAT_MARKER_STRIKES;
    memcpy(out, FLAT_MARKER_HEAD, hl);
    out[hl] = (char)('0' + count);
    out[hl + 1] = '\n';
    out[hl + 2] = 0;
    return hl + 2;
}

int flat_start_decide(int marker, int lmb, int rmb, int other)
{
    if (marker >= FLAT_MARKER_STRIKES)
        return FLAT_HELD_MARKER;
    if (lmb && rmb)
        return FLAT_HELD_GESTURE;
    return other;
}

int flat_install_due(int held, int installed, int last_rc)
{
    return !held && !installed && last_rc == FLAT_ERR_NOCLASS;
}

int flat_dopus_rescan_due(int held, int dfound, int d4_on)
{
    return !held && !dfound && !d4_on;
}

unsigned flat_marker_remaining(unsigned long written, unsigned long now)
{
    unsigned long age = (now - written) & 0xFFFFFFFFul;
    if (age >= FLAT_MARKER_SECS)
        return 0;
    return (unsigned)(FLAT_MARKER_SECS - age);
}

const char *flat_held_name(unsigned reason)
{
    switch (reason) {
    case FLAT_HELD_MARKER: return "marker";
    case FLAT_HELD_GESTURE: return "gesture";
    case FLAT_HELD_VISUALPREFS: return "VisualPrefs";
    case FLAT_HELD_BIRDIE: return "Birdie";
    case FLAT_HELD_HOOK: return "hook";
    default: return "";
    }
}

int flat_status_text(const flat_state *s, int found, char *out, size_t cap)
{
    const char *w = flat_status_word(s, found), *by = "";
    int n;
    if (cap < 40)
        return 0;
    if (found && s && s->held) {
        switch (s->held) {
        case FLAT_HELD_MARKER: by = " by crash marker"; break;
        case FLAT_HELD_GESTURE: by = " by both mouse buttons"; break;
        case FLAT_HELD_VISUALPREFS: by = " by VisualPrefs"; break;
        case FLAT_HELD_BIRDIE: by = " by Birdie"; break;
        default: by = " by another hook on the gadget class"; break;
        }
    }
    n = snprintf(out, cap, "%s%s", w, by);
    return n > 0 && (size_t)n < cap ? n : 0;
}

const void *flat_tx_surface(const void *layer, const void *bitmap)
{
    return layer ? layer : bitmap;
}

void flat_tx_frame(flat_tx *t, const void *surf, const void *task, int pressed, int fill, int x0, int y0, int x1, int y1)
{
    if (t->armed && t->surf == surf)
        t->armed = 0;
    if (pressed && fill) {
        t->surf = surf; t->task = task;
        t->x0 = x0; t->y0 = y0; t->x1 = x1; t->y1 = y1;
        t->armed = 1;
    }
}

int flat_tx_arm(int pressed, int fill, int role)
{
    (void)pressed;
    return fill && role != FLAT_ROLE_PLAIN;                   /* OWNER-2026-11-08 FLAT-SECONDARY-LABEL: every filled push button (primary accent, secondary pen_button, pressed) draws its label in pen_ptext, the background colour; pressed no longer matters */
}

int flat_tx_text(flat_tx *t, const void *surf, const void *task, int cx, int cy)
{
    if (!t->armed || t->surf != surf || t->task != task)
        return 0;
    if (cx < t->x0 || cx > t->x1 || cy < t->y0 || cy > t->y1) {
        t->armed = 0;
        return 0;
    }
    return 1;
}

int flat_tx_pen(const flat_state *s, flat_tx *t, const void *surf, const void *task, int cx, int cy)
{
    if (!s->enabled || s->held || !flat_tx_text(t, surf, task, cx, cy))
        return -1;
    return s->pen_ptext;
}

void flat_gh_frame(flat_gh *g, const void *surf, const void *task, int pressed, int fill, int x0, int y0, int x1, int y1)
{
    int i, slot = -1;
    for (i = 0; i < FLAT_GH_N; i++) {
        flat_gbox *b = &g->box[i];
        if (b->surf == surf && b->task == task && b->x0 == x0 && b->y0 == y0 && b->x1 == x1 && b->y1 == y1) {
            slot = i;
            break;
        }
    }
    if (pressed || !fill) {
        if (slot >= 0)
            g->box[slot].surf = 0;
        return;
    }
    if (slot < 0) {
        slot = g->next;
        g->next = (g->next + 1) % FLAT_GH_N;
    }
    g->box[slot].surf = surf; g->box[slot].task = task;
    g->box[slot].x0 = x0; g->box[slot].y0 = y0; g->box[slot].x1 = x1; g->box[slot].y1 = y1;
    g->box[slot].str = 0; g->box[slot].count = 0;
}

void flat_gh_text(flat_gh *g, const void *surf, const void *task, int cx, int cy, const char *str, int count)
{
    int i;
    for (i = 0; i < FLAT_GH_N; i++) {
        flat_gbox *b = &g->box[i];
        if (b->surf && b->surf == surf && b->task == task && cx >= b->x0 && cx <= b->x1 && cy >= b->y0 && cy <= b->y1) {
            b->str = str; b->count = count; b->lx = cx; b->ly = cy;
            return;
        }
    }
}

int flat_checker_fill(int ptsz, unsigned p0, unsigned p1)
{
    p0 &= 0xFFFF; p1 &= 0xFFFF;
    return ptsz == 1 && (p0 == 0xAAAA || p0 == 0x5555) && (p0 ^ p1) == 0xFFFF;
}

int flat_ghost_custom(int ptsz, int custom_disabled, int gx, int gy, int gw, int gh, int x0, int y0, int x1, int y1)
{
    if (!ptsz || !custom_disabled || gw <= 0 || gh <= 0)
        return 0;
    /* rig 12: the 3.1 ghost over G17 starts 1 row above the gadget box (y146 for TopEdge 147), so each edge may sit 2 px either side */
    return x0 >= gx - 2 && x0 <= gx + 2 && y0 >= gy - 2 && y0 <= gy + 2 && x1 <= gx + gw + 1 && x1 >= gx + gw - 3 &&
           y1 <= gy + gh + 1 && y1 >= gy + gh - 3;
}

int flat_dim_pen(const flat_state *s, int depth)
{
    if (depth >= 3 && depth <= 8 && s->pen_dim && s->pen_dim < (1 << depth))
        return s->pen_dim;
    return flat_button_pen(s, depth);
}

/* pen_dimtext (DK_MUTED) is usable: set, 8+ colours, and a pen of the depth. Shared by the dim text and the scroller knob. */
static int flat_dimtext_ok(const flat_state *s, int depth)
{
    return depth >= 3 && depth <= 8 && s->pen_dimtext && s->pen_dimtext < (1 << depth);
}

int flat_dimtext_pen(const flat_state *s, int depth)
{
    if (flat_dimtext_ok(s, depth))
        return s->pen_dimtext;
    return s->pen_text;
}

int flat_dimlabel_pen(const flat_state *s, int depth, unsigned long fill, unsigned long muted)
{
    int pen = flat_dimtext_pen(s, depth);
    if (pen != s->pen_text && gt_contrast((uc_u32)muted, (uc_u32)fill) < GT_FLOOR_MUTED)
        return s->pen_text;
    return pen;
}

unsigned long flat_knob_colour(unsigned long surface, unsigned long muted)
{
    return (unsigned long)gt_scale((uc_u32)surface, 100 - FLAT_KNOB_PCT) + (unsigned long)gt_scale((uc_u32)muted, FLAT_KNOB_PCT);
}

int flat_knob_pen(const flat_state *s, int depth)
{
    if (depth >= 4 && depth <= 8 && s->pen_knob && s->pen_knob < (1 << depth))
        return s->pen_knob;
    return flat_dimtext_ok(s, depth) ? s->pen_dimtext : flat_button_pen(s, depth);   /* KNOB-MUTED: the theme muted text pen (DK_MUTED), flat_button_pen under 8 colours */
}

int flat_gm_pen(const flat_state *s, int depth, int rom, int window, int ptsz, unsigned pat0, unsigned pat1, int bg)
{
    if (!s->enabled || s->held || !rom || window || ptsz != 1 || (pat0 & 0xFFFFu) != FLAT_GM_PAT0 || (pat1 & 0xFFFFu) != FLAT_GM_PAT1)
        return -1;
    if (!flat_dimtext_ok(s, depth) || bg < 0 || bg >= (1 << depth) || s->pen_dimtext == bg)
        return -1;
    return s->pen_dimtext;
}

int flat_menu_fill_pen(int menu, int fg, int back, int x0, int y0, int x1, int y1, int lw, int lh)
{
    if (menu < 0 || fg == menu || x1 < x0 || y1 < y0)
        return -1;
    if (fg == back)
        return menu;
    if (x1 - x0 < 2 && (x0 <= 0 || x1 >= lw - 1) && 2 * (y1 - y0 + 1) >= lh)
        return menu;                     /* left or right outline */
    if (y1 - y0 < 2 && (y0 <= 0 || y1 >= lh - 1) && 2 * (x1 - x0 + 1) >= lw)
        return menu;                     /* top or bottom outline */
    return -1;
}

static int gm_pen_at(uint8_t *const *planes, int depth, int bpr, int x, int y)
{
    int p, pen = 0;
    unsigned off = (unsigned)y * (unsigned)bpr + (unsigned)(x >> 3), bit = 0x80u >> (x & 7);
    for (p = 0; p < depth; p++)
        if (planes[p][off] & bit)
            pen |= 1 << p;
    return pen;
}

long flat_gm_recolour(uint8_t *const *planes, int depth, int bpr, int width, int rows, int x0, int y0, int x1, int y1, int bg, int dim)
{
    int x, y, p;
    long total, nbg = 0, done = 0;
    if (!planes || depth < 1 || depth > 8 || bpr <= 0 || width <= 0 || width > bpr * 8 || rows <= 0)
        return -1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= width) x1 = width - 1;     /* bpr is the row modulo: interleaved bitmaps span every plane */
    if (y1 >= rows) y1 = rows - 1;
    if (x1 < x0 || y1 < y0)
        return -1;
    total = (long)(x1 - x0 + 1) * (long)(y1 - y0 + 1);
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++)
            if (gm_pen_at(planes, depth, bpr, x, y) == bg)
                nbg++;
    if (nbg * 2 < total)                 /* not a menu fill under the rect: refuse, the caller runs the stock call */
        return -1;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++) {
            unsigned off = (unsigned)y * (unsigned)bpr + (unsigned)(x >> 3);
            uint8_t bit = (uint8_t)(0x80u >> (x & 7));
            if (gm_pen_at(planes, depth, bpr, x, y) == bg)
                continue;
            for (p = 0; p < depth; p++) {
                if (dim & (1 << p))
                    planes[p][off] |= bit;
                else
                    planes[p][off] &= (uint8_t)~bit;
            }
            done++;
        }
    return done;
}

const flat_gbox *flat_gh_match(const flat_state *s, const flat_gh *g, const void *surf, const void *task, int ptsz, int x0, int y0, int x1, int y1)
{
    int i;
    if (!s->enabled || s->held || !ptsz || x1 < x0 || y1 < y0)
        return 0;
    for (i = 0; i < FLAT_GH_N; i++) {
        const flat_gbox *b = &g->box[i];
        if (b->surf && b->surf == surf && b->task == task && x0 >= b->x0 && y0 >= b->y0 && x1 <= b->x1 && y1 <= b->y1)
            return b;
    }
    return 0;
}

/* PREFS-NO-OUTLINES: one gadget box as flat_string_frame sees it */
static int gad_borders(int fx, int fy, int fw, int fh, const flat_gadbox *g)
{
    return flat_string_frame(fx, fy, fw, fh, g->x, g->y, g->w, g->h);
}

void flat_fc_add(flat_fc *a, int fx, int fy, int fw, int fh, const flat_gadbox *g)
{
    int other = g->kind == FLAT_GK_OTHER || g->kind == FLAT_GK_CUSTOM;
    if (g->w <= 0 || g->h <= 0)
        return;
    if (g->kind == FLAT_GK_STRING && gad_borders(fx, fy, fw, fh, g))
        a->string = 1;
    else if (g->kind == FLAT_GK_PROP && gad_borders(fx, fy, fw, fh, g))
        a->track = 1;
    else if (other && gad_borders(fx, fy, fw, fh, g)) {
        a->others++;
        a->custom += g->kind == FLAT_GK_CUSTOM;
    }
    else if (g->kind == FLAT_GK_DISPLAY && gad_borders(fx, fy, fw, fh, g)) {
        a->display++;
        return;                                 /* the display gadget's own bevel: its box is not a held gadget */
    }
    else if (other && fx >= g->x && fy >= g->y && fx + fw <= g->x + g->w && fy + fh <= g->y + g->h && (fw < g->w || fh < g->h))
        a->inside = 1;
    if (g->x >= fx && g->y >= fy && g->x + g->w <= fx + fw && g->y + g->h <= fy + fh)
        a->holds = 1;
}

int flat_track_frame(int cls)
{
    /* C8-SCROLL-TRANSPARENT: no ground box behind any prop; its track fills take pen_back (flat_scroller_pen), so the window ground shows */
    return cls == FLAT_FC_TRACK;
}

int flat_fc_class(const flat_fc *a)
{
    if (a->string)
        return FLAT_FC_STRING;
    if (a->track)
        return FLAT_FC_TRACK;
    if (a->inside && !(a->others == 1 && !a->custom && !a->display))
        return FLAT_FC_CELL;                    /* LV-PAPER: a 3.2 listview frame sits inside its outer gadget yet borders its one list gadget: BORDERED (the paper) */
    if (a->display && !a->others && !a->holds)
        return FLAT_FC_DISPLAY;                 /* S74-TEXT-BOX: the bevel of a read-only text / number box: the input ground */
    if (a->others + a->display == 1)
        return a->custom ? FLAT_FC_SELFDRAWN : FLAT_FC_BORDERED;
    return a->holds ? FLAT_FC_GROUP : FLAT_FC_DISPLAY;
}

int flat_display_gadget(unsigned flags, unsigned activation)
{
    return (flags & 0x0003U) == 0x0003U && (activation & 0x010FU) == 0;   /* GADGHNONE; no RELVERIFY 1, IMMEDIATE 2, ENDGADGET 4, FOLLOWMOUSE 8, TOGGLESELECT 0x100 */
}

int flat_check_image(unsigned long which)
{
    return which == FLAT_W_CHECKIMAGE;
}

int flat_mx_image(unsigned long which)
{
    return which == FLAT_W_MXIMAGE;
}

int flat_check_look(const flat_state *s, int depth, int themed, int *fill, int *edge)
{
    int p = flat_input_pen(s, depth);
    if (p >= 0) {
        *fill = p;
        *edge = -1;
        return FLAT_CHECK_GROUND;
    }
    if (!s || !themed || depth < 1 || depth > 8 || !s->pen_outline || s->pen_outline == s->pen_back || s->pen_outline >= (1 << depth)
        || s->pen_back >= (1 << depth))
        return FLAT_CHECK_STOCK;
    *fill = s->pen_back;
    *edge = s->pen_outline;
    return FLAT_CHECK_OUTLINE;
}

int flat_check_width(int w, int h, int side)
{
    int sq = h * (side < 1 ? 1 : side);
    return sq < w ? sq : w;
}

int flat_check_ticked(unsigned long ids)
{
    return ids == 1 || ids == 6 || ids == 8;    /* IDS_SELECTED, IDS_INACTIVESELECTED, IDS_SELECTEDDISABLED */
}

int flat_frame_class(int fx, int fy, int fw, int fh, const flat_gadbox *g, int n)
{
    flat_fc a;
    int i;
    memset(&a, 0, sizeof a);
    for (i = 0; i < n; i++)
        flat_fc_add(&a, fx, fy, fw, fh, &g[i]);
    return flat_fc_class(&a);
}

int flat_noline_pen(const flat_state *s, int cls, int depth, int centre_pen)
{
    if (!s)
        return -1;
    if (cls == FLAT_FC_TRACK || cls == FLAT_FC_DISPLAY || cls == FLAT_FC_BORDERED)   /* C8-LOOK: the listview box is a ground box too */
        return flat_input_pen(s, depth);
    if (cls == FLAT_FC_CELL)
        return s->pen_line && centre_pen == s->pen_line ? s->pen_line : flat_button_pen(s, depth);   /* FLAT-GREEN-FACES: the held pen, never the bare role number pen_button */
    return -1;
}

void flat_gr_drop(flat_gr *g, const void *surf, int x0, int y0, int x1, int y1)
{
    int i;
    for (i = 0; i < FLAT_GR_N; i++) {
        flat_grbox *b = &g->box[i];
        if (b->surf && b->surf == surf && x0 <= b->x1 && x1 >= b->x0 && y0 <= b->y1 && y1 >= b->y0)
            b->surf = 0;
    }
}

void flat_gr_add(flat_gr *g, const void *surf, int side, int x0, int y0, int x1, int y1, int pen)
{
    flat_grbox *b = &g->box[g->next];
    int in[4];
    g->next = (g->next + 1) % FLAT_GR_N;
    b->surf = surf;
    b->x0 = x0; b->y0 = y0; b->x1 = x1; b->y1 = y1; b->pen = pen;
    flat_inset(side, x0, y0, x1, y1, in);
    b->ix0 = in[0]; b->iy0 = in[1]; b->ix1 = in[2]; b->iy1 = in[3];
}

const flat_grbox *flat_gr_match(const flat_state *s, const flat_gr *g, const void *surf, int x0, int y0, int x1, int y1)
{
    int i;
    if (!s->enabled || s->held || x1 < x0 || y1 < y0)
        return 0;
    for (i = 0; i < FLAT_GR_N; i++) {
        const flat_grbox *b = &g->box[i];
        if (b->surf && b->surf == surf && x0 >= b->x0 && y0 >= b->y0 && x1 <= b->x1 && y1 <= b->y1)
            return b;
    }
    return 0;
}

int flat_gr_clip(const flat_grbox *b, int rad, int x0, int y0, int x1, int y1, int k, int out[4])
{
    int ty1 = b->iy0 + rad - 1, by0 = b->iy1 - rad + 1;
    int ya, yb, xa = x0, xb = x1;
    if (by0 <= ty1)                                                                     /* a box shorter than two radii: no middle band */
        by0 = ty1 + 1;
    if (k == 0) { ya = b->iy0; yb = ty1; }                                              /* top corner rows */
    else if (k == 1) { ya = ty1 + 1; yb = by0 - 1; }                                    /* middle rows */
    else { ya = by0; yb = b->iy1; }                                                     /* bottom corner rows */
    if (ya < y0) ya = y0;
    if (yb > y1) yb = y1;
    if (ya > yb)
        return 0;
    if (xa < b->ix0) xa = b->ix0;                                                       /* FLAT-SPACING: never past the inset box */
    if (xb > b->ix1) xb = b->ix1;
    if (k != 1) {
        if (xa < b->ix0 + rad) xa = b->ix0 + rad;
        if (xb > b->ix1 - rad) xb = b->ix1 - rad;
    }
    if (xa > xb)
        return 0;
    out[0] = xa; out[1] = ya; out[2] = xb; out[3] = yb;
    return 1;
}

int flat_frame_fill(int answered, int edges_only, int push)
{
    return answered ? (!edges_only || push) : push;
}

int flat_push_button(int has_text, int lx, int ly, int w, int h, int activation)
{
    if (activation & 0x0002)                     /* GACT_IMMEDIATE: a scroller arrow (act 0003), not a push button */
        return 0;
    return !has_text || (lx >= 0 && ly >= 0 && lx < w && ly < h);
}

int flat_button_role_add(int seen, const flat_box *self, const flat_box *o)
{
    int k = 0;
    if (!self || !o || (o->x == self->x && o->y == self->y && o->w == self->w && o->h == self->h))
        return seen;
    if (o->y < self->y + self->h && self->y < o->y + o->h)        /* same row */
        k = o->x > self->x ? 2 : 1;                                /* 2: a button further right (not rightmost), 1: one to the left */
    return k > seen ? k : seen;
}

int flat_button_role_of(int seen)
{
    return seen == 1 ? FLAT_ROLE_SECONDARY : FLAT_ROLE_PRIMARY;
}

int flat_button_role(const flat_box *self, const flat_box *sib, int n)
{
    int i, seen = 0;
    for (i = 0; self && sib && i < n; i++)
        seen = flat_button_role_add(seen, self, &sib[i]);
    return flat_button_role_of(seen);
}

int flat_button_pen(const flat_state *s, int depth)
{
    if (depth >= 1 && depth < 3 && s->pen_line)
        return s->pen_line;
    if (!s->pen_sel || depth < 3 || depth > 8 || s->pen_sel >= (1 << depth))
        return s->pen_back;                                  /* S33-PREFS-SKIN-FAIL: only the held pen, never the bare role number pen_button */
    return s->pen_sel;
}

void flat_frame_state(flat_state *st, const flat_state *look, const flat_state *scr, int side, int depth)
{
    *st = *look;
    st->side = (uint8_t)(side < 1 ? 1 : side > 255 ? 255 : side);
    st->pen_dim = scr->pen_dim;
    st->pen_knob = scr->pen_knob;
    st->pen_inbar = scr->pen_inbar;
    st->pen_sel = scr->pen_sel;
    st->pen_button = (uint8_t)flat_button_pen(st, depth);    /* FLAT-GREEN-FACES: the face is the held pen; the role number is a pen nobody may own */
}

void flat_frame_size(int draw_frame, int dim_w, int dim_h, int img_w, int img_h, int *w, int *h)
{
    *w = draw_frame && dim_w ? dim_w : img_w;
    *h = draw_frame && dim_h ? dim_h : img_h;
}

int flat_button_gadget(const void *gadget_render, const void *select_render, const void *image, int plain_button)
{
    return image && gadget_render == image && (select_render == image || (!select_render && plain_button));
}

int flat_cycle_frame(unsigned gadget_type, unsigned activation, int gx, int gy, int gw, int gh, int fx, int fy, int fw, int fh)
{
    if ((gadget_type & 0x8000u) || (gadget_type & 0x0007u) != 0x0001u || (activation & 0x0002u))   /* GTYP_BOOLGADGET, no GACT_IMMEDIATE */
        return 0;
    return fw > 0 && fh > 0 && gx == fx && gy == fy && gw == fw && gh == fh;
}

int flat_cycle_of(int button_image, int push, int box_match)
{
    return box_match && !(button_image && push);
}

int flat_cycle_border_pen(int in_cycle, int role, int front, int edge_pen)
{
    if (!in_cycle || (role != 1 && role != 2))
        return front;
    return role == 2 ? -1 : edge_pen;
}

int flat_secondary_face(const flat_state *st)
{
    int face;
    if (!st)
        return -1;
    face = st->pen_button ? st->pen_button : st->pen_back;
    return face != st->pen_back && face != st->pen_ptext ? face : st->pen_line;
}

int flat_gr_row_face(const flat_state *st, int pen)
{
    return st && st->pen_line && pen == st->pen_line ? flat_secondary_face(st) : -1;
}

int flat_cycle_pen(const flat_state *st)
{
    return flat_secondary_face(st);
}

int flat_border_button(unsigned gadget_type, unsigned flags, const void *gadget_render, const void *select_render, int has_text, int w, int h)
{
    if ((gadget_type & 0x8000u) || (gadget_type & 0x0007u) != 0x0005u)     /* GTYP_SYSGADGET / not GTYP_CUSTOMGADGET */
        return 0;
    if ((flags & 0x0003u) != 0x0002u || (flags & 0x007cu))                  /* GADGHIMAGE only; GADGIMAGE, GRELBOTTOM/RIGHT/WIDTH/HEIGHT clear */
        return 0;
    return gadget_render && select_render && gadget_render != select_render && !has_text && w >= 3 && h >= 3;
}

int flat_box_exact(const flat_box *b, int x0, int y0, int x1, int y1)
{
    return b && x0 == b->x && y0 == b->y && x1 == b->x + b->w - 1 && y1 == b->y + b->h - 1;
}

int flat_dopus_push_gadget(unsigned gadget_type, unsigned activation)
{
    return (gadget_type & 7u) == 5u && (activation & 0x0001u) && !(activation & 0x0102u);   /* RELVERIFY; not TOGGLESELECT, not IMMEDIATE */
}

int flat_dopus_fill_match(int bx, int by, int bw, int bh, int x0, int y0, int x1, int y1)
{
    int l = x0 - bx, t = y0 - by, r = bx + bw - 1 - x1, b = by + bh - 1 - y1;
    return l >= 0 && l <= 2 && t >= 0 && t <= 2 && r >= 0 && r <= 2 && b >= 0 && b <= 2;
}

static void flat_dpend_clear(flat_dpend_tab *t, flat_dpend *e)
{
    e->owner = NULL;
    t->n--;
}

void flat_dpend_put(flat_dpend_tab *t, const void *owner, const void *surf, int x, int y, int w, int h, int val)
{
    flat_dpend *e = NULL;
    int i;
    for (i = 0; i < FLAT_DPEND_N; i++)
        if (t->e[i].owner == owner) {
            e = &t->e[i];
            break;
        }
    for (i = 0; !e && i < FLAT_DPEND_N; i++)
        if (!t->e[i].owner)
            e = &t->e[i];
    if (!e) {                                                               /* full: replace the oldest (wrap-safe), the put never refuses */
        e = &t->e[0];
        for (i = 1; i < FLAT_DPEND_N; i++)
            if ((int)(t->e[i].age - e->age) < 0)
                e = &t->e[i];
    }
    if (!e->owner)
        t->n++;
    e->owner = owner; e->surf = surf;
    e->x = x; e->y = y; e->w = w; e->h = h; e->val = val;
    e->age = ++t->clock;
}

int flat_dpend_take(flat_dpend_tab *t, const void *owner, const void *surf, int x0, int y0, int x1, int y1, flat_dpend *out)
{
    int i;
    for (i = 0; i < FLAT_DPEND_N; i++) {
        flat_dpend *e = &t->e[i];
        if (e->owner == owner && owner && e->surf == surf && flat_dopus_fill_match(e->x, e->y, e->w, e->h, x0, y0, x1, y1)) {
            *out = *e;
            flat_dpend_clear(t, e);
            return 1;
        }
    }
    return 0;
}

void flat_dpend_drop(flat_dpend_tab *t, const void *owner)
{
    int i;
    for (i = 0; owner && i < FLAT_DPEND_N; i++)
        if (t->e[i].owner == owner)
            flat_dpend_clear(t, &t->e[i]);
}

int flat_border_button_ids(unsigned flags)
{
    return (flags & 0x0080u) ? 1 : 0;                                       /* GFLG_SELECTED: IDS_SELECTED */
}

/* pen_outline when it is a pen of the depth (non-zero, below 1 << depth), else 0. */
static int flat_outline_of_depth(const flat_state *s, int depth)
{
    if (s->pen_outline && depth >= 1 && depth <= 8 && s->pen_outline < (1 << depth))
        return s->pen_outline;
    return 0;
}

int flat_knob_state_pen(const flat_state *s, int depth, int active)
{
    (void)active;   /* S86-ACTIVE-SCROLL-GREY: active and inactive windows share the inactive grey */
    return flat_inactive_pen(s, depth) >= 0 ? flat_inactive_pen(s, depth) : flat_knob_pen(s, depth);
}

int flat_scroller_knob(int cx, int cy, int cw, int ch, int horiz, int vert, unsigned hpot, unsigned vpot, unsigned hbody, unsigned vbody,
                      int *kx_out, int *ky_out, int *kw_out, int *kh_out)
{
    int kx = cx, ky = cy, kw = cw, kh = ch;
    if (cw < 1 || ch < 1)
        return 0;
    if (horiz) {
        kw = (int)(((unsigned long)hbody * (unsigned long)cw) / 0xFFFFUL);
        if (kw < 1) kw = 1;
        kx = cx + (int)(((unsigned long)hpot * (unsigned long)(cw - kw)) / 0xFFFFUL);
    }
    if (vert) {
        kh = (int)(((unsigned long)vbody * (unsigned long)ch) / 0xFFFFUL);
        if (kh < 1) kh = 1;
        ky = cy + (int)(((unsigned long)vpot * (unsigned long)(ch - kh)) / 0xFFFFUL);
    }
    *kx_out = kx; *ky_out = ky; *kw_out = kw; *kh_out = kh;
    return 1;
}

int flat_scroller_knob_img(int cx, int cy, int cw, int ch, int img_ok, int ile, int ite, int iw, int ih, int horiz, int vert,
                           unsigned hpot, unsigned vpot, unsigned hbody, unsigned vbody, int *kx, int *ky, int *kw, int *kh)
{
    if (cw < 1 || ch < 1)
        return 0;
    if (img_ok && iw >= 1 && ih >= 1 && ile >= 0 && ite >= 0 && ile + iw <= cw && ite + ih <= ch) {
        *kx = cx + ile; *ky = cy + ite; *kw = iw; *kh = ih;
        return 1;
    }
    return flat_scroller_knob(cx, cy, cw, ch, horiz, vert, hpot, vpot, hbody, vbody, kx, ky, kw, kh);
}

int flat_scroller_pen(const flat_state *s, int depth, int active, int cx, int cy, int cw, int ch, int horiz, int vert,
                      unsigned hpot, unsigned vpot, unsigned hbody, unsigned vbody, int x0, int y0, int x1, int y1)
{
    int kx = cx, ky = cy, kw = cw, kh = ch;
    if (cw >= 1 && ch >= 1)
        flat_scroller_knob(cx, cy, cw, ch, horiz, vert, hpot, vpot, hbody, vbody, &kx, &ky, &kw, &kh);
    return flat_scroller_pen_box(s, depth, active, cx, cy, cw, ch, kx, ky, kw, kh, x0, y0, x1, y1);
}

int flat_scroller_pen_box(const flat_state *s, int depth, int active, int cx, int cy, int cw, int ch, int kx, int ky, int kw, int kh,
                          int x0, int y0, int x1, int y1)
{
    if (!s->enabled || s->held || cw < 1 || ch < 1 || x0 < cx || y0 < cy || x1 >= cx + cw || y1 >= cy + ch || x1 < x0 || y1 < y0)
        return -1;
    if (x0 >= kx && x1 < kx + kw && y0 >= ky && y1 < ky + kh)
        return flat_knob_state_pen(s, depth, active);
    return s->pen_back;
}

int flat_prop_slider(unsigned activation, unsigned propflags, int kw, int kh, int side, int arrows)
{
    int sd = side > 1 ? side : 1, horiz = (propflags & 0x0002u) != 0, vert = (propflags & 0x0004u) != 0;
    if (arrows || (activation & 0x00F0u) || horiz == vert || kw < 1 || kh < 1)
        return 0;
    if (horiz)
        return kw / sd <= kh ? 1 : 0;
    return kh <= kw / sd ? 2 : 0;
}

int flat_prop_arrow(int dir, int px, int py, int pw, int ph, unsigned gadget_type, unsigned activation, int gx, int gy, int gw, int gh)
{
    int a0, alen, c0, clen, g0, glen, h0, hlen;
    if ((gadget_type & 0x8000u) || (gadget_type & 0x0007u) != 0x0001u || !(activation & 0x0002u) || gw < 1 || gh < 1)
        return 0;                                   /* GTYP_BOOLGADGET with GACT_IMMEDIATE only (not a system gadget) */
    if (dir == 1) { a0 = px; alen = pw; c0 = py; clen = ph; g0 = gx; glen = gw; h0 = gy; hlen = gh; }
    else if (dir == 2) { a0 = py; alen = ph; c0 = px; clen = pw; g0 = gy; glen = gh; h0 = gx; hlen = gw; }
    else return 0;
    if (glen >= alen || h0 >= c0 + clen || h0 + hlen <= c0)
        return 0;                                   /* longer than the track, or beside it on the cross axis */
    return (g0 >= a0 + alen && g0 <= a0 + alen + 6) || (g0 + glen <= a0 && g0 + glen >= a0 - 6);
}

int flat_slider_track(int dir, int side, int cx, int cy, int cw, int ch, int x0, int y0, int x1, int y1, int out[4])
{
    int sd = side > 1 ? side : 1;
    if (dir == 1) {
        out[0] = cx; out[2] = cx + cw - 1; out[1] = out[3] = cy + (ch - 1) / 2;
    } else {
        out[0] = cx + (cw - sd) / 2; out[2] = out[0] + sd - 1; out[1] = cy; out[3] = cy + ch - 1;
    }
    if (out[0] < x0) out[0] = x0;
    if (out[1] < y0) out[1] = y0;
    if (out[2] > x1) out[2] = x1;
    if (out[3] > y1) out[3] = y1;
    return out[0] <= out[2] && out[1] <= out[3];
}

int flat_slider_disc_row(int side, int kx, int ky, int kw, int kh, int y, int *x0, int *x1)
{
    int sd = side > 1 ? side : 1, d = kw / sd < kh ? kw / sd : kh, D, top, left, i, j, Y, X, lo = -1, hi = -1;
    if (d < 1)
        d = 1;
    D = d * sd;
    top = ky + (kh - d) / 2;
    left = kx + (kw - D) / 2;
    i = y - top;
    if (i < 0 || i >= d)
        return 0;
    Y = (2 * i + 1 - d) * sd;                       /* row centre in half-columns from the disc centre */
    for (j = 0; j < D; j++) {
        X = 2 * j + 1 - D;
        if (X * X + Y * Y <= D * D) {
            if (lo < 0) lo = j;
            hi = j;
        }
    }
    if (lo < 0)
        return 0;
    *x0 = left + lo;
    *x1 = left + hi;
    return 1;
}

int flat_gslider_ring(const flat_state *s, unsigned long method, int themed, unsigned gflags, int w, int h)
{
    return method == FLAT_GM_RENDER && s && s->enabled && !s->held && themed && !(gflags & 0x4078u) && w > 4 && h > 4;
}

int flat_inactive_pen(const flat_state *s, int depth)
{
    if (depth >= 4 && depth <= 8 && s->pen_inbar && s->pen_inbar < (1 << depth))
        return s->pen_inbar;
    return flat_dimtext_ok(s, depth) ? s->pen_dimtext : -1;      /* under 16 colours: the muted text pen */
}

unsigned long flat_inbar_colour(unsigned long surface, unsigned long text)
{
    return (unsigned long)gt_mix((uc_u32)surface, (uc_u32)text, GT_INACTIVE_PCT);
}

int flat_edge_pen(const flat_state *s, int depth, int active)
{
    int p = active ? -1 : flat_inactive_pen(s, depth);
    return p >= 0 ? p : s->pen_outline;
}

int flat_side_fill_pen(const flat_state *s, int fg, int ww, int wh, int bl, int bt, int br, int bb, int x0, int y0, int x1, int y1,
                       int out[4])
{
    if (!s->enabled || s->held || !s->pen_outline || fg != s->pen_outline)
        return -1;
    if (x0 > x1 || y0 > y1 || x0 < 0 || y0 < 0 || x1 >= ww || y1 >= wh || y1 < bt)
        return -1;
    if (!(x1 < bl || x0 >= ww - br || y0 >= wh - bb))
        return -1;
    out[0] = x0; out[1] = y0 > bt ? y0 : bt; out[2] = x1; out[3] = y1;   /* the part below the title bar: the strip's title rows stay accent */
    return s->pen_back;
}

/* The inner box Intuition 3.1 bevels inside a bordered window (ROM 0xfe5a26 calls the embossed box 0xfe0cec at x bl-1, y bt-1,
 * size ww-(bl+br-2) x wh-(bt+bb-2)): four 1 px RectFills, top row bt-1, left col bl-1, right col ww-br, bottom row wh-bb.
 * A line on that box longer than half its side is the bevel, not a border gadget edge; it becomes the ground. */
int flat_inner_edge_fill(const flat_state *s, int ww, int wh, int bl, int bt, int br, int bb, int x0, int y0, int x1, int y1)
{
    int l = bl - 1, t = bt - 1, r = ww - br, b = wh - bb;
    if (!s->enabled || s->held || l < 0 || t < 0 || r <= l || b <= t)
        return -1;
    if (x0 == x1 && (x0 == l || x0 == r) && y0 >= t && y1 <= b && 2 * (y1 - y0 + 1) > b - t + 1)
        return s->pen_back;
    if (y0 == y1 && (y0 == t || y0 == b) && x0 >= l && x1 <= r && 2 * (x1 - x0 + 1) > r - l + 1)
        return s->pen_back;
    return -1;
}

int flat_frame_pen(const flat_state *s, int depth, int active)
{
    if (s->enabled && !s->held)
        return active ? (flat_outline_of_depth(s, depth) ? s->pen_outline : -1) : flat_inactive_pen(s, depth);
    return -1;
}

void flat_title_span_add(const flat_gadrect *g, int win_w, int bar_h, int *x0, int *x1)
{
    int l, w, r;
    if (g->drag || g->y >= bar_h || g->y + g->h <= 0)
        return;
    l = g->x + (g->relright ? win_w : 0);
    w = g->w + (g->relwidth ? win_w : 0);
    if (w <= 0)
        return;
    r = l + w - 1;
    if (l + r < win_w) {
        if (r + 1 > *x0) *x0 = r + 1;
    } else if (l - 1 < *x1) {
        *x1 = l - 1;
    }
}

int flat_title_gadget(unsigned gadget_type, unsigned activation, int gzz, const flat_gadrect *g, int bar_h)
{
    /* intuition.h: GACT_RIGHTBORDER 0x10, GACT_LEFTBORDER 0x20, GACT_TOPBORDER 0x40, GACT_BOTTOMBORDER 0x80 */
    return (gadget_type & 0x8000u) != 0 || (activation & 0x0040u) != 0 ||
           (!gzz && !(activation & 0x00B0u) /* GACT_RIGHT|LEFT|BOTTOMBORDER */ && g->y >= 0 && g->y + g->h <= bar_h);
}

void flat_title_span(const flat_gadrect *g, int n, int win_w, int bar_h, int *x0, int *x1)
{
    int i;
    *x0 = 0;
    *x1 = win_w - 1;
    for (i = 0; i < n; i++)
        flat_title_span_add(&g[i], win_w, bar_h, x0, x1);
}

int flat_title_decide(const flat_state *s, int depth, int active, const char *title, int win_w, int bar_h,
                      const char *str, int count, int cp_y, int bx0, int bx1, flat_title *t)
{
    int i;
    if (!s->enabled || s->held || !title || !str || count <= 0 || bar_h <= 0 || win_w < 2 || cp_y < 0 || cp_y >= bar_h || bx0 > bx1)
        return 0;
    for (i = 0; i < count; i++)
        if (!title[i] || title[i] != str[i])
            return 0;
    t->band_pen = -1;
    t->bg_pen = -1;
    t->bx0 = bx0; t->by0 = 0; t->bx1 = bx1; t->by1 = bar_h - 1;
    if (active) {
        t->band_pen = flat_frame_pen(s, depth, 1);
        t->bg_pen = t->band_pen;
        t->text_pen = t->band_pen >= 0 ? s->pen_ptext : -1;
    } else {
        t->band_pen = flat_frame_pen(s, depth, 0);      /* S32-INACTIVE-BAR: a visible dragbar in the inactive tone */
        t->bg_pen = t->band_pen;
        t->text_pen = t->band_pen >= 0 ? s->pen_ptext : flat_dimtext_pen(s, depth);
    }
    return 1;
}

/* ---- S32-STALE-HELD-PENS (flat_core.h): the dim / knob / inbar pens follow the screen identity ---- */
unsigned long flat_pens_palsig(const flat_pen_ops *o, int depth)
{
    unsigned long h = 2166136261UL;
    int i, n;
    if (depth < 1)
        return 0;
    n = 1 << (depth > 8 ? 8 : depth);
    for (i = 0; i < n; i++)
        h = ((h ^ (o->rgb(o->ctx, i) & 0xffffffUL)) * 16777619UL) & 0xffffffffUL;
    return h;
}

void flat_pens_init(flat_pens *p)
{
    p->screen = 0;
    p->epoch = 0;
    p->palsig = 0;
    p->dim = p->knob = p->inbar = p->sel = -1;
}

static int pens_here(const flat_pens *p, const void *screen, unsigned epoch)
{
    return screen && p->screen == screen && p->epoch == epoch;
}

static void pens_forget(flat_pens *p, flat_state *s)
{
    p->screen = 0;
    p->epoch = 0;
    p->palsig = 0;
    p->dim = p->knob = p->inbar = p->sel = -1;
    if (s) {                            /* TE-10.6a: a non-Workbench slot has no flat_state numbers to clear */
        s->pen_dim = 0;
        s->pen_knob = 0;
        s->pen_inbar = 0;
        s->pen_sel = 0;
    }
}

void flat_pens_release(flat_pens *p, const flat_pen_ops *o, flat_state *s, const void *screen, unsigned epoch)
{
    if (pens_here(p, screen, epoch)) {
        if (p->inbar >= 0)
            o->release(o->ctx, p->inbar);
        if (p->dim >= 0)
            o->release(o->ctx, p->dim);
        if (p->knob >= 0)
            o->release(o->ctx, p->knob);
        if (p->sel >= 0)
            o->release(o->ctx, p->sel);
    }
    pens_forget(p, s);
}

void flat_pens_refresh_on(flat_pens *p, const flat_pen_ops *o, const flat_state *s, flat_state *store, const void *screen, unsigned epoch,
                          int depth)
{
    flat_pens_release(p, o, store, screen, epoch);
    if (!screen)
        return;
    p->screen = screen;
    p->epoch = epoch;
    if (depth >= 4) {
        unsigned long c;
        if (s->inbar_rgb[0] || s->inbar_rgb[1] || s->inbar_rgb[2])
            c = ((unsigned long)s->inbar_rgb[0] << 16) | ((unsigned long)s->inbar_rgb[1] << 8) | s->inbar_rgb[2];
        else
            c = flat_inbar_colour(o->rgb(o->ctx, s->pen_back), o->rgb(o->ctx, s->pen_text));
        p->inbar = o->obtain(o->ctx, c);
        if (p->inbar >= 0 && store)
            store->pen_inbar = (uint8_t)p->inbar;
    }
    if (depth >= 4 && s->pen_dimtext) {
        unsigned long c = flat_knob_colour(o->rgb(o->ctx, s->pen_back), o->rgb(o->ctx, s->pen_dimtext));
        p->knob = o->obtain(o->ctx, c);
        if (p->knob >= 0 && store)
            store->pen_knob = (uint8_t)p->knob;
    }
    if (depth >= 3 && (s->sel_rgb[0] || s->sel_rgb[1] || s->sel_rgb[2])) {
        p->sel = o->obtain(o->ctx, ((unsigned long)s->sel_rgb[0] << 16) | ((unsigned long)s->sel_rgb[1] << 8) | s->sel_rgb[2]);
        if (p->sel >= 0 && store)
            store->pen_sel = (uint8_t)p->sel;
    }
    if (depth >= 3) {
        unsigned long c = (unsigned long)gt_scale((uc_u32)o->rgb(o->ctx, flat_button_pen(s, depth)), FLAT_DIM_PCT);
        p->dim = o->obtain(o->ctx, c);
        if (p->dim >= 0 && store)
            store->pen_dim = (uint8_t)p->dim;
    }
    p->palsig = flat_pens_palsig(o, depth);         /* after the obtains: a pen an obtain wrote is part of the signature */
}

void flat_pens_refresh(flat_pens *p, const flat_pen_ops *o, flat_state *s, const void *screen, unsigned epoch, int depth)
{
    flat_pens_refresh_on(p, o, s, s, screen, epoch, depth);
}

int flat_pens_follow_on(flat_pens *p, const flat_pen_ops *o, const flat_state *s, flat_state *store, int want, const void *screen,
                        unsigned epoch, int depth)
{
    if (!want || !screen) {
        flat_pens_release(p, o, store, screen, epoch);
        return 0;
    }
    if (pens_here(p, screen, epoch)) {
        if (p->palsig == flat_pens_palsig(o, depth))
            return 0;
        flat_pens_refresh_on(p, o, s, store, screen, epoch, depth);    /* FLAT-PENS-FOLLOW-PALETTE: same screen, new palette:
                                                                         * release on the identity and pick the nearest pens again */
        return 1;
    }
    pens_forget(p, store);              /* another screen: the pens went with the old ColorMap, nothing to release */
    flat_pens_refresh_on(p, o, s, store, screen, epoch, depth);
    return 1;
}

int flat_pens_follow(flat_pens *p, const flat_pen_ops *o, flat_state *s, int want, const void *screen, unsigned epoch, int depth)
{
    return flat_pens_follow_on(p, o, s, s, want, screen, epoch, depth);
}

int flat_pens_verify(flat_pens *p, flat_state *s, int (*is_free)(void *ctx, int pen), void *ctx, const void *screen, unsigned epoch)
{
    int pens[4], n = 0;
    if (!pens_here(p, screen, epoch))
        return 0;
    if (p->dim >= 0) pens[n++] = p->dim;
    if (p->knob >= 0) pens[n++] = p->knob;
    if (p->inbar >= 0) pens[n++] = p->inbar;
    if (p->sel >= 0) pens[n++] = p->sel;
    if (!ip_any_free(is_free, ctx, pens, n))
        return 0;
    pens_forget(p, s);                  /* the pens went with the old ColorMap */
    return 1;
}

/* S32-KNOB-NONE-FRESH: see flat_core.h. */
int flat_gadget_is_prop(unsigned gadgettype, int is_propgclass, int has_specialinfo)
{
    if (!has_specialinfo)
        return 0;
    if (gadgettype == 0x0003u)                  /* GTYP_PROPGADGET */
        return 1;
    return gadgettype == 0x0005u && is_propgclass;   /* GTYP_CUSTOMGADGET: only a propgclass object has a PropInfo */
}

int flat_side_px(int rx, int ry)
{
    int px;
    if (rx <= 0 || ry <= rx)
        return 1;
    px = (ry + rx / 2) / rx;
    return px < 1 ? 1 : px;
}

int flat_aspect_find(const flat_aspect_slot *t, int n, const void *scr)
{
    int i;
    if (scr)
        for (i = 0; i < n; i++)
            if (t[i].scr == scr)
                return t[i].px;
    return 1;
}

int flat_aspect_known(const flat_aspect_slot *t, int n, const void *scr)
{
    int i;
    if (scr)
        for (i = 0; i < n; i++)
            if (t[i].scr == scr)
                return 1;
    return 0;
}

int flat_aspect_need(const flat_aspect_slot *t, int n, const void *scr, unsigned long mode)
{
    int i;
    for (i = 0; i < n; i++)
        if (t[i].scr == scr)
            return t[i].mode != mode;
    return 1;
}

void flat_aspect_put(flat_aspect_slot *t, int n, const void *scr, unsigned long mode, int px)
{
    int i, at = n - 1;
    for (i = 0; i < n; i++)
        if (t[i].scr == scr) { at = i; break; }
    if (at == n - 1)
        for (i = 0; i < n; i++)
            if (!t[i].scr) { at = i; break; }
    t[at].scr = scr; t[at].mode = mode; t[at].px = px;
}

int flat_button_side(int side, int w)
{
    if (side < 1)
        side = 1;
    if (side > w / 3)
        side = w / 3;
    return side < 1 ? 1 : side;
}

int flat_inset(int side, int x0, int y0, int x1, int y1, int out[4])
{
    if (side < 1)
        side = 1;
    out[0] = x0; out[1] = y0; out[2] = x1; out[3] = y1;
    if ((x1 - x0 + 1) - 2 * side < FLAT_INSET_MIN || (y1 - y0 + 1) - 2 < FLAT_INSET_MIN)
        return 0;
    out[0] = x0 + side; out[1] = y0 + 1; out[2] = x1 - side; out[3] = y1 - 1;
    return 1;
}

/* FLAT-SPACING band k of the box x0..y1 around the inset box ix0..iy1, clipped to o[] on entry; o[] = the band on 1. Scalars, so
 * callers on the flat_rf_c chain (flat_gr_band, raa_inset) carry no box arrays (S62-FLAT-RF-TX-BUDGET). */
int flat_band_k(int x0, int y0, int x1, int y1, int ix0, int iy0, int ix1, int iy1, int k, int o[4])
{
    if (k == 0) y1 = iy0 - 1;                                                           /* top rows, full width */
    else if (k == 1) y0 = iy1 + 1;                                                      /* bottom rows, full width */
    else {
        y0 = iy0; y1 = iy1;                                                             /* side columns on the inset rows */
        if (k == 2) x1 = ix0 - 1;
        else x0 = ix1 + 1;
    }
    if (x0 < o[0]) x0 = o[0];
    if (y0 < o[1]) y0 = o[1];
    if (x1 > o[2]) x1 = o[2];
    if (y1 > o[3]) y1 = o[3];
    if (x0 > x1 || y0 > y1)
        return 0;
    o[0] = x0; o[1] = y0; o[2] = x1; o[3] = y1;
    return 1;
}

int flat_inset_band(const int box[4], const int in[4], const int clip[4], int k, int out[4])
{
    out[0] = clip[0]; out[1] = clip[1]; out[2] = clip[2]; out[3] = clip[3];
    return flat_band_k(box[0], box[1], box[2], box[3], in[0], in[1], in[2], in[3], k, out);
}

int flat_gr_band(const flat_grbox *gb, int k, int o[4])
{
    return flat_band_k(gb->x0, gb->y0, gb->x1, gb->y1, gb->ix0, gb->iy0, gb->ix1, gb->iy1, k, o);
}


/* ---- TE-10.6a: per-screen pen tables ---- */
int flat_ident_slot(const void *base, size_t stride, size_t scr_off, size_t epoch_off, int n, const void *screen, unsigned epoch,
                    int allow_free)
{
    const char *b = base;
    int i, freeslot = -1;
    if (!screen)
        return -1;
    for (i = 0; i < n; i++) {
        const void *sc = *(const void *const *)(b + (size_t)i * stride + scr_off);
        unsigned ep = *(const unsigned *)(b + (size_t)i * stride + epoch_off);
        if (sc == screen && ep == epoch)
            return i;
        if (!sc && freeslot < 0)
            freeslot = i;
    }
    return allow_free ? freeslot : -1;
}

void flat_pens_tab_init(flat_pens_tab *t)
{
    int i;
    for (i = 0; i < FLAT_PENS_SLOTS; i++)
        flat_pens_init(&t->slot[i]);
}

flat_pens *flat_pens_tab_for(flat_pens_tab *t, const void *screen, unsigned epoch)
{
    int i = flat_ident_slot(t->slot, sizeof t->slot[0], offsetof(flat_pens, screen), offsetof(flat_pens, epoch), FLAT_PENS_SLOTS, screen,
                            epoch, 1);
    return i < 0 ? 0 : &t->slot[i];
}

const flat_pens *flat_pens_tab_find(const flat_pens_tab *t, const void *screen, unsigned epoch)
{
    int i = flat_ident_slot(t->slot, sizeof t->slot[0], offsetof(flat_pens, screen), offsetof(flat_pens, epoch), FLAT_PENS_SLOTS, screen,
                            epoch, 0);
    return i < 0 ? 0 : &t->slot[i];
}

int flat_pens_tab_reap(flat_pens_tab *t, int (*is_open)(void *ctx, const void *screen, unsigned epoch), void *ctx)
{
    int i, n = 0;
    for (i = 0; i < FLAT_PENS_SLOTS; i++)
        if (t->slot[i].screen && !is_open(ctx, t->slot[i].screen, t->slot[i].epoch)) {
            pens_forget(&t->slot[i], 0);
            n++;
        }
    return n;
}

int flat_state_for(const flat_state *look, const flat_pens_tab *t, const void *screen, unsigned epoch, flat_state *out)
{
    const flat_pens *p = flat_pens_tab_find(t, screen, epoch);
    *out = *look;
    out->pen_dim = out->pen_knob = out->pen_inbar = out->pen_sel = 0;
    if (!p)
        return 0;
    if (p->dim >= 0) out->pen_dim = (uint8_t)p->dim;
    if (p->knob >= 0) out->pen_knob = (uint8_t)p->knob;
    if (p->inbar >= 0) out->pen_inbar = (uint8_t)p->inbar;
    if (p->sel >= 0) out->pen_sel = (uint8_t)p->sel;
    return 1;
}

/* TE-10.6b budget fix: the draw table (flat_core.h). The exact (screen, epoch) match is the shared flat_ident_slot rule. */
void flat_draw_init(flat_draw_tab *d)
{
    memset(d, 0, sizeof *d);
}

static int draw_listed(const flat_draw_scr *list, int n, const void *screen, unsigned epoch)
{
    int i;
    for (i = 0; i < n; i++)
        if (list[i].screen == screen && list[i].epoch == epoch)
            return 1;
    return 0;
}

void flat_draw_sync(flat_draw_tab *d, const flat_state *look, const flat_pens_tab *pens, const flat_draw_scr *list, int n, const void *wb,
                    unsigned wb_epoch)
{
    int i, k;
    d->wb = wb;
    d->wb_epoch = wb_epoch;
    d->plain = *look;
    d->plain.pen_dim = d->plain.pen_knob = d->plain.pen_inbar = d->plain.pen_sel = 0;
    for (k = 0; k < FLAT_PENS_SLOTS; k++)
        if (d->slot[k].screen && (d->slot[k].screen == wb || !draw_listed(list, n, d->slot[k].screen, d->slot[k].epoch)))
            d->slot[k].screen = 0;
    for (i = 0; i < n; i++) {
        if (!list[i].screen || list[i].screen == wb)
            continue;
        k = flat_ident_slot(d->slot, sizeof d->slot[0], offsetof(flat_draw_slot, screen), offsetof(flat_draw_slot, epoch), FLAT_PENS_SLOTS,
                            list[i].screen, list[i].epoch, 1);
        if (k < 0)
            continue;
        d->slot[k].screen = list[i].screen;
        d->slot[k].epoch = list[i].epoch;
        flat_state_for(look, pens, list[i].screen, list[i].epoch, &d->slot[k].st);
    }
}

static const flat_draw_slot *draw_find(const flat_draw_tab *d, const void *screen)
{
    int k;
    for (k = 0; k < FLAT_PENS_SLOTS; k++)
        if (d->slot[k].screen == screen)
            return &d->slot[k];
    return 0;
}

const flat_state *flat_draw_state(const flat_draw_tab *d, const flat_state *live, const void *screen)
{
    const flat_draw_slot *s;
    if (!screen || screen == d->wb)
        return live;
    s = draw_find(d, screen);
    return s ? &s->st : &d->plain;
}

unsigned flat_draw_epoch(const flat_draw_tab *d, const void *screen)
{
    const flat_draw_slot *s;
    if (!screen)
        return 0;
    if (screen == d->wb)
        return d->wb_epoch;
    s = draw_find(d, screen);
    return s ? s->epoch : 0;
}

/* ---- S74-TIME-ROW: Time preferences top row full width (see flat_core.h) ---- */
void flat_trow_init(flat_trow_tab *t)
{
    memset(t, 0, sizeof(*t));
}

const char *flat_mui_map(const char *cls)
{
    return cls && !strcmp(cls, "Cycle.mui") ? "UP-Cycle.mcc" : 0;
}

int flat_trow_name(const char *prog)
{
    const char *p, *f;
    if (!prog)
        return 0;
    f = prog;
    for (p = prog; *p; p++)
        if (*p == ':' || *p == '/')
            f = p + 1;
    return ci_prefix(f, "time") && f[4] == 0;
}

int flat_trow_year(int row_left, int frame_out, int yl, int yw, int *new_left)
{
    int nl = row_left + frame_out;
    if (row_left < 0 || frame_out < 0 || yl < 0 || yw <= 0 || nl >= yl)
        return 0;
    *new_left = nl;
    return 1;
}

int flat_trow_month(int side, int frame_out, int ynl, int yw, int yt, int yh, int yr, int ml, int mt, int mw, int mh,
                    int *new_left, int *new_width)
{
    int in[4], yfl, yfr, mr, nl;
    if (side < 1)
        side = 1;
    if (frame_out < 0 || ynl < 0 || yw <= 0 || yh <= 0 || ml < 0 || mt < 0 || mw <= 0 || mh <= 0)
        return 0;
    if (mt > yt + yh - 1 || yt > mt + mh - 1 || ml <= yr + frame_out)       /* on the row, right of the stock INTEGER frame */
        return 0;
    yfl = ynl - frame_out;
    yfr = ynl + yw - 1 + frame_out;
    mr = ml + mw - 1;
    nl = yfr + 1;                                                           /* FLAT-SPACING: touching flat boxes show 2 * side */
    if (!flat_inset(side, yfl, yt, yfr, yt + yh - 1, in))
        nl += side;                                                         /* the year frame keeps its edge: its share as space */
    if (!flat_inset(side, nl, mt, mr, mt + mh - 1, in))
        nl += side;
    if (nl >= ml)                                                           /* never shrink or keep: nothing to widen */
        return 0;
    *new_left = nl;
    *new_width = mr - nl + 1;
    return 1;
}

static flat_trow_slot *trow_find(flat_trow_tab *t, const void *task)
{
    int i;
    for (i = 0; i < FLAT_TROW_SLOTS; i++)
        if (t->slot[i].task == task)
            return &t->slot[i];
    return 0;
}

static flat_trow_slot *trow_take(flat_trow_tab *t, const void *task)
{
    flat_trow_slot *s = trow_find(t, 0);
    int i;
    if (!s) {                                                               /* all busy: evict the oldest (a task that died mid-sequence) */
        s = &t->slot[0];
        for (i = 1; i < FLAT_TROW_SLOTS; i++)
            if (t->slot[i].stamp < s->stamp)
                s = &t->slot[i];
    }
    memset(s, 0, sizeof(*s));
    s->task = task;
    s->rl = -1;
    return s;
}

static int trow_end(flat_trow_tab *t, flat_trow_slot *s, int why)
{
    t->why = why;
    memset(s, 0, sizeof(*s));
    return 0;
}

int flat_trow_feed(flat_trow_tab *t, const void *task, const char *prog, int side, int frame_out, const flat_trow_ev *e,
                   int *new_left, int *new_width)
{
    flat_trow_slot *s;
    int nl, nw;
    if (!t || !task || !e || !new_left || !new_width || e->kind == FLAT_GT_GENERIC || !flat_trow_name(prog))
        return 0;                                                           /* GENERIC: gadtools' own nested call (or CreateContext) */
    s = trow_find(t, task);
    if (s && s->phase == 1 && e->kind == FLAT_GT_STRING && e->id == FLAT_TROW_YEAR_ID)
        return 0;                                                           /* gadtools building the accepted INTEGER */
    if (!s) {
        if (e->kind == FLAT_GT_INTEGER)
            t->why = FLAT_TROW_NOBUTTON;
        if (e->kind != FLAT_GT_BUTTON)
            return 0;
        s = trow_take(t, task);
    }
    s->stamp = ++t->clock;
    if (s->phase == 0) {
        if (e->kind == FLAT_GT_BUTTON) {
            if (s->rl < 0) {                                                 /* the first BUTTON */
                s->rl = e->left;
                s->by0 = e->top;
                s->by1 = e->top + e->height - 1;
            } else {
                if (e->left < s->rl)
                    s->rl = e->left;
                if (e->top < s->by0)
                    s->by0 = e->top;
                if (e->top + e->height - 1 > s->by1)
                    s->by1 = e->top + e->height - 1;
            }
            return 0;
        }
        if (e->kind != FLAT_GT_INTEGER)
            return trow_end(t, s, FLAT_TROW_ORDER);
        if (e->id != FLAT_TROW_YEAR_ID)
            return trow_end(t, s, FLAT_TROW_ID);
        if (e->top <= s->by1 && s->by0 <= e->top + e->height - 1)            /* a BUTTON on the row could sit where the year goes */
            return trow_end(t, s, FLAT_TROW_ORDER);
        if (e->top < 0 || e->height <= 0 || !flat_trow_year(s->rl, frame_out, e->left, e->width, &nl))
            return trow_end(t, s, FLAT_TROW_GEOM);
        s->phase = 1;
        s->ynl = nl; s->yw = e->width; s->yt = e->top; s->yh = e->height;
        s->yr = e->left + e->width - 1;
        *new_left = nl;
        *new_width = e->width;
        return 1;
    }
    if (e->kind != FLAT_GT_CYCLE || e->id != FLAT_TROW_MONTH_ID)
        return trow_end(t, s, FLAT_TROW_NOCYCLE);
    if (!flat_trow_month(side, frame_out, s->ynl, s->yw, s->yt, s->yh, s->yr, e->left, e->top, e->width, e->height, &nl, &nw))
        return trow_end(t, s, FLAT_TROW_ROW);
    t->rows++;
    trow_end(t, s, FLAT_TROW_OK);
    *new_left = nl;
    *new_width = nw;
    return 1;
}

void flat_trow_drop(flat_trow_tab *t, const void *task)
{
    flat_trow_slot *s = task ? trow_find(t, task) : 0;
    if (s)
        memset(s, 0, sizeof(*s));
}

const char *flat_trow_why_name(int why)
{
    static const char *const nm[] = { "ok", "nobutton", "order", "id", "geom", "nocycle", "row" };
    return why >= FLAT_TROW_OK && why <= FLAT_TROW_ROW ? nm[why] : "bad";
}

static const unsigned long pal_edge[] = { 0x54ac, 0x54e4, 0x5526, 0x5556,
                                          0x573e, 0x575c, 0x5770, 0x5786 };  /* PALETTE-MENU-OUTLINE: Restaurant sample BARDETAILPEN top, bottom, left, right */
static const unsigned long pal_dither[] = { 0x5418, 0x5bf2, 0x5dfa };
static const unsigned long pal_groove[] = { 0x34ec, 0x353e,     /* PALETTE-GROOVE: SHADOWPEN row, SHINEPEN row above the samples */
                                            0x5ace, 0x5ae0 };   /* PALETTE-PREVIEW-FRAMES: Active sample's FILLPEN left and right border fills */
static const unsigned long pal_knob[] = { 0x5c88, 0x5e68 };    /* PALETTE-SAMPLE-SCROLLER: Active (FILLPEN), Inactive (BACKGROUNDPEN) knob fills */

/* bevel calls at 0x5fae, 0x6102, 0x613e (sample push buttons); PALETTE-PREVIEW-FRAMES: 0x5a84, 0x5d0e = the inner bevel of the
 * Active and Inactive sample window (the outer bevel at 0x5a52 / 0x5cda keeps its 1 px accent outline, like a Patina window);
 * PALETTE-SCROLLER-BEVEL: 0x5c40, 0x5e32 = the Active and Inactive sample scroller container (a flat scroller has no frame) */
static const unsigned long pal_button[] = { 0x5fb2, 0x6106, 0x6142, 0x5a88, 0x5d12, 0x5c44, 0x5e36 };

int flat_palette_button(unsigned long off)
{
    unsigned i;
    for (i = 0; i < sizeof pal_button / sizeof pal_button[0]; i++)
        if (off == pal_button[i])
            return 1;
    return 0;
}

/* RESTAURANT-GLYPH-THEME-PENS: the COMPLEMENT fill that highlights one sample menu row */
#define PAL_HILITE 0x5978UL
int flat_pal_hilite_pen(const flat_state *st, int mask, int read)
{
    if (!st || !(mask & 0xff))
        return -1;
    if (read == ((st->pen_back ^ mask) & 0xff))
        return st->pen_text;
    if (read == ((st->pen_line ^ mask) & 0xff))
        return st->pen_back;
    return -1;
}

int flat_palette_site(unsigned long off)
{
    unsigned i;
    if (off == PAL_HILITE)
        return FLAT_PAL_HILITE;
    for (i = 0; i < sizeof pal_edge / sizeof pal_edge[0]; i++)
        if (off == pal_edge[i])
            return FLAT_PAL_EDGE;
    for (i = 0; i < sizeof pal_dither / sizeof pal_dither[0]; i++)
        if (off == pal_dither[i])
            return FLAT_PAL_DITHER;
    for (i = 0; i < sizeof pal_knob / sizeof pal_knob[0]; i++)
        if (off == pal_knob[i])
            return FLAT_PAL_KNOB;
    for (i = 0; i < sizeof pal_groove / sizeof pal_groove[0]; i++)
        if (off == pal_groove[i])
            return FLAT_PAL_GROOVE;
    return FLAT_PAL_STOCK;
}

/* 1 when a jsr -306(a6) (RectFill) ends at off. Byte compare, no memcmp: the OM dispatcher reaches this (flat budget). */
static int pal_jsr_rf(const unsigned char *code, unsigned long off)
{
    return code[off - 4] == 0x4e && code[off - 3] == 0xae && code[off - 2] == 0xfe && code[off - 1] == 0xce;
}

int flat_palette_id(const unsigned char *code, unsigned long len)
{
    unsigned long h = 0x811c9dc5UL, i;
    if (!code || len < FLAT_PAL_CODE_LEN || len > FLAT_PAL_CODE_LEN + 16)
        return 0;
    for (i = 0; i < sizeof pal_edge / sizeof pal_edge[0]; i++)
        if (!pal_jsr_rf(code, pal_edge[i]))
            return 0;
    for (i = 0; i < sizeof pal_dither / sizeof pal_dither[0]; i++)
        if (!pal_jsr_rf(code, pal_dither[i]))
            return 0;
    for (i = 0; i < sizeof pal_knob / sizeof pal_knob[0]; i++)
        if (!pal_jsr_rf(code, pal_knob[i]))
            return 0;
    for (i = 0; i < sizeof pal_groove / sizeof pal_groove[0]; i++)
        if (!pal_jsr_rf(code, pal_groove[i]))
            return 0;
    if (!pal_jsr_rf(code, PAL_HILITE))
        return 0;
    for (i = 0x5428; i < 0x5568; i++)
        h = ((h ^ code[i]) * 0x01000193UL) & 0xffffffffUL;
    return h == 0x99a5f5e6UL;
}
