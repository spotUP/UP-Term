/* See gfx_fake.h. Built for the host with the NDK's headers (tests/test_render.c). */
#include <string.h>
#include "gfx_fake.h"

/* not <stdlib.h>: on macOS it brings in the system's struct timeval, which the NDK's devices/timer.h redefines */
void *calloc(unsigned long, unsigned long);
void free(void *);
void abort(void);

#include <exec/memory.h>
#include <graphics/gfx.h>
#include <graphics/view.h>
#include <graphics/scale.h>
#include <graphics/clip.h>
#include <graphics/regions.h>
#include <graphics/layers.h>
#include <devices/timer.h>
#include <utility/tagitem.h>
#include "../../render/outline.h"

gf_call gf_log[GF_LOG_MAX];
int gf_n;

struct GfxBase *GfxBase;
static struct GfxBase gfxbase;

static struct Window win;
static struct Screen scr;
static struct RastPort rport;
static struct BitMap bm;
static struct ColorMap cmap;
static struct TextFont font;
static struct DrawInfo dinfo;
static UWORD pens[16];
static int *canvas, *bgc, cw_px, ch_px, W, H;
static int truecolor;
/* gf_palette: a full colour map of npal entries (0: the default model below); the pens held from it */
static unsigned long fpal[256];
static int npal;
int gf_pens_held;
/* gf_freepens: the entries [pool_first, pool_first + pool_n) of the full map are free ones, loaded by the pen
 * that is obtained for them (ObtainBestPen exact) and free again when released; pool_ref counts the holders */
static int pool_first, pool_n;
static unsigned char pool_ref[256];
static struct Library cgx_lib, diskfont_lib;
static int cgx_alpha_real = 1;
gf_pixcall gf_lastpix;
void gf_cgx_alpha(int on) { cgx_alpha_real = on; }
/* The one bitmap the window's size or more, a friend of the window's: the renderer's back bitmap
 * (vr_compose_begin). Its own canvas; BltBitMapRastPort copies from it into the window's. */
static struct BitMap back;
static int *bcanvas, *bbgc, back_on;
/* the planar screen (gf_planar): its planes, the window's place on it, the window's layer */
static int pdepth, pleft, ptop, pbpr, prows;
static UBYTE *pmem;
/* guard rows past the end of every plane (gf_guard_hits): a write past a plane's last row lands there, not in
 * the next plane's first rows */
#define GF_GUARD_ROWS 4
#define GF_GUARD 0xA5
static int pstride; /* bytes from one plane to the next: its rows and its guard rows */
static int waitblit_dy, waitblit_nth; /* gf_move_at_waitblit: TopEdge's change, at which WaitBlit from now */
int gf_waitblit_moves;
static struct Layer layer;
static struct ClipRect clip, clip2;
static struct View view;
static UBYTE fdata[256 * 8];
static ULONG floc[256];
long gf_beam;

/* the window's border widths (gf_borders) */
static int bleft, btop, bright, bbottom;
static struct Region *installed_rgn;
static int n_regions;

/* the canvas a RastPort draws into: the back bitmap's, the window's, or none (a scratch bitmap of the
 * renderer's, a double-size row's glyph: its pixels are its own planes, not the window) */
static int *canvas_of(struct RastPort *rp)
{
    if (rp && back_on && rp->BitMap == &back)
        return bcanvas;
    return !rp || rp->BitMap == &bm ? canvas : 0;
}
static int *bgc_of(struct RastPort *rp)
{
    if (rp && back_on && rp->BitMap == &back)
        return bbgc;
    return !rp || rp->BitMap == &bm ? bgc : 0;
}

static gf_call *rec(enum gf_kind k, long a, long b, long c, long d)
{
    gf_call *g = &gf_log[gf_n < GF_LOG_MAX ? gf_n++ : GF_LOG_MAX - 1];
    memset(g, 0, sizeof(*g));
    g->kind = k;
    g->a = a;
    g->b = b;
    g->c = c;
    g->d = d;
    g->drmd = rport.DrawMode;
    return g;
}

void gf_open(int w, int h, int cw, int ch, int base)
{
    gf_close();
    W = w;
    H = h;
    cw_px = cw;
    ch_px = ch;
    canvas = (int *)calloc((size_t)(w * h), sizeof(int));
    bgc = (int *)calloc((size_t)(w * h), sizeof(int));
    memset(&win, 0, sizeof(win));
    memset(&layer, 0, sizeof(layer));
    win.WLayer = &layer; /* a layer with no ClipRects: only InstallClipRegion looks at it until gf_planar */
    memset(&scr, 0, sizeof(scr));
    memset(&rport, 0, sizeof(rport));
    memset(&bm, 0, sizeof(bm));
    memset(&font, 0, sizeof(font));
    memset(&dinfo, 0, sizeof(dinfo));
    font.tf_XSize = (UWORD)cw;
    font.tf_YSize = (UWORD)ch;
    font.tf_Baseline = (UWORD)base;
    pens[TEXTPEN] = 1;
    pens[BACKGROUNDPEN] = 0;
    dinfo.dri_Pens = pens;
    scr.ViewPort.ColorMap = &cmap;
    scr.RastPort.BitMap = &bm;
    rport.BitMap = &bm;
    rport.Font = &font;
    rport.DrawMode = JAM2;
    rport.Mask = 0xFF;
    win.Width = (WORD)w;
    win.Height = (WORD)h;
    bleft = btop = bright = bbottom = 0;
    win.RPort = &rport;
    win.WScreen = &scr;
    gfxbase.LibNode.lib_Version = 40;
    memset(&view, 0, sizeof(view));
    view.DyOffset = 44;
    gfxbase.ActiView = &view;
    GfxBase = &gfxbase;
    gf_beam = 0;
    gf_n = 0;
    truecolor = 0;
    npal = 0;
    gf_pens_held = 0;
    pool_n = 0;
}

