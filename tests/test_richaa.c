/* RL20 rich Patina UI box corners (patina/richaa_core.c): reachability through rich_corners, the mix per pixel, the
 * depth and size fallbacks. The glue (patina/gui.c fill_round) hands rich_corners the same put callback shape. */
#include <stdio.h>
#include <string.h>
#include "harness.h"
#include "../patina/richaa_core.h"

typedef struct fb {
    unsigned long px[32 * 32];
} fb;

static void put(void *ctx, int x, int y, unsigned long rgb, unsigned long fg, unsigned long bg)
{
    (void)fg;
    (void)bg;
    ((fb *)ctx)->px[y * 32 + x] = rgb;
}

/* a pen screen as patina/gui.c rich_put draws it: the corner pixel's colour from raa_pen_colour */
static void put_pen(void *ctx, int x, int y, unsigned long rgb, unsigned long fg, unsigned long bg)
{
    ((fb *)ctx)->px[y * 32 + x] = raa_pen_colour(rgb, fg, bg);
}

/* PATINA-BUTTON-CORNER-AA: on the 16-colour AGA welcome the Close / Open Help corners showed accent blue. Every corner pixel
 * on a pen screen is the button face or the dialog background, never a third pen, and both show (the corner is rounded). */
static void t_pen_screen_two_pens(void)
{
    static const unsigned long face[2] = { 0x191B26UL, 0x7AA2F7UL }, ground[2] = { 0x414868UL, 0x191B26UL };
    static fb f;
    int k, i, nf, nb, other;
    for (k = 0; k < 2; k++) {
        for (i = 0; i < 32 * 32; i++)
            f.px[i] = 0xDEADBEUL;
        CHECK(rich_corners(4, 2, 3, 20, 12, face[k], ground[k], put_pen, &f) > 0);
        nf = nb = other = 0;
        for (i = 0; i < 32 * 32; i++) {
            if (f.px[i] == 0xDEADBEUL)
                continue;
            if (f.px[i] == face[k])
                nf++;
            else if (f.px[i] == ground[k])
                nb++;
            else
                other++;
        }
        CHECK_INT(other, 0);
        CHECK(nf > 0 && nb > 0);
    }
    CHECK(raa_pen_colour(0x2F344BUL, 0x191B26UL, 0x414868UL) == 0x414868UL);   /* 44% dark over slate: slate */
    CHECK(raa_pen_colour(0x25293AUL, 0x191B26UL, 0x414868UL) == 0x191B26UL);   /* 69%: dark */
}

/* PATINA-RAA-CORNER-PX: the patina-flat corner blend (roundaa_core raa_frame_corners) on a 16-pen screen. Palette as the AGA
 * welcome: pen 0 dialog ground, pen 1 button face, pen 2 accent blue sitting near their mixes. Every corner pixel is pen 0 or 1,
 * never the accent, and both show. */
static const unsigned long flat_pal[16] = { 0x414868UL, 0x191B26UL, 0x2D3350UL, 0x7AA2F7UL };
static int flat_px[24][40];
static unsigned long flat_rgb(void *ctx, int pen) { (void)ctx; return flat_pal[pen & 15]; }
static void flat_fill(void *ctx, int x0, int y0, int x1, int y1, int pen)
{
    int x, y;
    (void)ctx;
    for (y = y0 < 0 ? 0 : y0; y <= y1 && y < 24; y++)
        for (x = x0 < 0 ? 0 : x0; x <= x1 && x < 40; x++)
            flat_px[y][x] = pen;
}
static int flat_read(void *ctx, int x, int y)
{
    (void)ctx;
    return x < 0 || y < 0 || x >= 40 || y >= 24 ? -1 : flat_px[y][x];
}
static void t_flat_corner_two_pens(void)
{
    flat_state fs;
    int x, y, n0 = 0, n1 = 0, other = 0, blended = 0;
    memset(&fs, 0, sizeof fs);
    memset(flat_px, 0, sizeof flat_px);
    fs.enabled = 1; fs.pen_line = 1; fs.pen_back = 0; fs.pen_button = 1; fs.pen_text = 3;
    CHECK(raa_frame_draw(&fs, 0, 4, 4, 30, 16, 1, 0, flat_fill, flat_read, flat_rgb, 16, 0, &blended) == 1);
    CHECK(blended > 0);
    for (y = 0; y < 24; y++)
        for (x = 0; x < 40; x++) {
            int corner = (x < 9 || x >= 29) && (y < 9 || y >= 15);
            if (!corner)
                continue;
            if (flat_px[y][x] == 0)
                n0++;
            else if (flat_px[y][x] == 1)
                n1++;
            else
                other++;
        }
    CHECK_INT(other, 0);
    CHECK(n0 > 0 && n1 > 0);
}

