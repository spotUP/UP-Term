/* ca_amiga.c -- copper ANSI colours, the Amiga part: see ca_amiga.h. One worker process (16 KB stack) owns every
 * window's piccopper slot; window tasks only write the per-row tables and set dirty. Pattern: SuperType follower.c
 * (quiet rule fRun, fOff, geometry fShow). Design: thoughts/spot/copper-ansi-design.md sections 2, 4 and 6.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <dos/dostags.h>
#include <graphics/gfxbase.h>
#include <graphics/view.h>
#include <graphics/copper.h>
#include <graphics/layers.h>
#include <intuition/intuitionbase.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <string.h>
#include "piccopper.h"
#include "ca_amiga.h"
#include "../render/pen_rule.h"
#include "../render/pens_amiga.h"

extern struct GfxBase *GfxBase;
extern struct IntuitionBase *IntuitionBase;

#include "copgeo.h"
#define OVGEO_HW
#include "ovgeo.h"

#define CA_ROWS 128     /* text rows tracked; rows past it keep stock pens */
#define CA_QUIET 3      /* quiet looks before the colours come back (follower.c) */
#define CA_LOOK 5       /* a quiet-rule look every 5th pass of Delay(2) */

struct ca_win {
    struct ca_win *next;
    struct Window *w;
    WORD k, slot, quiet;
    UBYTE pen[CA_MAXK];          /* the copper pens, ascending, not contiguous (ca_pick) */
    UBYTE held;                  /* bit i: pen[i] is ours (ObtainPen); the others are borrowed */
    UBYTE mine;                  /* ca_open_own: the caller's screen, so held but never obtained or released */
    WORD ox, oy, cw, ch, cols, rows;
    WORD lx, ly, lsy;            /* the last look's window and screen place */
    struct Screen *lfront;
    struct ColorMap *cm;         /* the map pen[0..k-1] were obtained from (ObtainPen, exclusive) */
    volatile UBYTE dirty, on, flip, dead, gone;
    WORD busy, lopen, lset, nent; /* ca_state: the last look's CA_B_ bits, pcpOpen and pcpSet answers, entries sent */
    UBYTE may_move;              /* ca_may_move */
    struct CaNudge ask;          /* ca_nudge: the step asked and not yet seen to land */
    WORD tries;                  /* ca_retry: YIELD/NOMEM resends in a row */
    struct PcpEnt *e;            /* CA_ROWS * ch * 2 * k + 1 entries */
    LONG ecap;
    UWORD stock[256];            /* the screen's stock colours, 12 bits */
    UWORD rgb[256];              /* each colour index's 12-bit RGB as the renderer last gave it */
    struct CaRow row[CA_ROWS];
};

static struct SignalSemaphore lock;
static UBYTE lock_ready;
static ca_win *wins;
static struct Process *worker;

/* the colours off. Always pcpClose, lost list or not: every caller runs with the window, so its screen, still
   open (ca_close waits for the worker before it closes), and pcpDrop is only for a screen CloseScreen already freed.
   pcpDrop on a live screen left the registry's list orphaned on UCopIns (W233; follower fOff takes the same rule) */
static void off(ca_win *c)
{
    if (c->slot >= 0) pcpClose(c->slot);
    c->slot = -1;
    if (c->on) c->flip = 1;
    c->on = 0;
    c->quiet = 0;
}

/* the quiet rule: off at once on a window move, a screen drag, a front screen change, a covering layer or a lost
   list; on after CA_QUIET quiet looks */