void gf_palette(const unsigned long *rgb, int n)
{
    int i;
    npal = n;
    for (i = 0; i < n; i++)
        fpal[i] = rgb[i];
}

void gf_freepens(int first, int n)
{
    int i;
    pool_first = first;
    pool_n = n;
    for (i = 0; i < 256; i++)
        pool_ref[i] = 0;
}

void gf_truecolor(int on) { truecolor = on; }

int gf_no_back;
VOID FreeBitMap(struct BitMap *b);

void gf_close(void)
{
    installed_rgn = 0;
    if (back_on)
        FreeBitMap(&back);
    free(pmem);
    pmem = 0;
    pdepth = 0;
    gf_no_back = 0;
    gf_outline(0, 0, 0);
    free(canvas);
    free(bgc);
    canvas = bgc = 0;
}

/* the glyph rows of the planar tests' font: a pattern of the code, nothing for a blank */
static UBYTE glyph_row(int c, int k) { return c == ' ' ? 0 : (UBYTE)((c * 37) ^ (k * 0x55) ^ (c >> 1) ^ 0x81); }

void gf_planar(int depth, int left, int top)
{
    int p, c, k;
    pdepth = depth;
    pleft = left;
    ptop = top;
    pbpr = ((left + W + 63) / 64) * 8; /* AGA rows: a multiple of 8 bytes */
    prows = top + H;
    pstride = pbpr * (prows + GF_GUARD_ROWS);
    pmem = (UBYTE *)calloc((size_t)(pstride * depth), 1);
    bm.BytesPerRow = (UWORD)pbpr;
    bm.Rows = (UWORD)prows;
    bm.Depth = (UBYTE)depth;
    for (p = 0; p < depth; p++) {
        bm.Planes[p] = pmem + p * pstride;
        memset(bm.Planes[p] + pbpr * prows, GF_GUARD, (size_t)(pbpr * GF_GUARD_ROWS));
    }
    waitblit_dy = 0;
    win.LeftEdge = (WORD)left;
    win.TopEdge = (WORD)top;
    memset(&layer, 0, sizeof(layer));
    memset(&clip, 0, sizeof(clip));
    memset(&clip2, 0, sizeof(clip2));
    clip.bounds.MinX = (WORD)left;
    clip.bounds.MinY = (WORD)top;
    clip.bounds.MaxX = (WORD)(left + W - 1);
    clip.bounds.MaxY = (WORD)(top + H - 1);
    layer.ClipRect = &clip;
    layer.bounds = clip.bounds;
    win.WLayer = &layer;
    for (c = 0; c < 256; c++) {
        floc[c] = ((ULONG)(c * 8) << 16) | 8;
        for (k = 0; k < 8; k++)
            fdata[k * 256 + c] = glyph_row(c, k);
    }
    font.tf_CharData = fdata;
    font.tf_CharLoc = floc;
    font.tf_Modulo = 256;
    font.tf_LoChar = 0;
    font.tf_HiChar = 255;
}

int gf_guard_hits(void)
{
    int p, i, n = 0;
    for (p = 0; pmem && p < pdepth; p++)
        for (i = 0; i < pbpr * GF_GUARD_ROWS; i++)
            n += bm.Planes[p][pbpr * prows + i] != GF_GUARD;
    return n;
}

void gf_move_at_waitblit(int dy, int nth)
{
    waitblit_dy = dy;
    waitblit_nth = nth;
}

void gf_cover(int on) { clip.Next = on ? &clip2 : 0; }

static int ppen(long x, long y);

static int in_border(long x, long y) { return x < bleft || y < btop || x >= W - bright || y >= H - bbottom; }

void gf_borders(int l, int t, int r, int b)
{
    long x, y;
    int p;
    bleft = l;
    btop = t;
    bright = r;
    bbottom = b;
    win.BorderLeft = (BYTE)l;
    win.BorderTop = (BYTE)t;
    win.BorderRight = (BYTE)r;
    win.BorderBottom = (BYTE)b;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            if (in_border(x, y)) {
                canvas[y * W + x] = GF_BORDER;
                for (p = 0; p < pdepth; p++)
                    bm.Planes[p][(ptop + y) * pbpr + ((pleft + x) >> 3)] |= (UBYTE)(0x80 >> ((pleft + x) & 7));
            }
}

int gf_border_hits(void)
{
    long x, y;
    int n = 0;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            if (in_border(x, y) && (canvas[y * W + x] != GF_BORDER || (pdepth && ppen(x, y) != (1 << pdepth) - 1)))
                n++;
    return n;
}

/* window pixel (x, y) of the planes: its pen, and setting it under the write mask */
static int ppen(long x, long y)
{
    long sx = pleft + x, sy = ptop + y;
    int p, v = 0;
    for (p = 0; p < pdepth; p++)
        v |= ((bm.Planes[p][sy * pbpr + (sx >> 3)] >> (7 - (sx & 7))) & 1) << p;
    return v;
}

/* a one-plane scratch bitmap of the renderer's (a run or a cell drawn for WriteLUTPixelArray, W-T13) */
static int scratch_plane(const struct RastPort *rp)
{
    return rp && rp->BitMap && rp->BitMap != &bm && !(back_on && rp->BitMap == &back) && rp->BitMap->Depth == 1;
}

