/* vtinput: the window's input policy (see vtinput.h). */
#include "vtinput.h"

#define MOUSE_MODES (VT_MODE_MOUSE_X10 | VT_MODE_MOUSE_NORMAL | VT_MODE_MOUSE_BUTTON | VT_MODE_MOUSE_ANY)

int vti_mods(unsigned qual, int meta_alt)
{
    int mods = 0;
    if (qual & VTI_QUAL_SHIFT)
        mods |= VT_MOD_SHIFT;
    if (qual & VTI_QUAL_CONTROL)
        mods |= VT_MOD_CTRL;
    if (qual & (meta_alt ? VTI_QUAL_ALT : VTI_QUAL_LCOMMAND))
        mods |= VT_MOD_ALT;
    return mods;
}

int vti_alt_char(long alt, long plain)
{
    return alt >= 0x20 && alt < 0x7F && alt != plain;
}

int vti_char_mods(int xterm, int cooked, int mok_ctrl, int mods)
{
    if (!xterm || cooked)
        return 0;
    return mok_ctrl ? mods : (mods & VT_MOD_ALT);
}

int vti_button_code(unsigned code, int *btn, int *down)
{
    switch (code & ~(unsigned)VTI_CODE_UP) {
    case VTI_CODE_LBUTTON: *btn = 0; break;
    case VTI_CODE_MBUTTON: *btn = 1; break;
    case VTI_CODE_RBUTTON: *btn = 2; break;
    default: return 0;
    }
    *down = !(code & VTI_CODE_UP);
    return 1;
}

int vti_cell_at(const vti_geom *g, int px, int py, int *x, int *y)
{
    int cx, cy;
    if (px < g->ox || py < g->oy || g->cw <= 0 || g->ch <= 0)
        return 0;
    cx = (px - g->ox) / g->cw;
    cy = (py - g->oy) / g->ch;
    if (cx >= g->cols || cy >= g->rows)
        return 0;
    *x = cx;
    *y = cy;
    return 1;
}

/* The cell under the pointer, or the nearest one when it is over the border. */
static void cell_clamped(const vti_geom *g, int px, int py, int *x, int *y)
{
    int cx = g->cw > 0 && px > g->ox ? (px - g->ox) / g->cw : 0;
    int cy = g->ch > 0 && py > g->oy ? (py - g->oy) / g->ch : 0;
    *x = cx < g->cols ? cx : g->cols - 1;
    *y = cy < g->rows ? cy : g->rows - 1;
    if (*x < 0)
        *x = 0;
    if (*y < 0)
        *y = 0;
}

void vti_mouse_reset(vti_mouse *m)
{
    m->held = 0;
    m->last_x = m->last_y = -1;
    m->clicks = 0;
    m->click_x = m->click_y = -1;
}

int vti_button(vti_mouse *m, const vt_term *t, int btn, int down, int x, int y, int in,
               int mods, int selecting, int dclick, vt_u8 *out, int *n)
{
    int bit = 1 << btn;
    *n = 0;
    if (!down && (m->held & bit)) {
        /* the program had the press: the release is its too, wherever the
         * pointer went (off the grid: the cell it was last told about) */
        m->held &= ~bit;
        if (!in) {
            x = m->last_x;
            y = m->last_y;
        }
        *n = vt_encode_mouse(t, btn, 1, x, y, mods, out);
        return *n ? VTI_REPORT : VTI_NONE; /* X10 has no releases */
    }
    if (!(mods & VT_MOD_SHIFT) && in && !selecting && (vt_modes(t) & MOUSE_MODES)) {
        *n = vt_encode_mouse(t, btn, down ? 0 : 1, x, y, mods, out);
        if (*n) {
            if (down)
                m->held |= bit;
            m->last_x = x;
            m->last_y = y;
            return VTI_REPORT;
        }
    }
    if (btn == 0 && down && in) {
        /* a click soon after the last on the same cell: word, then line,
         * then a character again */
        if (dclick && m->clicks && x == m->click_x && y == m->click_y)
            m->clicks = m->clicks % 3 + 1;
        else
            m->clicks = 1;
        m->click_x = x;
        m->click_y = y;
        return VTI_SELECT;
    }
    if (btn == 0 && !down && selecting)
        return VTI_SELECT_END;
    if (btn == 1 && !down && !selecting)
        return VTI_PASTE; /* xterm pastes on the middle button's release */
    return VTI_NONE;
}