static void look(ca_win *c)
{
    struct Window *w = c->w;
    struct Screen *s = w->WScreen;
    struct Layer *l;
    WORD x0 = w->LeftEdge + c->ox, y0 = w->TopEdge + c->oy;
    WORD x1 = x0 + c->cols * c->cw - 1, y1 = y0 + c->rows * c->ch - 1;
    WORD busy, cover = 0, lost = c->slot >= 0 && pcpLost(c->slot);
    ULONG lk = LockIBase(0);

    for (l = w->WLayer->front; l && !cover; l = l->front)
        cover = l->bounds.MinX <= x1 && l->bounds.MaxX >= x0 && l->bounds.MinY <= y1 && l->bounds.MaxY >= y0;
    busy = (w->LeftEdge != c->lx || w->TopEdge != c->ly ? CA_B_MOVED : 0)
        | (s->TopEdge != 0 || s->TopEdge != c->lsy ? CA_B_SCREEN : 0)
        | (IntuitionBase->FirstScreen != c->lfront ? CA_B_FRONT : 0) | (cover ? CA_B_COVER : 0) | (lost ? CA_B_LOST : 0);
    c->busy = busy;
    c->lx = w->LeftEdge; c->ly = w->TopEdge; c->lsy = s->TopEdge; c->lfront = IntuitionBase->FirstScreen;
    UnlockIBase(lk);
    ca_nudge_seen(&c->ask, c->lx);

    if (busy) { off(c); return; }
    if (c->on || ++c->quiet < CA_QUIET || c->rows <= 0) return;
    if (c->may_move && !(w->Flags & (WFLG_BACKDROP | WFLG_BORDERLESS)) && c->held != (1 << c->k) - 1) {
        WORD diw, res = pcpRes(&s->ViewPort, &diw), dx;
        /* Intuition holds the screen's layers while the user drags an outline: a step asked now would wait and be
           added to the drop, so look again later. A drag that starts after this test is ca_nudge's case */
        if (!AttemptLockLayerRom(w->WLayer)) return;
        UnlockLayerRom(w->WLayer);
        dx = ca_nudge(diw, res, c->lx, c->ox, w->Width, s->Width, c->k, &c->ask);
        /* relative, not ChangeWindowBox: that waits the same way and would pull the window back to the old place */
        if (dx) { MoveWindow(w, dx, 0); c->quiet = 0; return; }
    }
    c->slot = c->lopen = pcpOpen(&s->ViewPort);
    if (c->slot < 0) { c->quiet = 0; return; }   /* registry full or another program's list: tried again later */
    pcpClass(c->slot, PCP_CLS_CONSOLE);   /* the picture wins inside its rectangle, console rows elsewhere */
    c->on = 1; c->flip = 1; c->dirty = 1;
}

/* the window's fragment to the copper (follower fShow geometry) */
static void send(ca_win *c)
{
    struct Window *w = c->w;
    struct ViewPort *vp = &w->WScreen->ViewPort;
    WORD diw, res = pcpRes(vp, &diw), x = w->LeftEdge + c->ox, rows = c->rows > CA_ROWS ? CA_ROWS : c->rows;
    UWORD hb, he;
    WORD lace = (WORD)((vp->Modes & LACE) != 0);
    LONG n;

    c->dirty = 0;
    ca_span(diw, res, w->LeftEdge, x, x + c->cols * c->cw, c->k, &hb, &he);
    if ((LONG)rows * c->ch * 2 * c->k + 1 > c->ecap) { c->lset = -2; return; }
    n = ca_frag(c->row, 0, rows - 1, w->TopEdge + c->oy, c->ch, hb, he, c->pen, c->k, c->rgb,
                c->stock, lace, c->held, (WORD)(((255 - GfxBase->ActiView->DyOffset) << lace) - vp->DyOffset), c->e);
    c->nent = (WORD)n;
    c->lset = pcpSet(c->slot, c->e, n);
    if (c->lset == PCP_FAIL) off(c);
    else if (ca_retry(c->lset, &c->tries)) c->dirty = 1;
}

/* shortcut: the worker reads a row while its task may be writing it; a torn row shows one look and the
   row's next dirty mark sends it again. A per-row copy under the lock if that is ever seen */
static void __saveds worker_main(void)
{
    UWORD pass = 0;
    for (;;) {
        ca_win *c, **pp;
        ObtainSemaphore(&lock);
        for (pp = &wins; (c = *pp) != NULL;) {
            if (c->dead) {
                off(c);
                *pp = c->next;
                if (!wins) {
                    /* `gone` lets the program quit and be unloaded, and this code with it: no Permit, so nothing
                       else runs until DOS has ended this process */
                    Forbid();
                    worker = NULL;
                    c->gone = 1;
                    ReleaseSemaphore(&lock);
                    return;
                }
                c->gone = 1;
                continue;
            }
            if (pass % CA_LOOK == 0) look(c);
            if (c->on && c->dirty) send(c);
            pp = &c->next;
        }
        ReleaseSemaphore(&lock);
        pass++;
        Delay(2);
    }
}