/* RAA-CORNER-EYE: a disabled button's dim fill drawn over the enabled face (pen 3, stale) rounds its corners by the same two-pen
 * rule: every pixel of the box's corner squares is the dim pen 2 or the ground pen 0 beside it, never the stale face, and the ground
 * shows (the corners are round). */
static void t_dim_corner_two_pens(void)
{
    raa_job j;
    int x, y, n0 = 0, n2 = 0, other = 0, blended = 0;
    memset(&j, 0, sizeof j);
    memset(flat_px, 0, sizeof flat_px);
    flat_fill(0, 4, 4, 33, 19, 3);              /* the earlier enabled draw left face pixels everywhere in the box */
    flat_fill(0, 4, 4, 33, 19, 2);              /* rf_disabled: the dim fill as one rectangle */
    j.fn = flat_fill; j.rd = flat_read; j.rgb = flat_rgb; j.npens = 16;
    j.ox = 4; j.oy = 4; j.w = 30; j.h = 16;
    CHECK(raa_frame_beside(&j) == 1);
    raa_frame_corners(&j, &blended);
    for (y = 4; y < 20; y++)
        for (x = 4; x < 34; x++) {
            if (!((x < 9 || x >= 29) && (y < 9 || y >= 15)))
                continue;
            if (flat_px[y][x] == 0)
                n0++;
            else if (flat_px[y][x] == 2)
                n2++;
            else
                other++;
        }
    CHECK_INT(other, 0);
    CHECK(n0 > 0 && n2 > 0);
    j.ox = 0;                                   /* a corner beside the surface edge: no read, no blend */
    CHECK(raa_frame_beside(&j) == 0);
}

static void t_corners(void)
{
    static fb f;
    unsigned long before = rich_aa_calls;
    int w = 20, h = 12, i, mid = 0, bg = 0, n;
    for (i = 0; i < 32 * 32; i++)
        f.px[i] = 0xDEADBEUL;                       /* untouched marker */
    n = rich_corners(8, 2, 3, w, h, 0xFFFFFF, 0x000000, put, &f);
    CHECK(n > 0);
    CHECK_INT((int)(rich_aa_calls - before), 1);    /* the AA code ran */
    CHECK(f.px[3 * 32 + 2 + w / 2] == 0xDEADBEUL);  /* the box's middle is not touched */
    CHECK(f.px[3 * 32 + 2] == 0x000000UL);          /* the outermost corner pixel is background again */
    for (i = 0; i < 32 * 32; i++) {
        unsigned long v = f.px[i];
        if (v == 0xDEADBEUL)
            continue;
        if (v == 0)
            bg++;
        else if (v != 0xFFFFFFUL && (v & 0xFF) > 0 && (v & 0xFF) < 255)
            mid++;
    }
    CHECK(bg >= 4 && mid >= 4);                     /* every corner has background and intermediate shades */
    /* mirror: the four corners blend identically */
    CHECK(f.px[3 * 32 + 3] == f.px[3 * 32 + 2 + w - 2]);
    CHECK(f.px[3 * 32 + 3] == f.px[(3 + h - 1) * 32 + 2 + w - 2]);
}

static void t_fallbacks(void)
{
    static fb f;
    unsigned long before = rich_aa_calls;
    CHECK_INT(rich_corners(2, 0, 0, 20, 12, 0xFFFFFF, 0, put, &f), 0);   /* depth 2: stock */
    CHECK_INT(rich_corners(3, 0, 0, 20, 12, 0xFFFFFF, 0, put, &f), 0);
    CHECK_INT(rich_corners(8, 0, 0, 2, 12, 0xFFFFFF, 0, put, &f), 0);    /* too small */
    CHECK_INT(rich_corners(8, 0, 0, 20, 12, 0xFFFFFF, 0, 0, &f), 0);
    CHECK(rich_aa_calls == before);
    CHECK(f.px[0] == 0);
}

void suite_richaa(void)
{
    t_corners();
    t_fallbacks();
    t_pen_screen_two_pens();
    t_flat_corner_two_pens();
    t_dim_corner_two_pens();
}
