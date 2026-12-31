/* test_pcp.c -- the UCopShare registry (copper/piccopper.c, the Amiga part) on a fake exec and graphics: several screens
   at once, and beside the code programs in the field carry (tests/pcp_old.c); `make test ONLY=pcp` */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pcp_fake.h"
#include "../copper/piccopper.h"

WORD old_pcpOpen(struct ViewPort *), old_pcpSet(WORD, const struct PcpEnt *, LONG), old_pcpLost(void);
WORD old_pcpPicture(struct ViewPort *);
void old_pcpClose(WORD), old_pcpDrop(WORD);

static int fails;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "[OK]" : "[FAIL]", what); if (!ok) fails++; }
/* a broken fake rule (wrong size freed, semaphore left held): never expected, so only printed when it happens */
static void rule(int ok, const char *what) { if (!ok) check(0, what); }

/* --- exec --- */
static int forbid;
static LONG held, bytes;
static struct List ports;
static struct Task me = { { 0, 0, 0, 0, (char *)"client" } };
static struct Task pic = { { 0, 0, 0, 0, (char *)PCP_PICTURE } };
static struct Task *cur = &me;
void Forbid(void) { forbid++; }
void Permit(void) { rule(--forbid >= 0, "Permit without Forbid"); }
struct Task *FindTask(const char *n) { (void)n; return cur; }
struct Node *FindName(struct List *l, const char *n)
{
    struct Node *a;
    rule(forbid > 0, "the port list read without Forbid");
    for (a = l->lh_Head; a->ln_Succ; a = a->ln_Succ) if (a->ln_Name && !strcmp(a->ln_Name, n)) return a;
    return 0;
}
struct MsgPort *FindPort(const char *n) { return (struct MsgPort *)FindName(&ports, n); }
void AddPort(struct MsgPort *p)   /* Enqueue: behind every port of the same priority */
{
    struct Node *a = ports.lh_Head, *n = &p->mp_Node;
    while (a->ln_Succ && a->ln_Pri >= n->ln_Pri) a = a->ln_Succ;
    n->ln_Succ = a; n->ln_Pred = a->ln_Pred; a->ln_Pred->ln_Succ = n; a->ln_Pred = n;
}
void RemPort(struct MsgPort *p) { p->mp_Node.ln_Pred->ln_Succ = p->mp_Node.ln_Succ; p->mp_Node.ln_Succ->ln_Pred = p->mp_Node.ln_Pred; }
void *AllocMem(ULONG n, ULONG f)
{
    ULONG *p = malloc(n + 16);
    p[0] = n; bytes += n; memset(p + 4, f & MEMF_CLEAR ? 0 : 0x5a, n);
    return p + 4;
}
void FreeMem(void *v, ULONG n) { ULONG *p = (ULONG *)v - 4; rule(p[0] == n, "FreeMem with another size"); bytes -= n; free(p); }
void CopyMem(void *s, void *d, ULONG n) { memcpy(d, s, n); }
void InitSemaphore(struct SignalSemaphore *s) { s->init = 1; s->nest = 0; }
void ObtainSemaphore(struct SignalSemaphore *s) { rule(s->init && !forbid, "ObtainSemaphore"); s->nest++; held++; }
void ReleaseSemaphore(struct SignalSemaphore *s) { rule(--s->nest >= 0, "ReleaseSemaphore"); held--; }

/* --- graphics: the hardware list is every visible ViewPort's stock colours and user list, top to bottom --- */
#define HW 4000
static UWORD hwords[2 * HW];
static WORD hline[HW], hh[HW];
static struct cprlist hl = { hwords, 0 };
static struct View view = { 0, &hl, 0, 0 };
static struct GfxBase gfx = { { 39 }, &view, 0, 0 };
struct GfxBase *GfxBase = &gfx;
static int rethinks;
#define NVP 3
static struct screen { struct ViewPort vp; struct ColorMap cm; struct BitMap bm; struct RasInfo ri; UWORD tab[32], low[32]; WORD from, to; } sc[NVP];