/* the copper pens back to the screen's map */
static void pens_free(const ca_win *c)
{
    WORD k = c->mine ? 0 : c->k;
    while (k-- > 0) if (c->held & (1 << k)) ReleasePen(c->cm, (ULONG)c->pen[k]);
}

/* vr_reserve_rule's best step for one pen number (rgb carries it): that pen for this window alone, or -1 */
static long own_pen(void *u, unsigned long pen, int exact)
{
    (void)exact; /* vr_reserve_rule's signature: a pen number is always taken as is */
    (void)vr_own_rule; /* pen_rule.h's program-colour rule: not used here */
    ULONG p = ObtainPen((struct ColorMap *)u, (ULONG)pen, 0, 0, 0, PEN_EXCLUSIVE | PEN_NO_SETCOLOR);
    return p == (ULONG)-1 ? -1 : (long)p;
}

static void drop_pen(void *u, long pen) { ReleasePen((struct ColorMap *)u, (ULONG)pen); }

/* ca_pick's take: the pen unless a 16-colour-or-fewer screen is down to SuperType's VR_PEN_RESERVE free entries */
struct pick { struct ColorMap *cm; struct DrawInfo *dri; };
static long take_pen(void *u, WORD pen)
{
    return vr_reserve_rule(own_pen, vr_pen_free, drop_pen, ((struct pick *)u)->cm, (unsigned long)pen, 1);
}

/* ca_pick's lend: a pen another program holds, unless it is a DrawInfo pen. The copper span starts left of the text
   (ca_span), so on its rows it covers our left border and any frame drawn there; the title bar, menus
   and default text use those pens too. Pen 0 is never asked (ca_pick) */
static long lend_pen(void *u, WORD pen)
{
    struct DrawInfo *d = ((struct pick *)u)->dri;
    WORD i;
    for (i = 0; d && i < (WORD)d->dri_NumPens; i++)
        if (d->dri_Pens[i] == (UWORD)pen) return -1;
    return pen;
}

/* ca_pick's take on the caller's own screen: every pen is there for the copper */
static long mine_pen(void *u, WORD pen) { (void)u; return pen; }

/* the pens the window's border columns show over its inner rows (every 2nd line), never copper pens: the copper's
   lead runs from the left edge and the put-backs past the text's right end over the scroll bar and right border,
   and Patina flat draws those in shared pens that are no DrawInfo pens (knob, frame band). RA-15e.
   shortcut: a pen the frame shows only when inactive (Patina's inbar pen) is missed when the window is active at
   open; read Patina's flat_pens if that is seen */
static ULONG frame_pens(struct Window *w)
{
    ULONG m = 0;
    WORD x, y;
    for (y = w->BorderTop; y < w->Height - w->BorderBottom; y += 2) {
        for (x = 0; x < w->BorderLeft; x++) m |= ca_pen_bit(ReadPixel(w->RPort, x, y));
        for (x = w->Width - w->BorderRight; x < w->Width; x++) m |= ca_pen_bit(ReadPixel(w->RPort, x, y));
    }
    return m;
}