static void pset(struct RastPort *rp, long x, long y, int pen, int flip)
{
    long sx = pleft + x, sy = ptop + y;
    int p;
    if (scratch_plane(rp)) {
        UBYTE *b;
        if (x < 0 || y < 0 || x >= rp->BitMap->BytesPerRow * 8 || y >= rp->BitMap->Rows)
            return;
        b = (UBYTE *)rp->BitMap->Planes[0] + y * rp->BitMap->BytesPerRow + (x >> 3);
        if (flip)
            *b ^= (UBYTE)(0x80 >> (x & 7));
        else if (pen & 1)
            *b |= (UBYTE)(0x80 >> (x & 7));
        else
            *b &= (UBYTE)~(0x80 >> (x & 7));
        return;
    }
    if (!pdepth || rp->BitMap != &bm || x < 0 || y < 0 || x >= W || y >= H)
        return;
    for (p = 0; p < pdepth; p++) {
        UBYTE *b = &bm.Planes[p][sy * pbpr + (sx >> 3)], m = (UBYTE)(0x80 >> (sx & 7));
        if (!((rp->Mask >> p) & 1))
            continue;
        if (flip)
            *b ^= m;
        else if ((pen >> p) & 1)
            *b |= m;
        else
            *b &= (UBYTE)~m;
    }
}

struct Window *gf_window(void) { return &win; }
struct TextFont *gf_font(void) { return &font; }

int gf_pixel(int x, int y)
{
    if (pdepth)
        return x >= 0 && y >= 0 && x < W && y < H ? ppen(x, y) : -1;
    return x >= 0 && y >= 0 && x < W && y < H ? canvas[y * W + x] : -1;
}

int gf_bg(int x, int y)
{
    if (x < 0 || y < 0 || x >= W || y >= H)
        return -1;
    return pdepth ? ppen(x, y) : bgc[y * W + x];
}

int gf_bgpen(int col, int row)
{
    return col >= 0 && row >= 0 && col * cw_px < W && row * ch_px < H ? bgc[row * ch_px * W + col * cw_px] : -1;
}

char gf_cell(int col, int row)
{
    int v = gf_pixel(col * cw_px, row * ch_px);
    return v > 32 && v < 256 ? (char)v : ' ';
}

const char *gf_screen(void)
{
    static char buf[1024];
    int r, c, n = 0, rows = H / ch_px, cols = W / cw_px;
    for (r = 0; r < rows; r++) {
        for (c = 0; c < cols; c++)
            buf[n++] = gf_cell(c, r);
        buf[n++] = r + 1 < rows ? '|' : 0;
    }
    return buf;
}

void gf_clear_log(void) { gf_n = 0; }

int gf_count(enum gf_kind k)
{
    int i, n = 0;
    for (i = 0; i < gf_n; i++)
        n += gf_log[i].kind == k;
    return n;
}

const gf_call *gf_find(enum gf_kind k, int nth)
{
    int i;
    for (i = 0; i < gf_n; i++)
        if (gf_log[i].kind == k && !nth--)
            return &gf_log[i];
    return 0;
}

/* the pen under the pixels: a fill's, or the background pen of the Text that drew them */
static void paint_bg(struct RastPort *rp, long x0, long y0, long x1, long y1, int pen)
{
    int *bgc = bgc_of(rp);
    long x, y;
    for (y = y0; bgc && y <= y1; y++)
        for (x = x0; x <= x1; x++)
            if (x >= 0 && y >= 0 && x < W && y < H)
                bgc[y * W + x] = pen;
}

static void paint(struct RastPort *rp, long x0, long y0, long x1, long y1, int v, int flip)
{
    int *canvas = canvas_of(rp);
    long x, y;
    for (y = y0; canvas && y <= y1; y++)
        for (x = x0; x <= x1; x++)
            if (x >= 0 && y >= 0 && x < W && y < H)
                canvas[y * W + x] = flip ? canvas[y * W + x] ^ GF_FLIP : v;
}

/* ---- graphics.library ---------------------------------------------------- */

VOID Move(struct RastPort *rp, LONG x, LONG y)
{
    rec(GF_MOVE, x, y, 0, 0);
    rp->cp_x = (WORD)x;
    rp->cp_y = (WORD)y;
}