WORD UCopperListInit(struct UCopList *u, WORD n)
{
    struct CopList *c = AllocMem(sizeof(*c), MEMF_CLEAR);
    c->CopIns = c->CopPtr = AllocMem(n * sizeof(struct CopIns), 0); c->MaxCount = n;
    u->FirstCopList = u->CopList = c;
    return 1;
}
void FreeCopList(struct CopList *c) { FreeMem(c->CopIns, c->MaxCount * sizeof(struct CopIns)); FreeMem(c, sizeof(*c)); }
void copIns(struct UCopList *u, WORD op, WORD a, WORD v)
{
    struct CopList *c = u->CopList;
    rule(c->Count < c->MaxCount, "the user list is too small");
    c->CopPtr->OpCode = op; c->CopPtr->DESTADDR = a; c->CopPtr->DESTDATA = v; c->CopPtr++; c->Count++;
}
LONG GetRGB4(struct ColorMap *cm, LONG k) { return cm->ColorTable[k]; }
static void (*sw)(void);   /* another task's turn, taken in the middle of the colour read when nothing forbids it */
void GetRGB32(struct ColorMap *cm, ULONG k, ULONG n, ULONG *t)
{
    void (*f)(void) = sw;
    UWORD v = cm->ColorTable[k];
    (void)n;
    t[0] = (ULONG)(v >> 8 & 15) * 0x11111111u; t[1] = (ULONG)(v >> 4 & 15) * 0x11111111u; t[2] = (ULONG)(v & 15) * 0x11111111u;
    if (f && k == 5 && !forbid) { sw = 0; f(); }
}
static void hput(UWORD a, UWORD v, WORD line, WORD h)
{
    WORD i = hl.MaxCount++;
    hwords[2 * i] = a; hwords[2 * i + 1] = v; hline[i] = line; hh[i] = h;
}
void RethinkDisplay(void)
{
    struct ViewPort *vp;
    WORD i, line, h;
    rule(!forbid, "RethinkDisplay under Forbid");
    rethinks++; hl.MaxCount = 0;
    for (vp = view.ViewPort; vp; vp = vp->Next) {
        struct screen *s = (struct screen *)vp;
        s->from = s->to = hl.MaxCount;
        if (vp->Modes & VP_HIDE) continue;
        for (i = 0; i < 32; i++) hput(0x180 + 2 * i, s->tab[i], -1, 0);
        line = h = 0;
        if (vp->UCopIns) {
            struct CopList *c = vp->UCopIns->FirstCopList;
            for (i = 0; i < c->Count; i++) {
                if (c->CopIns[i].OpCode == COPPER_WAIT) { line = c->CopIns[i].VWAITPOS; h = c->CopIns[i].HWAITPOS; }
                if (line >= vp->DHeight) break;   /* the part another screen covers */
                if (c->CopIns[i].OpCode == COPPER_WAIT) hput(1, 0, line, h);
                else hput((UWORD)c->CopIns[i].DESTADDR, (UWORD)c->CopIns[i].DESTDATA, line, h);
            }
        }
        s->to = hl.MaxCount;
    }
    hput(0xffff, 0xfffe, 0, 0); hl.MaxCount--;
}
/* the colour register pen shows on row line of screen s */
static int shown(const struct screen *s, WORD line, WORD pen)
{
    int v = -1, i;
    for (i = s->from; i < s->to; i++) if (hline[i] <= line && hwords[2 * i] == 0x180 + 2 * pen) v = hwords[2 * i + 1];
    return v;
}

static void reset(void)   /* three screens, all visible, no program */
{
    WORD i, k;
    memset(sc, 0, sizeof sc);
    for (i = 0; i < NVP; i++) {
        sc[i].vp.Next = i + 1 < NVP ? &sc[i + 1].vp : 0; sc[i].vp.ColorMap = &sc[i].cm; sc[i].vp.DHeight = 200;
        sc[i].bm.Depth = 2; sc[i].ri.BitMap = &sc[i].bm; sc[i].vp.RasInfo = &sc[i].ri;
        sc[i].cm.Type = COLORMAP_TYPE_V39; sc[i].cm.Count = 32; sc[i].cm.ColorTable = sc[i].tab; sc[i].cm.LowColorBits = sc[i].low;
        for (k = 0; k < 32; k++) sc[i].tab[k] = sc[i].low[k] = (UWORD)(0x100 * (i + 1) + k);
    }
    view.ViewPort = &sc[0].vp;
    ports.lh_Head = (struct Node *)&ports.lh_Tail; ports.lh_Tail = 0; ports.lh_TailPred = (struct Node *)&ports;
    bytes = held = 0; cur = &me;
    RethinkDisplay(); rethinks = 0;
}
#define A (&sc[0].vp)
#define B (&sc[1].vp)
#define C (&sc[2].vp)

