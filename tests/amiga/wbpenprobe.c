/* wbpenprobe -- s28 OWNER-ICON-COLOURS-INVERTED: the pens of a rectangle of the Workbench screen as text, so a host script
 * reads icon and label pixels without a picture (a probe tool, not shipped).
 *   wbpenprobe X Y W H   prints DEPTH <n>, PAL <pen> <rrggbb> for pens 0..63 (screen ViewPort), then one ROW <y> line per
 *                        pixel row: the pen of every pixel as two hex digits.
 *                        PATINA-TITLEGAD-ROOTCAUSE: also DRI (all dri_Pens), one GAD line per screen bar gadget (Intuition's
 *                        FirstGadget list: type, flags, box, image class) and FLATSEG with the hunk sizes of the running
 *                        patina-flat (which build is resident). */
#include <stdio.h>
#include <stdlib.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/gfxbase.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <intuition/classes.h>
#include <intuition/imageclass.h>
#include <dos/dosextens.h>
#include <exec/execbase.h>
#include <string.h>

long __stack = 32768;
const char *wbpenprobe_cookie = "$STACK:32768";
struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
extern struct ExecBase *SysBase;

/* The running patina-flat: a process whose task name or CLI command name says patina-flat; print its seglist hunk sizes. */
static void flatseg(struct List *l)
{
    struct Node *nd;
    for (nd = l->lh_Head; nd->ln_Succ; nd = nd->ln_Succ) {
        struct Process *pr = (struct Process *)nd;
        struct CommandLineInterface *cli;
        const UBYTE *cmd = (const UBYTE *)"";
        BPTR seg = 0;
        if (nd->ln_Type != NT_PROCESS) continue;
        cli = (struct CommandLineInterface *)BADDR(pr->pr_CLI);
        if (cli && cli->cli_CommandName) cmd = (const UBYTE *)BADDR(cli->cli_CommandName) + 1;   /* BSTR */
        if (!(nd->ln_Name && strstr(nd->ln_Name, "patina-flat")) && !strstr((const char *)cmd, "patina-flat")) continue;
        seg = cli && cli->cli_Module ? cli->cli_Module : (pr->pr_SegList ? ((BPTR *)BADDR(pr->pr_SegList))[3] : 0);
        printf("FLATSEG task %s cmd %s hunks", nd->ln_Name ? nd->ln_Name : "-", (const char *)cmd);
        while (seg) { ULONG *h = (ULONG *)BADDR(seg); printf(" %lu", h[-1] - 8); seg = *h; }
        printf("\n");
    }
}

int main(int argc, char **argv)
{
    struct Screen *s;
    int x0, y0, w, h, x, y, n, i;
    ULONG rgb[3];
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 39);
    if (!IntuitionBase || !GfxBase) return 20;
    if (argc < 5) { printf("usage: wbpenprobe X Y W H\n"); return 10; }
    x0 = atoi(argv[1]); y0 = atoi(argv[2]); w = atoi(argv[3]); h = atoi(argv[4]);
    s = LockPubScreen((STRPTR)"Workbench");
    if (!s) { printf("no Workbench\n"); return 20; }
    printf("DEPTH %d SIZE %d %d\n", (int)s->RastPort.BitMap->Depth, (int)s->Width, (int)s->Height);
    {
        struct DrawInfo *dri = GetScreenDrawInfo(s);
        struct Gadget *g;
        if (dri) {
            printf("DRI v%d", (int)dri->dri_Version);
            for (i = 0; i < dri->dri_NumPens; i++) printf(" %d", (int)dri->dri_Pens[i]);
            printf("\n");
            FreeScreenDrawInfo(s, dri);
        }
        for (g = s->FirstGadget; g; g = g->NextGadget) {
            struct Image *im = (g->Flags & GFLG_GADGIMAGE) ? (struct Image *)g->GadgetRender : NULL;
            const char *cls = "-";
            if (im && im->Depth == CUSTOMIMAGEDEPTH && OCLASS(im) && OCLASS(im)->cl_ID) cls = (const char *)OCLASS(im)->cl_ID;
            printf("GAD %08lx type %04x flags %04x act %04x box %d %d %d %d img %08lx cls %s\n", (ULONG)g, (unsigned)g->GadgetType,
                   (unsigned)g->Flags, (unsigned)g->Activation, (int)g->LeftEdge, (int)g->TopEdge, (int)g->Width, (int)g->Height,
                   (ULONG)im, cls);
        }
        printf("BAR height %d\n", (int)s->BarHeight);
        Forbid();
        flatseg(&SysBase->TaskWait);
        flatseg(&SysBase->TaskReady);
        Permit();
    }
    n = 1 << s->RastPort.BitMap->Depth;
    for (i = 0; i < 64 && i < n; i++) {
        GetRGB32(s->ViewPort.ColorMap, i, 1, rgb);
        printf("PAL %d %02lx%02lx%02lx\n", i, rgb[0] >> 24, rgb[1] >> 24, rgb[2] >> 24);
    }
    for (y = y0; y < y0 + h && y < s->Height; y++) {
        printf("ROW %d ", y);
        for (x = x0; x < x0 + w && x < s->Width; x++) printf("%02lx", (ULONG)ReadPixel(&s->RastPort, x, y) & 0xff);
        printf("\n");
    }
    UnlockPubScreen(0, s);
    return 0;
}