LONG Text(struct RastPort *rp, CONST_STRPTR s, ULONG n)
{
    ULONG i;
    long x = rp->cp_x, y = rp->cp_y - rp->Font->tf_Baseline;
    gf_call *g = rec(GF_TEXT, x, y, (long)n, 0);
    for (i = 0; i < n && i < sizeof(g->str) - 1; i++)
        g->str[i] = s[i];
    if (rp->BitMap && rp->BitMap != &bm && !(back_on && rp->BitMap == &back) && rp->BitMap->Depth == 1) {
        /* a one-plane scratch bitmap of the renderer's (a run drawn for WriteLUTPixelArray, W-T13): every
         * non-blank character a solid cell of pen 1 -- no glyph data here -- and, in JAM2, a blank a cell of
         * pen 0 */
        for (i = 0; i < n; i++, x += rp->Font->tf_XSize) {
            long gx, gy;
            if (s[i] == ' ' && rp->DrawMode == JAM1)
                continue;
            for (gy = 0; gy < rp->Font->tf_YSize; gy++)
                for (gx = 0; gx < rp->Font->tf_XSize; gx++) {
                    UBYTE *pl = (UBYTE *)rp->BitMap->Planes[0] + (y + gy) * rp->BitMap->BytesPerRow +
                                ((x + gx) >> 3);
                    UBYTE bit = (UBYTE)(0x80 >> ((x + gx) & 7));
                    if (s[i] != ' ' && (rp->FgPen & 1))
                        *pl |= bit;
                    else if (rp->DrawMode != JAM1)
                        *pl &= (UBYTE)~bit;
                }
        }
        rp->cp_x = (WORD)x;
        return 0;
    }
    for (i = 0; i < n; i++, x += rp->Font->tf_XSize)
    {
        long gx, gy;
        for (gy = 0; pdepth && gy < rp->Font->tf_YSize; gy++)
            for (gx = 0; gx < 8; gx++) {
                if ((glyph_row((unsigned char)s[i], (int)gy) >> (7 - gx)) & 1)
                    pset(rp, x + gx, y + gy, rp->FgPen, 0);
                else if (rp->DrawMode != JAM1)
                    pset(rp, x + gx, y + gy, rp->BgPen, 0);
            }
        paint(rp, x, y, x + rp->Font->tf_XSize - 1, y + rp->Font->tf_YSize - 1, (unsigned char)s[i], 0);
        if (rp->DrawMode != JAM1)
            paint_bg(rp, x, y, x + rp->Font->tf_XSize - 1, y + rp->Font->tf_YSize - 1, rp->BgPen);
    }
    rp->cp_x = (WORD)x;
    return 0;
}

VOID SetAPen(struct RastPort *rp, ULONG pen) { rp->FgPen = (UBYTE)pen; }
VOID SetBPen(struct RastPort *rp, ULONG pen) { rp->BgPen = (UBYTE)pen; }
VOID SetDrMd(struct RastPort *rp, ULONG m) { rp->DrawMode = (UBYTE)m; }
VOID SetABPenDrMd(struct RastPort *rp, ULONG a, ULONG b, ULONG m)
{
    rp->FgPen = (UBYTE)a;
    rp->BgPen = (UBYTE)b;
    rp->DrawMode = (UBYTE)m;
}
ULONG SetWriteMask(struct RastPort *rp, ULONG m)
{
    rp->Mask = (UBYTE)m;
    return 1;
}
LONG SetFont(struct RastPort *rp, struct TextFont *f)
{
    rp->Font = f;
    return 0;
}
ULONG SetSoftStyle(struct RastPort *rp, ULONG style, ULONG enable)
{
    (void)rp;
    (void)enable;
    return style;
}
VOID SetAfPt(struct RastPort *rp, UWORD *p, BYTE n) { (void)rp; (void)p; (void)n; }

VOID RectFill(struct RastPort *rp, LONG x0, LONG y0, LONG x1, LONG y1)
{
    long x, y;
    rec(GF_RECT, x0, y0, x1, y1);
    for (y = y0; (pdepth || scratch_plane(rp)) && y <= y1; y++)
        for (x = x0; x <= x1; x++)
            pset(rp, x, y, rp->FgPen, rp->DrawMode & COMPLEMENT);
    paint(rp, x0, y0, x1, y1, GF_FILL | rp->FgPen, rp->DrawMode & COMPLEMENT);
    if (!(rp->DrawMode & COMPLEMENT))
        paint_bg(rp, x0, y0, x1, y1, rp->FgPen);
}

VOID ScrollRaster(struct RastPort *rp, LONG dx, LONG dy, LONG x0, LONG y0, LONG x1, LONG y1)
{
    long x, y;
    rec(GF_SCROLL, dx, dy, y0, y1);
    /* dy > 0: the contents move up by dy, the rows below are vacated in the background pen */
    if (dx || canvas_of(rp) != canvas)
        abort(); /* the renderer scrolls rows only, and the window's */
    if (pdepth) {
        /* the planes' pixels move the same way, the vacated rows in the background pen */
        if (dy > 0) {
            for (y = y0; y <= y1; y++)
                for (x = x0; x <= x1; x++)
                    pset(rp, x, y, y + dy <= y1 ? ppen(x, y + dy) : rp->BgPen, 0);
        } else if (dy < 0) {
            for (y = y1; y >= y0; y--)
                for (x = x0; x <= x1; x++)
                    pset(rp, x, y, y + dy >= y0 ? ppen(x, y + dy) : rp->BgPen, 0);
        }
    }
    if (dy > 0) {
        for (y = y0; y <= y1; y++)
            for (x = x0; x <= x1; x++)
            {
                canvas[y * W + x] = y + dy <= y1 ? canvas[(y + dy) * W + x] : GF_FILL | rp->BgPen;
                bgc[y * W + x] = y + dy <= y1 ? bgc[(y + dy) * W + x] : rp->BgPen;
            }
    } else if (dy < 0) {
        for (y = y1; y >= y0; y--)
            for (x = x0; x <= x1; x++)
            {
                canvas[y * W + x] = y + dy >= y0 ? canvas[(y + dy) * W + x] : GF_FILL | rp->BgPen;
                bgc[y * W + x] = y + dy >= y0 ? bgc[(y + dy) * W + x] : rp->BgPen;
            }
    }
}

static UBYTE blt_buf[640 * 400];
/* On the planar screen (screen coordinates): minterm 0xC0 copies source to destination, 0x00 clears and
 * 0xFF sets, in the planes of `mask`; the log keeps the destination rectangle (a, b, c, d = x0, y0, x1, y1)
 * so a test sees where a direct blit landed. Any other bitmap: only logged. */