static ca_win *open_win(struct Window *w, WORD k, ULONG own, int mine, WORD *why)
{
    struct Screen *s = w->WScreen;
    struct ViewPort *vp = &s->ViewPort;
    WORD depth = s->RastPort.BitMap->Depth, i, n;
    ca_win *c;

    *why = CA_OK;
    if (!(GetBitMapAttr(s->RastPort.BitMap, BMA_FLAGS) & BMF_STANDARD) || depth > 8) { *why = CA_RTG; return NULL; }
    *why = ca_mode_why(depth, (vp->Modes & HIRES) != 0, (vp->Modes & SUPERHIRES) != 0,
                       (vp->Modes & (HAM | EXTRA_HALFBRITE)) != 0, isAGA() && (ovgHwfmode() & 3));
    if (*why) return NULL;
    n = 1 << depth;
    i = (WORD)(mine ? n - 1 : n - 2);
    if (k > i) k = i;
    if (k > CA_MAXK) k = CA_MAXK;
    if (k < 1) { *why = CA_DEPTH; return NULL; }
    c = (ca_win *)AllocMem(sizeof(*c), MEMF_PUBLIC | MEMF_CLEAR);
    if (!c) { *why = CA_NOMEM; return NULL; }
    /* the copper rewrites these pens per row, so they must be ours: any free pens (exclusive), fewer pens per row
       when others hold them, refused when none is free */
    {
        struct pick pk;
        unsigned held;
        if (mine) k = ca_pick(mine_pen, 0, 0, n, k, own, c->pen, &held);
        else {
            pk.cm = vp->ColorMap;
            pk.dri = GetScreenDrawInfo(s);
            k = ca_pick(take_pen, lend_pen, &pk, n, k, own | frame_pens(w), c->pen, &held);
            if (pk.dri) FreeScreenDrawInfo(s, pk.dri);
        }
        c->mine = (UBYTE)(mine != 0);
        c->held = (UBYTE)held;
    }
    if (k < 1) { FreeMem(c, sizeof(*c)); *why = CA_NOPENS; return NULL; }
    c->w = w; c->k = k; c->slot = -1; c->cm = vp->ColorMap;
    c->ecap = (LONG)CA_ROWS * 16 * 2 * k + 1;   /* rows of up to 16 lines; taller fonts get stock pens (send) */
    c->e = (struct PcpEnt *)AllocMem(c->ecap * sizeof(struct PcpEnt), MEMF_PUBLIC);
    if (!c->e) { pens_free(c); FreeMem(c, sizeof(*c)); *why = CA_NOMEM; return NULL; }
    ca_recolour(c);
    c->lsy = -1;   /* the first look counts as a move: CA_QUIET quiet looks before the first show */

    Forbid();
    if (!lock_ready) { InitSemaphore(&lock); lock_ready = 1; }
    Permit();
    ObtainSemaphore(&lock);
    if (!worker)
        worker = CreateNewProcTags(NP_Entry, (ULONG)worker_main, NP_StackSize, 16384, NP_Name, (ULONG)"vtcon copper",
                                   NP_Priority, 1, TAG_DONE);
    if (worker) { c->next = wins; wins = c; }
    ReleaseSemaphore(&lock);
    if (!worker) { pens_free(c); FreeMem(c->e, c->ecap * sizeof(struct PcpEnt)); FreeMem(c, sizeof(*c)); *why = CA_NOWORKER; return NULL; }
    return c;
}

ca_win *ca_open(struct Window *w, WORD k, ULONG own, WORD *why) { return open_win(w, k, own, 0, why); }
ca_win *ca_open_own(struct Window *w, WORD k, ULONG own, WORD *why) { return open_win(w, k, own, 1, why); }

void ca_may_move(ca_win *c) { c->may_move = 1; }

WORD ca_recolour(ca_win *c)
{
    WORD i, ch = 0, n = (WORD)(1 << c->w->WScreen->RastPort.BitMap->Depth);
    for (i = 0; i < n; i++) {
        UWORD rgb = (UWORD)GetRGB4(c->cm, i);
        if (c->stock[i] != rgb) { c->stock[i] = rgb; ch = 1; }
    }
    if (ch) c->dirty = 1;
    return ch;
}

void ca_geometry(ca_win *c, WORD ox, WORD oy, WORD cw, WORD ch, WORD cols, WORD rows)
{
    WORD y;
    if (c->ox == ox && c->oy == oy && c->cw == cw && c->ch == ch && c->cols == cols && c->rows == rows) return;
    for (y = c->rows < 0 ? 0 : c->rows; y < rows && y < CA_ROWS; y++) c->row[y].n = 0;
    c->ox = ox; c->oy = oy; c->cw = cw; c->ch = ch > 16 ? 0 : ch; c->cols = cols; c->rows = c->ch ? rows : 0;
    c->dirty = 1;
}

