/* romunit -- the ConUnit a CON: handler hands to DISK_INFO callers (id_InUse
 * = the console IORequest), field by field, next to the window's borders.
 * Row VTCON-ROM-UNIT-GEOMETRY: under vtcon the unit must say where vtcon's
 * text is (origin, cell size, extent, font, cursor). Asks Input(), so
 * `romunit >RAM:x` from the window's shell reads the window's unit. */
#include <stdio.h>
#include <exec/memory.h>
#include <exec/io.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <devices/conunit.h>
#include <intuition/intuition.h>
#include <graphics/text.h>
#include <proto/exec.h>
#include <proto/dos.h>

int main(void)
{
    struct InfoData *id = AllocMem(sizeof(*id), MEMF_PUBLIC | MEMF_CLEAR);
    struct FileHandle *h = (struct FileHandle *)BADDR(Input());
    struct IOStdReq *io;
    struct ConUnit *cu;
    struct Window *win;
    if (!id || !h->fh_Type || !DoPkt(h->fh_Type, ACTION_DISK_INFO, MKBADDR(id), 0, 0, 0, 0)) {
        printf("romunit: DISK_INFO failed\n");
        return 20;
    }
    io = (struct IOStdReq *)id->id_InUse;
    win = (struct Window *)id->id_VolumeNode;
    if (!io || !io->io_Unit) {
        printf("romunit: no unit\n");
        return 20;
    }
    cu = (struct ConUnit *)io->io_Unit;
    printf("UNIT XROrigin=%d YROrigin=%d XRSize=%d YRSize=%d XRExtant=%d YRExtant=%d XMax=%d YMax=%d XCP=%d YCP=%d\n",
           cu->cu_XROrigin, cu->cu_YROrigin, cu->cu_XRSize, cu->cu_YRSize, cu->cu_XRExtant, cu->cu_YRExtant,
           cu->cu_XMax, cu->cu_YMax, cu->cu_XCP, cu->cu_YCP);
    printf("FONT unit=%dx%d", cu->cu_Font ? cu->cu_Font->tf_XSize : -1, cu->cu_Font ? cu->cu_Font->tf_YSize : -1);
    if (win)
        printf(" WIN w=%d h=%d bl=%d bt=%d br=%d bb=%d rpfont=%dx%d\n", (int)win->Width, (int)win->Height, (int)win->BorderLeft,
               (int)win->BorderTop, (int)win->BorderRight, (int)win->BorderBottom, (int)win->RPort->Font->tf_XSize,
               (int)win->RPort->Font->tf_YSize);
    else
        printf(" WIN none\n");
    FreeMem(id, sizeof(*id));
    return 0;
}