/* 40 rows from row y, pen's colour v on each */
static struct PcpEnt e[40];
static const struct PcpEnt *rows(WORD y, WORD pen, UWORD v)
{
    WORD i;
    for (i = 0; i < 40; i++) { e[i].line = y + i; e[i].h = 0; e[i].reg = 0x180 + 2 * pen; e[i].val = v; e[i].lo = 0; }
    return e;
}
static WORD nset(WORD k, WORD y, WORD pen, UWORD v) { return pcpSet(k, rows(y, pen, v), 40); }
static WORD oset(WORD k, WORD y, WORD pen, UWORD v) { return old_pcpSet(k, rows(y, pen, v), 40); }

static int regs(const struct ViewPort *vp)   /* registries that serve vp (NULL: all) */
{
    struct Node *a;
    int n = 0;
    for (a = ports.lh_Head; a->ln_Succ; a = a->ln_Succ) n += !vp || ((struct UCopShare *)a)->vp == vp;
    return n;
}
static int clean(void)   /* nothing left: memory, ports, semaphores, lists, colours */
{
    int i, ok = !bytes && !held && !forbid && !regs(0);
    for (i = 0; i < NVP; i++) ok = ok && !sc[i].vp.UCopIns && shown(&sc[i], 20, 1) == sc[i].tab[1];
    return ok;
}

static void two_screens(void)
{
    WORD a, b, k;
    for (k = 0; k < 2; k++) {
        reset();
        a = pcpOpen(A); b = pcpOpen(B);
        check(a >= 0 && b >= 0 && a != b, "two screens: a program gets a slot on both");
        check(nset(a, 10, 1, 0xa00) == PCP_HEAVY && nset(b, 10, 1, 0x0b0) == PCP_HEAVY && rethinks == 2, "two screens: both installed, one RethinkDisplay each");
        check(shown(&sc[0], 20, 1) == 0xa00 && shown(&sc[1], 20, 1) == 0x0b0 && shown(&sc[1], 60, 1) == sc[1].tab[1], "two screens: each shows its own colours");
        if (k) { pcpClose(b); check(shown(&sc[0], 20, 1) == 0xa00 && !B->UCopIns && nset(a, 10, 1, 0xa01) == PCP_LIGHT, "two screens: the first goes on after the second closed"); pcpClose(a); }
        else { pcpClose(a); check(shown(&sc[1], 20, 1) == 0x0b0 && !A->UCopIns && nset(b, 10, 1, 0x0b1) == PCP_LIGHT, "two screens: the second goes on after the first closed"); pcpClose(b); }
        check(clean(), k ? "two screens: second closed first, nothing left" : "two screens: first closed first, nothing left");
    }
}

/* CloseScreen frees the ViewPort's user list and its colours go with it */
static void closeScreen(struct ViewPort *vp)
{
    if (vp->UCopIns) { FreeCopList(vp->UCopIns->FirstCopList); FreeMem(vp->UCopIns, sizeof(*vp->UCopIns)); vp->UCopIns = 0; }
    vp->Modes |= VP_HIDE; RethinkDisplay(); vp->Modes &= ~VP_HIDE; RethinkDisplay();
}
static void drops(void)
{
    WORD a, b, b2, n, k;
    for (k = 0; k < 2; k++) {
        reset();
        a = pcpOpen(A); b = pcpOpen(B); b2 = pcpOpen(B);
        nset(a, 10, 1, 0xa00); nset(b, 10, 1, 0x0b0); nset(b2, 60, 2, 0x00c);
        closeScreen(k ? A : B);
        if (k) { pcpDrop(a); check(shown(&sc[1], 20, 1) == 0x0b0 && nset(b, 10, 1, 0x0b1) == PCP_LIGHT, "drop: the other screen keeps its colours"); }
        else {
            pcpDrop(b);
            check(nset(b2, 60, 2, 0x00d) == PCP_FAIL && nset(a, 10, 1, 0xa01) == PCP_LIGHT, "drop: the closed screen's other client fails, the other screen goes on");
            n = pcpOpen(B);   /* a new screen at the same address, before that client left */
            check(n >= 0 && nset(n, 10, 1, 0x123) == PCP_HEAVY && shown(&sc[1], 20, 1) == 0x123, "drop: a new screen at the same address gets its own registry");
            pcpDrop(b2);
            check(shown(&sc[1], 20, 1) == 0x123 && nset(n, 10, 1, 0x124) == PCP_LIGHT, "drop: the late client's drop leaves the new screen alone");
            b = n;
        }
        if (k) pcpClose(b2); else pcpClose(a);
        pcpClose(b);
        check(clean(), "drop: nothing left");
    }
}