LONG BltBitMap(CONST struct BitMap *s, LONG sx, LONG sy, struct BitMap *d, LONG dx, LONG dy, LONG w, LONG h,
               ULONG mt, ULONG mask, PLANEPTR tmp)
{
    long i, j;
    int p;
    (void)tmp;
    rec(GF_BLT, dx, dy, dx + w - 1, dy + h - 1);
    if (!pdepth || s != &bm || d != &bm || (mt != 0xC0 && mt != 0x00 && mt != 0xFF))
        return 0;
    for (p = 0; p < pdepth; p++) {
        UBYTE *buf = blt_buf;
        if (!((mask >> p) & 1) || w * h > (long)sizeof(blt_buf))
            continue;
        for (j = 0; j < h; j++)
            for (i = 0; i < w; i++) {
                long x = sx + i, y = sy + j;
                buf[j * w + i] = (UBYTE)(mt == 0xC0 ? (x >= 0 && y >= 0 && x < pbpr * 8 && y < prows
                                                           ? (bm.Planes[p][y * pbpr + (x >> 3)] >> (7 - (x & 7))) & 1
                                                           : 0)
                                                    : mt == 0xFF);
            }
        for (j = 0; j < h; j++)
            for (i = 0; i < w; i++) {
                long x = dx + i, y = dy + j;
                if (x < 0 || y < 0 || x >= pbpr * 8 || y >= prows)
                    continue;
                if (buf[j * w + i])
                    bm.Planes[p][y * pbpr + (x >> 3)] |= (UBYTE)(0x80 >> (x & 7));
                else
                    bm.Planes[p][y * pbpr + (x >> 3)] &= (UBYTE)~(0x80 >> (x & 7));
            }
    }
    return 0;
}

VOID BltTemplate(CONST PLANEPTR src, LONG sx, LONG sm, struct RastPort *rp, LONG x, LONG y, LONG w, LONG h)
{
    long i, j;
    rec(GF_OTHER, x, y, w, h);
    /* the planes: the template's set bits in the A pen, the rest in the B pen under JAM2 */
    for (j = 0; pdepth && j < h; j++)
        for (i = 0; i < w; i++) {
            long b = sx + i;
            if ((src[j * sm + (b >> 3)] >> (7 - (b & 7))) & 1)
                pset(rp, x + i, y + j, rp->FgPen, 0);
            else if (rp->DrawMode == JAM2)
                pset(rp, x + i, y + j, rp->BgPen, 0);
        }
    paint(rp, x, y, x + w - 1, y + h - 1, '?', 0); /* a template glyph: some glyph, not a code */
}

ULONG GetBitMapAttr(CONST struct BitMap *b, ULONG a)
{
    (void)b;
    if (pdepth)
        return a == BMA_DEPTH ? (ULONG)pdepth : a == BMA_FLAGS ? BMF_STANDARD : 0;
    return a == BMA_DEPTH ? (truecolor ? 24 : 8) : 0; /* 8 bits, not BMF_STANDARD: the chunky path, no planar tricks */
}