int vti_wants_motion(const vti_mouse *m, const vt_term *t)
{
    vt_u32 md = vt_modes(t);
    return (md & VT_MODE_MOUSE_ANY) || ((md & VT_MODE_MOUSE_BUTTON) && m->held);
}

int vti_motion(vti_mouse *m, const vt_term *t, int x, int y, int mods, vt_u8 *out)
{
    int b, n;
    if (!vti_wants_motion(m, t) || (x == m->last_x && y == m->last_y))
        return 0;
    /* the lowest button held (xterm reports one), 3 for none */
    b = (m->held & 1) ? 0 : (m->held & 2) ? 1 : (m->held & 4) ? 2 : 3;
    n = vt_encode_mouse(t, b, 2, x, y, mods, out);
    if (n) {
        m->last_x = x;
        m->last_y = y;
    }
    return n;
}

/* What a double-click joins: 0 blank, 1 word (letters, digits, beyond
 * ASCII, and the path and URL characters), else the character itself
 * (punctuation stands alone). */
static long word_class(unsigned long c)
{
    static const char path[] = "-#%&+,./=?@\\_~:";
    int i;
    if (c == ' ' || c == 0 || c == 0xA0)
        return 0;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 0x80)
        return 1;
    for (i = 0; path[i]; i++)
        if (c == (unsigned char)path[i])
            return 1;
    return (long)c + 2;
}

/* the class of cell x (the second half of a wide glyph is its first's) */
static long cell_class(const vt_cell *c, int x)
{
    if (x > 0 && c[x].width == 0)
        x--;
    return word_class(c[x].ch);
}

int vti_word(const vt_term *t, int x, int y, int *x0, int *x1)
{
    int n;
    long k;
    const vt_cell *c = vt_row(t, y, &n);
    if (!c || n < 1)
        return 0;
    if (x >= n)
        x = n - 1;
    if (x < 0)
        x = 0;
    k = cell_class(c, x);
    *x0 = *x1 = x;
    while (*x0 > 0 && cell_class(c, *x0 - 1) == k)
        (*x0)--;
    while (*x1 < n - 1 && cell_class(c, *x1 + 1) == k)
        (*x1)++;
    return 1;
}

void vti_line(const vt_term *t, int y, int *y0, int *y1)
{
    int top = -vt_scrollback_lines(t), bottom = vt_rows(t) - 1;
    *y0 = *y1 = y;
    while (*y0 > top && vt_row_wrapped(t, *y0 - 1))
        (*y0)--;
    while (*y1 < bottom && vt_row_wrapped(t, *y1))
        (*y1)++;
}

int vti_paste_keeps(const vt_term *t, unsigned long ch)
{
    if (!(vt_modes(t) & VT_MODE_BRACKET_PASTE))
        return 1;
    if (ch == '\t' || ch == '\n' || ch == '\r')
        return 1;
    return !(ch < 0x20 || (ch >= 0x7F && ch < 0xA0));
}

int vti_page_keys_scroll(const vt_term *t)
{
    return !(vt_modes(t) & (VT_MODE_ALT_SCREEN | MOUSE_MODES));
}

int vti_newmouse_wheel(unsigned code, int *up)
{
    if (code != 0x7A && code != 0x7B)
        return 0;
    *up = code == 0x7A;
    return 1;
}

int vti_wheeldata(int wheel_y, int *up)
{
    if (!wheel_y)
        return 0;
    *up = wheel_y < 0;
    return 1;
}

int vti_wheel(const vti_geom *g, const vt_term *t, int view, int up, int mods,
              int px, int py, vt_u8 *out, int *lines)
{
    int n = 0, x, y;
    *lines = up ? VTI_WHEEL_LINES : -VTI_WHEEL_LINES;
    if (view)
        return 0; /* reading the scrollback: the wheel goes on doing that */
    if (vt_modes(t) & MOUSE_MODES) {
        cell_clamped(g, px, py, &x, &y);
        n = vt_encode_mouse(t, up ? 64 : 65, 0, x, y, mods, out);
    } else if ((vt_modes(t) & (VT_MODE_ALT_SCREEN | VT_MODE_ALT_SCROLL)) ==
               (VT_MODE_ALT_SCREEN | VT_MODE_ALT_SCROLL)) {
        /* ?1007 (xterm's alternateScroll): a pager on the alternate screen
         * scrolls as the cursor keys move it; there is no scrollback here */
        int i;
        for (i = 0; i < VTI_WHEEL_LINES; i++)
            n += vt_encode_key(t, up ? VT_KEY_UP : VT_KEY_DOWN, 0, out + n);
    }
    return n;
}