const UBYTE *ca_pens(const ca_win *c) { return c->pen; }
WORD ca_k(const ca_win *c) { return c->k; }

void ca_state(const ca_win *c, char *out, int cap)
{
    WORD v[9], y;
    v[0] = c->on; v[1] = c->slot; v[2] = c->k; v[3] = c->held; v[4] = 0; v[5] = c->busy; v[6] = c->lopen;
    v[7] = c->lset; v[8] = c->nent;
    for (y = 0; y < CA_ROWS; y++) v[4] += c->row[y].n > 0;
    ca_state_text(out, cap, v, c->pen);
}

WORD ca_spare(const ca_win *c, WORD pen)
{
    WORD i, n = (WORD)(1 << c->w->WScreen->RastPort.BitMap->Depth);
    for (i = 0; i < c->k && c->pen[i] != pen; i++) ;
    if (i == c->k || pen < 0 || pen >= n) return pen;
    i = ca_nearest(c->stock, n, c->pen, c->k, c->stock[pen]);
    return i < 0 ? pen : i;
}

WORD ca_shows(const ca_win *c, WORD pen, UWORD rgb12)
{
    return ca_exact(c->stock, (WORD)(1 << c->w->WScreen->RastPort.BitMap->Depth), c->pen, c->k, pen, rgb12);
}

WORD ca_row(ca_win *c, WORD y, const struct CaRow *a, const UWORD *rgb12)
{
    struct CaRow *r;
    WORD p, ch = 0;
    if (y < 0 || y >= CA_ROWS) return 0;
    r = &c->row[y];
    for (p = 0; p < a->n; p++)
        if (c->rgb[a->col[p]] != (rgb12[a->col[p]] & 0xfff)) { c->rgb[a->col[p]] = rgb12[a->col[p]] & 0xfff; ch = 1; }
    if (!ch && r->n == a->n && !memcmp(r->col, a->col, a->n)) {
        if (memcmp(r->load, a->load, sizeof r->load)) { memcpy(r->load, a->load, sizeof r->load); c->dirty = 1; }   /* a new copper list, the row's pens unchanged */
        return 0;
    }
    *r = *a;
    c->dirty = 1;
    return 1;
}

WORD ca_pen(const ca_win *c, WORD y, WORD col)
{
    const struct CaRow *r;
    WORD p;
    if (!c->on || y < 0 || y >= CA_ROWS) return -1;
    r = &c->row[y];
    for (p = 0; p < r->n; p++)
        if (r->col[p] == col) return (WORD)c->pen[p];
    return -1;
}

WORD ca_shown(const ca_win *c, WORD y, UWORD *rgb12)
{
    WORD i, n = (WORD)(1 << c->w->WScreen->RastPort.BitMap->Depth);
    for (i = 0; i < n && i < 32; i++) rgb12[i] = c->stock[i] & 0xfff;
    if (c->on && y >= 0 && y < CA_ROWS)
        for (i = 0; i < c->row[y].n; i++) if (c->pen[i] < 32) rgb12[c->pen[i]] = c->rgb[c->row[y].col[i]];
    return n;
}

void ca_scroll(ca_win *c, WORD top, WORD bottom, WORD n)
{
    if (top < 0 || bottom > CA_ROWS || bottom <= top) return;
    ca_shift(c->row + top, (WORD)(bottom - top), n);
    c->dirty = 1;
}

WORD ca_active(const ca_win *c) { return c->on; }

WORD ca_lit(const ca_win *c, WORD y) { return y >= 0 && y < CA_ROWS && c->row[y].n > 0; }

WORD ca_flipped(ca_win *c)
{
    if (!c->flip) return 0;
    c->flip = 0;
    return 1;
}

void ca_close(ca_win *c)
{
    if (!c) return;
    c->dead = 1;
    while (!c->gone) Delay(1);
    pens_free(c);
    FreeMem(c->e, c->ecap * sizeof(struct PcpEnt));
    FreeMem(c, sizeof(*c));
}