static void lost(void)
{
    static struct UCopList foreign;
    WORD a, b;
    reset();
    a = pcpOpen(A); b = pcpOpen(B); nset(a, 10, 1, 0xa00); nset(b, 10, 1, 0x0b0);
    UCopperListInit(&foreign, 2); CWAIT(&foreign, 0, 0); CEND(&foreign);
    A->UCopIns = &foreign; RethinkDisplay();
    check(pcpLost(a) && !pcpLost(b), "lost: only the slot on the screen another program took");
    check(nset(a, 10, 1, 0xa01) == PCP_YIELD && nset(b, 10, 1, 0x0b1) == PCP_LIGHT, "lost: yields there, goes on here");
    A->UCopIns = 0; FreeCopList(foreign.FirstCopList);
    check(nset(a, 10, 1, 0xa02) == PCP_HEAVY && shown(&sc[0], 20, 1) == 0xa02, "lost: back once the foreign list is gone");
    pcpClose(a); pcpClose(b);
    check(clean(), "lost: nothing left");
}

/* colour-only changes are poked into the running hardware list: into the right screen's part of it */
static void pokes(void)
{
    WORD a, b, r;
    reset();
    a = pcpOpen(A); b = pcpOpen(B); nset(a, 10, 1, 0xa00); nset(b, 10, 1, 0x0b0); r = rethinks;
    check(nset(b, 10, 1, 0x0b1) == PCP_LIGHT && rethinks == r, "poke: the lower screen without a RethinkDisplay");
    check(shown(&sc[1], 20, 1) == 0x0b1 && shown(&sc[0], 20, 1) == 0xa00, "poke: the lower screen changed, the upper one did not");
    check(nset(a, 10, 1, 0xa01) == PCP_LIGHT && shown(&sc[0], 20, 1) == 0xa01 && shown(&sc[1], 20, 1) == 0x0b1, "poke: the upper screen changed, the lower one did not");
    /* the lower screen pulled up over the upper one's coloured rows: the upper list is cut in the hardware */
    A->DHeight = 45; RethinkDisplay();
    nset(a, 10, 1, 0xa02);
    check(shown(&sc[0], 20, 1) == 0xa02 && shown(&sc[1], -1, 1) == sc[1].tab[1] && shown(&sc[1], 20, 1) == 0x0b1, "poke: a covered screen's colours do not run on into the next screen");
    pcpClose(a); pcpClose(b);
    check(clean(), "poke: nothing left");
}