VOID WaitBlit(VOID)
{
    /* Intuition's input task runs ahead of the handler: the window's TopEdge changes while the handler
     * holds the layer lock (gf_move_at_waitblit) */
    if (waitblit_dy && --waitblit_nth <= 0) {
        win.TopEdge = (WORD)(win.TopEdge + waitblit_dy);
        waitblit_dy = 0;
        gf_waitblit_moves++;
    }
}
VOID Draw(struct RastPort *rp, LONG x, LONG y)
{
    long n, i, dx = x - rp->cp_x, dy = y - rp->cp_y;
    rec(GF_OTHER, x, y, 0, 0);
    n = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    for (i = 0; (pdepth || scratch_plane(rp)) && i <= n; i++)
        pset(rp, rp->cp_x + (n ? dx * i / n : 0), rp->cp_y + (n ? dy * i / n : 0), rp->FgPen, 0);
    rp->cp_x = (WORD)x;
    rp->cp_y = (WORD)y;
}
VOID WaitTOF(VOID)
{
    rec(GF_TOF, 0, 0, 0, 0);
    gf_beam = 0;
}
ULONG VBeamPos(VOID) { return (ULONG)gf_beam; }
LONG WritePixel(struct RastPort *rp, LONG x, LONG y) { (void)rp; rec(GF_OTHER, x, y, 0, 0); return 0; }
struct BitMap *AllocBitMap(ULONG sx, ULONG sy, ULONG d, ULONG f, CONST struct BitMap *fr)
{
    (void)f;
    if (!fr && d == 1) {
        /* a one-plane scratch bitmap of the renderer's (a double-size row's glyph): real, cleared planes that
         * BltTemplate can read; nothing drawn into it reaches the window's canvas (canvas_of) */
        struct BitMap *s = (struct BitMap *)calloc(1, sizeof(struct BitMap));
        s->BytesPerRow = (UWORD)(((sx + 15) >> 4) << 1);
        s->Rows = (UWORD)sy;
        s->Depth = 1;
        s->Planes[0] = (PLANEPTR)calloc((unsigned long)s->BytesPerRow * sy, 1);
        return s;
    }
    if (fr != &bm || (long)sx < W || (long)sy < H || back_on || gf_no_back)
        return 0; /* the renderer's other scratch bitmaps (image rows) are not drawn here */
    back_on = 1;
    bcanvas = (int *)calloc((size_t)(W * H), sizeof(int));
    bbgc = (int *)calloc((size_t)(W * H), sizeof(int));
    memset(&back, 0, sizeof(back));
    rec(GF_ALLOC, (long)sx, (long)sy, 0, 0);
    return &back;
}
VOID FreeBitMap(struct BitMap *b)
{
    if (b == &back && back_on) {
        back_on = 0;
        free(bcanvas);
        free(bbgc);
        bcanvas = bbgc = 0;
    } else if (b && b != &back && b != &bm) {
        free(b->Planes[0]);
        free(b);
    }
}
VOID BltBitMapRastPort(CONST struct BitMap *s, LONG sx, LONG sy, struct RastPort *rp, LONG dx, LONG dy, LONG w,
                       LONG h, ULONG mt)
{
    long x, y;
    int *src = s == &back && back_on ? bcanvas : canvas, *sbg = s == &back && back_on ? bbgc : bgc;
    int *dst = canvas_of(rp), *dbg = bgc_of(rp);
    rec(GF_BLT, dx, dy, w, h);
    if (mt != 0xC0)
        abort(); /* a plain copy is all the renderer asks for */
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            if (sx + x < W && sy + y < H && dx + x < W && dy + y < H) {
                dst[(dy + y) * W + dx + x] = src[(sy + y) * W + sx + x];
                dbg[(dy + y) * W + dx + x] = sbg[(sy + y) * W + sx + x];
            }
}
VOID SetRast(struct RastPort *rp, ULONG pen)
{
    paint(rp, 0, 0, W - 1, H - 1, GF_FILL | (int)pen, 0);
    paint_bg(rp, 0, 0, W - 1, H - 1, (int)pen);
}
VOID InitRastPort(struct RastPort *rp)
{
    memset(rp, 0, sizeof(*rp));
    rp->Mask = 0xFF;
    rp->FgPen = 0xFF;
    rp->DrawMode = JAM2;
}
VOID BitMapScale(struct BitScaleArgs *a) { (void)a; }
LONG WritePixelArray8(struct RastPort *rp, ULONG a, ULONG b, ULONG c, ULONG d, UBYTE *p, struct RastPort *t)
{
    (void)rp; (void)a; (void)b; (void)c; (void)d; (void)p; (void)t;
    return 0;
}
unsigned long gf_chunky_hash = 2166136261UL;
int gf_chunky_n;
static void chunky_fnv(unsigned long v)
{
    gf_chunky_hash = ((gf_chunky_hash ^ (v & 0xFFUL)) * 16777619UL) & 0xFFFFFFFFUL;
}
VOID WriteChunkyPixels(struct RastPort *rp, ULONG a, ULONG b, ULONG c, ULONG d, UBYTE *p, LONG m)
{
    ULONG x, y;
    (void)rp;
    gf_chunky_n++;
    chunky_fnv(a); chunky_fnv(a >> 8); chunky_fnv(b); chunky_fnv(b >> 8);
    chunky_fnv(c); chunky_fnv(c >> 8); chunky_fnv(d); chunky_fnv(d >> 8);
    for (y = 0; y <= d - b; y++)
        for (x = 0; x <= c - a; x++)
            chunky_fnv(p[y * (ULONG)m + x]); /* the row's w bytes only: the padding to 16 is not the picture */
    /* a planar window: the pens reach its planes under the write mask, as the library writes them */
    for (y = 0; pdepth && y <= d - b; y++)
        for (x = 0; x <= c - a; x++)
            pset(rp, (long)(a + x), (long)(b + y), p[y * (ULONG)m + x], 0);
}
ULONG ObtainPen(struct ColorMap *cm, ULONG n, ULONG r, ULONG g, ULONG b, LONG f)
{
    (void)cm; (void)r; (void)g; (void)b; (void)f;
    if (truecolor == 2 && n == (ULONG)-1)
        return (ULONG)-1; /* a used-up colour map: no pen of one's own */
    return n == (ULONG)-1 ? 9 : n;
}
LONG FindColor(struct ColorMap *cm, ULONG r, ULONG g, ULONG b, LONG max)
{
    (void)cm; (void)r; (void)g; (void)b; (void)max;
    return 0; /* no host test reads a found pen's colour */
}
LONG ObtainBestPenA(struct ColorMap *cm, ULONG r, ULONG g, ULONG b, CONST struct TagItem *t)
{
    (void)cm;
    if (truecolor == 2) {
        /* a used-up map still has entries: exact finds none, not exact the nearest (pen 7) */
        for (; t && t->ti_Tag != TAG_DONE; t++)
            if (t->ti_Tag == OBP_FailIfBad && t->ti_Data)
                return -1;
        gf_pens_held++;
        return 7;
    }
    if (truecolor)
        return -1; /* every pen taken */
    if (npal) {
        /* a full map: exact (OBP_FailIfBad) is an entry of that colour or nothing; else the nearest entry by
         * plain RGB distance, as the rig's Workbench drew the light cube colours in its grey pen 6 */
        unsigned long want = ((r >> 24) << 16) | ((g >> 24) << 8) | (b >> 24);
        int i, k = 0, exact = 0;
        long bd = -1;
        for (; t && t->ti_Tag != TAG_DONE; t++)
            if (t->ti_Tag == OBP_FailIfBad && t->ti_Data)
                exact = 1;
        for (i = 0; i < npal; i++) {
            long dr, dg, db, d;
            if (pool_n && i >= pool_first && i < pool_first + pool_n && !pool_ref[i])
                continue; /* a free entry shows nothing yet */
            dr = (long)((fpal[i] >> 16) & 255) - (long)((want >> 16) & 255);
            dg = (long)((fpal[i] >> 8) & 255) - (long)((want >> 8) & 255);
            db = (long)(fpal[i] & 255) - (long)(want & 255);
            d = dr * dr + dg * dg + db * db;
            if (bd < 0 || d < bd) {
                bd = d;
                k = i;
            }
        }
        if (exact && bd) {
            for (i = pool_first; pool_n && i < pool_first + pool_n; i++)
                if (!pool_ref[i]) { /* a free entry takes the colour */
                    fpal[i] = want;
                    pool_ref[i] = 1;
                    gf_pens_held++;
                    return i;
                }
            return -1;
        }
        if (pool_n && k >= pool_first && k < pool_first + pool_n)
            pool_ref[k]++;
        gf_pens_held++;
        return k;
    }
    /* a pen per colour (channels quartered), so a test can tell colours apart by their pen */
    return 8 + (LONG)(((r >> 30) << 4) | ((g >> 30) << 2) | (b >> 30));
}
VOID ReleasePen(struct ColorMap *cm, ULONG n)
{
    (void)cm;
    if (npal)
        gf_pens_held--;
    if (pool_n && n < 256 && (int)n >= pool_first && (int)n < pool_first + pool_n && pool_ref[n])
        pool_ref[n]--;
}
VOID SetRGB32(struct ViewPort *vp, ULONG n, ULONG r, ULONG g, ULONG b)
{
    (void)vp; (void)r; (void)g; (void)b;
    rec(GF_SETRGB, (long)n, 0, 0, 0);
}
VOID GetRGB32(CONST struct ColorMap *cm, ULONG first, ULONG n, ULONG *t)
{
    ULONG i;
    (void)cm;
    for (i = 0; i < n; i++) {
        unsigned long c = npal && first + i < (ULONG)npal ? fpal[first + i] : 0;
        t[i * 3] = ((c >> 16) & 255) * 0x01010101UL;
        t[i * 3 + 1] = ((c >> 8) & 255) * 0x01010101UL;
        t[i * 3 + 2] = (c & 255) * 0x01010101UL;
    }
}
WORD TextLength(struct RastPort *rp, CONST_STRPTR s, ULONG n)
{
    (void)s;
    return (WORD)(n * rp->Font->tf_XSize);
}

