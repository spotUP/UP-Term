/* pens_amiga -- see pens_amiga.h. The ObtainBestPen call behind pen_rule.h's exact-then-nearest rule. */
#include "pens_amiga.h"
#include "pen_rule.h"
#include <exec/types.h>
#include <graphics/view.h>
#include <utility/tagitem.h>
#include <proto/graphics.h>

/* the screen's ObtainBestPen for pen_rule.h: exact (a free entry gets the colour) or the nearest */
static long obp(void *u, unsigned long rgb, int exact)
{
    static const struct TagItem exact_tags[] = {
        { OBP_Precision, (ULONG)PRECISION_EXACT },
        { OBP_FailIfBad, TRUE },
        { TAG_DONE, 0 }
    };
    static const struct TagItem near_tags[] = {
        { OBP_Precision, PRECISION_IMAGE },
        { TAG_DONE, 0 }
    };
    ULONG cr = (rgb >> 16) & 0xFF, cg = (rgb >> 8) & 0xFF, cb = rgb & 0xFF;
    return ObtainBestPenA((struct ColorMap *)u, cr * 0x01010101UL, cg * 0x01010101UL, cb * 0x01010101UL,
                          (struct TagItem *)(exact ? exact_tags : near_tags));
}

/* free entries below 1 << depth on a screen of depth <= 4 (taken and given back, as tests/amiga/penprobe.c counts
 * them); -1 for deeper screens or a map without pen sharing: no reserve there */
int vr_pen_free(void *u)
{
    struct ColorMap *cm = (struct ColorMap *)u;
    const struct ViewPort *vp = cm ? cm->cm_vp : 0;
    UBYTE got[256];
    int n, k = 0, n_free = 0;
    LONG p;
    if (!vp || !vp->RasInfo || !vp->RasInfo->BitMap || vp->RasInfo->BitMap->Depth > 4 || !cm->PalExtra)
        return -1;
    n = 1 << vp->RasInfo->BitMap->Depth;
    while (k < 256 && (p = ObtainPen(cm, (ULONG)-1, 0, 0, 0, PEN_EXCLUSIVE | PEN_NO_SETCOLOR)) >= 0) {
        got[k++] = (UBYTE)p;
        n_free += p < n;
    }
    while (k > 0)
        ReleasePen(cm, (ULONG)got[--k]);
    return n_free;
}

static void drop_pen(void *u, long pen)
{
    ReleasePen((struct ColorMap *)u, (ULONG)pen);
}

long vr_pen_best(void *u, unsigned long rgb, int exact)
{
    return vr_reserve_rule(obp, vr_pen_free, drop_pen, u, rgb, exact);
}

long vr_pen_find(void *u, unsigned long rgb, int exact)
{
    struct ColorMap *cm = (struct ColorMap *)u;
    const struct ViewPort *vp = cm ? cm->cm_vp : 0;
    /* the screen's own pens only: a 16-colour AGA map has more entries (sprite colours) than the planes reach */
    LONG max = vp && vp->RasInfo && vp->RasInfo->BitMap ? (1L << vp->RasInfo->BitMap->Depth) - 1 : -1;
    if (!cm || exact < 0) /* FindColor is always nearest; exact is kept for vr_pen_best's signature */
        return -1;
    return FindColor(cm, ((rgb >> 16) & 0xFF) * 0x01010101UL, ((rgb >> 8) & 0xFF) * 0x01010101UL, (rgb & 0xFF) * 0x01010101UL, max);
}

long vr_pen_obtain(struct ColorMap *cm, unsigned long rgb)
{
    if (!cm)
        return -1;
    return vr_obtain_rule(vr_pen_best, cm, rgb);
}

long vr_pen_obtain_own(struct ColorMap *cm, unsigned long rgb)
{
    if (!cm)
        return -1;
    return vr_own_rule(obp, vr_pen_best, cm, rgb);
}