static WORD swk;
static void other(void) { nset(swk, 10, 1, 0x0b2); }
static void rest(void)
{
    WORD a, b, k = -1, n[5];
    reset();   /* the stock colour cache is shared by every client in one seglist */
    a = pcpOpen(A); b = pcpOpen(B); nset(b, 10, 1, 0x0b0); swk = b; sw = other;
    nset(a, 10, 1, 0xa00); sw = 0;
    check(shown(&sc[0], 60, 1) == sc[0].tab[1] && shown(&sc[1], 60, 1) == sc[1].tab[1], "stock colours: each screen its own, with another client's turn in the read");
    pcpClose(a); pcpClose(b);
    check(clean(), "stock colours: nothing left");

    reset();
    a = pcpOpen(A); cur = &pic; b = pcpOpen(B); cur = &me; nset(a, 10, 1, 0xa00); nset(b, 10, 1, 0x0b0);
    check(pcpPicture(B) && !pcpPicture(A) && !pcpPicture(C), "picture: found on the second screen only");
    check(pcpBand(b, 0, 9, 2, 0) && pcpBand(a, 0, 9, 2, 0) && (k = pcpOpen(B)) >= 0 && !pcpBand(k, 0, 9, 2, 0), "band: one per screen");
    pcpClass(k, PCP_CLS_PICTURE); pcpClass(b, PCP_CLS_BAND); nset(k, 10, 1, 0x00c);
    check(shown(&sc[1], 20, 1) == 0x00c && shown(&sc[0], 20, 1) == 0xa00, "class: goes to the slot's own screen");
    pcpClose(k); pcpClose(a); pcpClose(b);
    check(clean(), "band and class: nothing left");

    reset();
    a = pcpOpen(A);
    for (k = 0; k < 5; k++) n[k] = pcpOpen(B);
    check(n[3] >= 0 && n[4] < 0 && regs(B) == 1, "full: the fifth client is refused, no second registry");
    check(pcpSet(-1, e, 1) == PCP_FAIL && pcpSet(n[3] + PCP_SLOTS, e, 1) == PCP_FAIL && !pcpLost(-1), "a slot number nobody has fails");
    for (k = 0; k < 4; k++) pcpClose(n[k]);
    pcpClose(n[0]); pcpClose(a);
    check(clean(), "full: nothing left");

    reset();
    a = pcpOpen(A);
    ((struct UCopShare *)ports.lh_Head)->version = 6;
    check(pcpOpen(A) < 0 && pcpOpen(B) < 0 && regs(0) == 1, "another version's registry: refused, it may serve any screen");
    ((struct UCopShare *)ports.lh_Head)->version = PCP_VERSION; pcpClose(a);
    check(clean(), "another version: nothing left");

    reset();   /* a second-screen registry whose last client dropped on a live screen leaves its list there (W233) */
    a = pcpOpen(A); b = pcpOpen(B); nset(b, 10, 1, 0x0b0);
    { struct UCopList *u = B->UCopIns;
      pcpDrop(b); b = pcpOpen(B);
      check(nset(b, 10, 1, 0x0b1) == PCP_HEAVY && shown(&sc[1], 20, 1) == 0x0b1, "a dead registry's list is taken over");
      if (u) { FreeCopList(u->FirstCopList); FreeMem(u, sizeof(*u)); } }
    pcpClose(b); pcpClose(a);
    check(clean(), "dead list: nothing left");
}