/* ---- intuition, layers, exec, timer: the little the renderer asks ------------ */

struct DrawInfo *GetScreenDrawInfo(struct Screen *s) { (void)s; return &dinfo; }
VOID FreeScreenDrawInfo(struct Screen *s, struct DrawInfo *d) { (void)s; (void)d; }
VOID LockLayer(LONG dummy, struct Layer *l) { (void)dummy; (void)l; }
/* Clip regions (NS1.2): a Region here is one rectangle (its Bounds); InstallClipRegion records the
 * installed one for gf_clip and returns the previous. */
struct Region *NewRegion(void)
{
    n_regions++;
    return calloc(1, sizeof(struct Region));
}
BOOL OrRectRegion(struct Region *rg, CONST struct Rectangle *rc)
{
    rg->bounds = *rc;
    return TRUE;
}
VOID DisposeRegion(struct Region *rg)
{
    n_regions--;
    free(rg);
}
struct Region *InstallClipRegion(struct Layer *l, CONST struct Region *rg)
{
    struct Region *old = installed_rgn;
    (void)l;
    installed_rgn = (struct Region *)rg;
    return old;
}
int gf_clip(int *x0, int *y0, int *x1, int *y1)
{
    if (!installed_rgn)
        return 0;
    *x0 = installed_rgn->bounds.MinX;
    *y0 = installed_rgn->bounds.MinY;
    *x1 = installed_rgn->bounds.MaxX;
    *y1 = installed_rgn->bounds.MaxY;
    return 1;
}
int gf_regions(void) { return n_regions; }
VOID UnlockLayer(struct Layer *l) { (void)l; }
struct Library *OpenLibrary(CONST_STRPTR n, ULONG v)
{
    (void)v;
    /* diskfont is there, as on any installed system: vtwin_attach's once-per-process probe must not
     * print its "missing" line into the first test's grid */
    if (!strcmp((const char *)n, "diskfont.library"))
        return &diskfont_lib;
    return truecolor && !strcmp((const char *)n, "cybergraphics.library") ? &cgx_lib : 0;
}
VOID CloseLibrary(struct Library *l) { (void)l; }
APTR AllocVec(ULONG n, ULONG req) { (void)req; return calloc(1, n ? n : 1); }
VOID FreeVec(APTR p) { free(p); }
VOID Forbid(VOID) {}
VOID Permit(VOID) {}
VOID InitSemaphore(struct SignalSemaphore *s) { (void)s; }
VOID ObtainSemaphore(struct SignalSemaphore *s) { (void)s; }
VOID ReleaseSemaphore(struct SignalSemaphore *s) { (void)s; }
ULONG TypeOfMem(CONST_APTR a)
{
    return pmem && (const UBYTE *)a >= pmem && (const UBYTE *)a < pmem + pstride * pdepth ? MEMF_CHIP : 0;
}
ULONG ReadEClock(struct EClockVal *e) { (void)e; return 0; }