/* One row's selected span [*s, *e] of a selection normalised to start
 * (sx, sy), end (ex, ey); 0 when the row has none. */
static int sel_span(long sx, long sy, long ex, long ey, long y, long *s, long *e)
{
    if (y < sy || y > ey)
        return 0;
    *s = (y == sy) ? sx : 0;
    *e = (y == ey) ? ex : 0x7FFFFFFL;
    return 1;
}

static void sel_norm(long *ax, long *ay, long *bx, long *by)
{
    long t;
    if (*ay > *by || (*ay == *by && *ax > *bx)) {
        t = *ax; *ax = *bx; *bx = t;
        t = *ay; *ay = *by; *by = t;
    }
}

int vti_sel_dirty(int on_old, long ax, long ay, long bx, long by,
                  int on_new, long cx, long cy, long dx, long dy, long *y0, long *y1)
{
    long lo, hi, y, m1, m2, s1, e1, s2, e2;
    int in1, in2, any = 0;
    if (!on_old && !on_new)
        return 0;
    sel_norm(&ax, &ay, &bx, &by);
    sel_norm(&cx, &cy, &dx, &dy);
    if (!on_old) {
        *y0 = cy;
        *y1 = dy;
        return 1;
    }
    if (!on_new) {
        *y0 = ay;
        *y1 = by;
        return 1;
    }
    lo = ay < cy ? ay : cy;
    hi = by > dy ? by : dy;
    m1 = ay > cy ? ay : cy;
    m2 = by < dy ? by : dy;
        for (y = lo; y <= hi; y++) {
        in1 = sel_span(ax, ay, bx, by, y, &s1, &e1);
        in2 = sel_span(cx, cy, dx, dy, y, &s2, &e2);
        if (in1 != in2 || (in1 && (s1 != s2 || e1 != e2))) {
            if (!any)
                *y0 = y;
            *y1 = y;
            any = 1;
        }
        /* rows m1+1 .. m2-1 are whole in both selections: jump over them */
        if (y == m1 && m2 > m1 + 1)
            y = m2 - 1;
    }
    return any;
}

int vti_view_scroll(int old_view, int new_view, int rows, int stale, int *n, int *y0, int *y1)
{
    int d = new_view - old_view, a = d < 0 ? -d : d;
    if (stale || old_view <= 0 || new_view <= 0 || !d || a >= rows)
        return 0;
    *n = -d;
    if (d > 0) {
        *y0 = 0;
        *y1 = a; /* scrolled back: the text moves down, the top rows are new */
    } else {
        *y0 = rows - a;
        *y1 = rows;
    }
    return 1;
}

/* A selection stays only while the cells under it are the text that was selected (xterm's rule: a
 * write or an erase over a selected cell drops the selection; UT5). Rows are absolute (grid row +
 * base, vt_lines_scrolled), so a line that went into the scrollback keeps its number and is not
 * touched. */
int vti_sel_hit(int on, long ax, long ay, long bx, long by, long base, int x0, int y0, int x1, int y1)
{
    long y, s, e;
    if (!on || x1 <= x0 || y1 <= y0)
        return 0;
    sel_norm(&ax, &ay, &bx, &by);
    for (y = y0; y < y1; y++) {
        if (!sel_span(ax, ay, bx, by, y + base, &s, &e))
            continue;
        if (s < x1 && e >= x0)
            return 1;
    }
    return 0;
}

int vti_sel_scroll_hit(int on, long ax, long ay, long bx, long by, long base, int top, int bot,
                       int rows, int n, long base_gain)
{
    if (!on)
        return 0;
    if (top == 0 && bot == rows && n > 0 && base_gain == n)
        return 0; /* the lines went into the scrollback: the same text under the same numbers */
    return vti_sel_hit(on, ax, ay, bx, by, base, 0, top, 0x7FFF, bot);
}