static void mixed(void)
{
    WORD o, a, b, k;
    for (k = 0; k < 2; k++) {
        reset();
        o = old_pcpOpen(A); oset(o, 10, 1, 0xa00);
        b = pcpOpen(B); a = pcpOpen(A);
        check(b >= 0 && a >= 0 && nset(b, 10, 1, 0x0b0) == PCP_HEAVY && nset(a, 60, 2, 0x00c) == PCP_HEAVY, "old first on A: new gets A and B");
        check(shown(&sc[0], 20, 1) == 0xa00 && shown(&sc[0], 70, 2) == 0x00c && shown(&sc[1], 20, 1) == 0x0b0, "old first on A: all colours show");
        check(oset(o, 10, 1, 0xa01) < PCP_FAIL && nset(b, 10, 1, 0x0b1) == PCP_LIGHT && nset(a, 60, 2, 0x00d) == PCP_LIGHT && !old_pcpLost(), "old first on A: changes from each");
        check(shown(&sc[0], 20, 1) == 0xa01 && shown(&sc[0], 70, 2) == 0x00d && shown(&sc[1], 20, 1) == 0x0b1, "old first on A: each change on its own screen");
        if (k) { pcpClose(a); pcpClose(b); old_pcpClose(o); } else { old_pcpClose(o); pcpClose(b); pcpClose(a); }
        check(clean(), "old first on A: nothing left");
    }
    for (k = 0; k < 4; k++) {   /* k & 1: the first registry leaves through old code; k & 2: the close order after */
        reset();
        a = k & 1 ? old_pcpOpen(A) : pcpOpen(A); b = pcpOpen(B); rows(10, 1, 0xa00);
        if (k & 1) old_pcpSet(a, e, 40); else pcpSet(a, e, 40);
        nset(b, 10, 1, 0x0b0);
        check(old_pcpOpen(B) < 0 && shown(&sc[1], 20, 1) == 0x0b0, "old arriving on B while the first registry serves A: refused, as before");
        if (k & 1) old_pcpClose(a); else pcpClose(a);
        o = old_pcpOpen(B);
        check(o >= 0 && regs(0) == 1 && regs(B) == 1, "A's registry gone: old joins B's, makes no second one");
        check(old_pcpOpen(A) < 0, "old on A then: refused, not wrong");
        a = pcpOpen(A); nset(a, 10, 1, 0xa05);
        check(oset(o, 60, 2, 0x00c) == PCP_HEAVY && shown(&sc[1], 20, 1) == 0x0b0 && shown(&sc[1], 70, 2) == 0x00c, "old and new share B: both show");
        nset(b, 10, 1, 0x0b2); oset(o, 60, 2, 0x00d);
        check(shown(&sc[1], 20, 1) == 0x0b2 && shown(&sc[1], 70, 2) == 0x00d && shown(&sc[0], 20, 1) == 0xa05 && !pcpLost(b) && !old_pcpLost(), "old and new share B: changes from each, A untouched");
        if (k & 2) { pcpClose(b); check(shown(&sc[1], 70, 2) == 0x00d, "old stays on B"); old_pcpClose(o); }
        else { old_pcpClose(o); check(shown(&sc[1], 20, 1) == 0x0b2, "new stays on B"); pcpClose(b); }
        pcpClose(a);
        check(clean(), "old on B: nothing left");
    }
}

/* programs old and new come, colour and go at random; each owns one pen, so what must show is known */
static void random_mix(void)
{
    struct { WORD k, old, s; int v; } p[10];
    int i, j, n, ok = 1, refused = 0, opened = 0;
    unsigned r = 1;
    reset();
    for (j = 0; j < 10; j++) p[j].k = -1;
    for (n = 0; n < 20000 && ok; n++) {
        r = r * 1103515245u + 12345u; j = (r >> 16) % 10; i = (r >> 8) & 3;
        if (p[j].k < 0) {
            p[j].old = j & 1; p[j].s = (WORD)((r >> 20) % NVP); p[j].v = -1;
            p[j].k = p[j].old ? old_pcpOpen(&sc[p[j].s].vp) : pcpOpen(&sc[p[j].s].vp);
            if (p[j].k < 0) refused += !p[j].old && !(regs(&sc[p[j].s].vp) == 1); else opened++;
        } else if (i) {
            int v = (r >> 12) & 0xfff;
            WORD d = p[j].old ? oset(p[j].k, 10, (WORD)(j + 1), (UWORD)v) : nset(p[j].k, 10, (WORD)(j + 1), (UWORD)v);
            p[j].v = v; ok = ok && d < PCP_FAIL;
        } else { if (p[j].old) old_pcpClose(p[j].k); else pcpClose(p[j].k); p[j].k = -1; }
        for (i = 0; i < NVP; i++) ok = ok && regs(&sc[i].vp) <= 1;
        for (j = 0; j < 10; j++) if (p[j].k >= 0 && p[j].v >= 0) ok = ok && shown(&sc[p[j].s], 20, (WORD)(j + 1)) == p[j].v;
    }
    check(ok && opened > 1000, "random old and new programs on three screens: every colour right, one registry per screen");
    check(!refused, "random: a new program is refused only when its screen's registry is full");
    for (j = 0; j < 10; j++) if (p[j].k >= 0) { if (p[j].old) old_pcpClose(p[j].k); else pcpClose(p[j].k); }
    check(clean(), "random: nothing left");
}

int main(void)
{
    setvbuf(stdout, 0, _IOLBF, 0);
    two_screens();
    drops();
    lost();
    pokes();
    rest();
    mixed();
    random_mix();
    printf("%s\n", fails ? "[FAIL] piccopper registry" : "[OK] piccopper registry");
    return fails != 0;
}