/* cybergraphics (declared in amiga_render.c; VR_HOST_TEST turns the vbcc inline into a plain call) */
LONG vr_cgx_write_lut(struct Library *l, APTR src, UWORD sx, UWORD sy, UWORD smod, struct RastPort *rp, APTR ctab,
                      UWORD dx, UWORD dy, UWORD w, UWORD h, UBYTE fmt)
{
    const UBYTE *p = (const UBYTE *)src;
    const ULONG *ct = (const ULONG *)ctab;
    long x, y;
    (void)l; (void)fmt;
    rec(GF_CGXLUT, dx, dy, w, h);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            paint(rp, dx + x, dy + y, dx + x, dy + y, GF_CGX | (int)(ct[p[(sy + y) * smod + sx + x]] & 0xFFFFFF), 0);
    return 0;
}
LONG vr_cgx_write_pixels(struct Library *l, APTR src, UWORD sx, UWORD sy, UWORD smod, struct RastPort *rp, UWORD dx,
                         UWORD dy, UWORD w, UWORD h, UBYTE fmt)
{
    const UBYTE *p = (const UBYTE *)src;
    long x, y;
    (void)l;
    rec(GF_CGXPIX, dx, dy, w, h);
    gf_lastpix.src = src; gf_lastpix.sx = sx; gf_lastpix.sy = sy; gf_lastpix.smod = smod; gf_lastpix.ga = fmt;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            const UBYTE *s = p + (long)(sy + y) * smod + (long)(sx + x) * 4;
            paint(rp, dx + x, dy + y, dx + x, dy + y, GF_CGX | (s[0] << 16) | (s[1] << 8) | s[2], 0);
        }
    return 0;
}
ULONG vr_cgx_write_alpha(struct Library *l, APTR src, UWORD sx, UWORD sy, UWORD smod, struct RastPort *rp, UWORD dx,
                         UWORD dy, UWORD w, UWORD h, ULONG ga)
{
    const UBYTE *p = (const UBYTE *)src;
    int *canvas = canvas_of(rp);
    long x, y, c;
    (void)l;
    rec(GF_CGXALPHA, dx, dy, w, h);
    gf_lastpix.src = src; gf_lastpix.sx = sx; gf_lastpix.sy = sy; gf_lastpix.smod = smod; gf_lastpix.ga = ga;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            const UBYTE *s = p + (long)(sy + y) * smod + (long)(sx + x) * 4; /* A R G B */
            int d = canvas && dx + x < W && dy + y < H ? canvas[(dy + y) * W + dx + x] : 0, v = 0;
            for (c = 0; c < 3; c++) {
                int dc = d & GF_CGX ? (d >> (16 - 8 * c)) & 255 : 0;
                v |= ((s[1 + c] * s[0] + dc * (255 - s[0])) / 255) << (16 - 8 * c);
            }
            paint(rp, dx + x, dy + y, dx + x, dy + y, GF_CGX | v, 0);
        }
    return 0;
}
/* ReadPixelArray: the canvas pixels of the rectangle as R G B A bytes (a GF_CGX pixel gives its colour, any other
 * pixel, glyph codes and untouched ones, reads as black, as the alpha fake treats them). */
LONG vr_cgx_read_pixels(struct Library *l, struct RastPort *rp, UWORD sx, UWORD sy, APTR dst, UWORD dx, UWORD dy,
                        UWORD dmod, UWORD w, UWORD h, UBYTE fmt)
{
    UBYTE *p = (UBYTE *)dst;
    int *canvas = canvas_of(rp);
    long x, y;
    (void)l; (void)fmt;
    rec(GF_CGXREAD, sx, sy, w, h);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            UBYTE *d = p + (long)(dy + y) * dmod + (long)(dx + x) * 4;
            int v = canvas && sx + x < W && sy + y < H ? canvas[(sy + y) * W + sx + x] : 0;
            if (!(v & GF_CGX))
                v = 0;
            d[0] = (UBYTE)(v >> 16); d[1] = (UBYTE)(v >> 8); d[2] = (UBYTE)v; d[3] = 255;
        }
    return 0;
}
int vr_cgx_has_alpha(struct Library *l) { (void)l; return cgx_alpha_real; }
ULONG vr_cgx_fill(struct Library *l, struct RastPort *rp, UWORD x, UWORD y, UWORD w, UWORD h, ULONG argb)
{
    (void)l;
    rec(GF_CGXFILL, x, y, w, h);
    paint(rp, x, y, x + w - 1, y + h - 1, GF_CGX | (int)(argb & 0xFFFFFF), 0);
    paint_bg(rp, x, y, x + w - 1, y + h - 1, GF_CGX | (int)(argb & 0xFFFFFF));
    return 0;
}

/* the outline font (render/outline.c): no outline font is ever open in these tests */
void vo_set_cell(vo_font *f, WORD cw, WORD ch, WORD base) { (void)f; (void)cw; (void)ch; (void)base; }
static const UBYTE *vo_fake_mask, *vo_fake_cov;
static WORD vo_fake_bpr;
void gf_outline(const UBYTE *mask, WORD bpr, const UBYTE *cov)
{
    vo_fake_mask = mask;
    vo_fake_bpr = bpr;
    vo_fake_cov = cov;
}
const UBYTE *vo_glyph(vo_font *f, ULONG cp, int cells, WORD *bpr)
{
    (void)f; (void)cp; (void)cells;
    *bpr = vo_fake_bpr;
    return vo_fake_mask;
}
const UBYTE *vo_coverage(const vo_font *f, const UBYTE *mask)
{
    (void)f;
    return mask && mask == vo_fake_mask ? vo_fake_cov : 0;
}
const UBYTE *vo_mark(vo_font *f, ULONG cp, int cells, WORD *bpr) { (void)f; (void)cp; (void)cells; (void)bpr; return 0; }
