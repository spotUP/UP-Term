/* condevscroll [N] [SECONDS] -- SCROLL-CONDEV-OWNWIN: a program's own
 * Intuition window with console.device (CONU_SNIPMAP) attached, N numbered
 * lines (default 300, enough to scroll many times), then the window stays
 * open for SECONDS (default 60) or until CTRL-C so the screen can be read.
 * Last line written: "LINE <N> END". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exec/memory.h>
#include <exec/io.h>
#include <devices/console.h>
#include <devices/conunit.h>
#include <intuition/intuition.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/dos.h>

struct IntuitionBase *IntuitionBase;

int main(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 300, secs = argc > 2 ? atoi(argv[2]) : 60, i;
    struct MsgPort *p = CreateMsgPort();
    struct IOStdReq *io = p ? (struct IOStdReq *)CreateIORequest(p, sizeof(struct IOStdReq)) : 0;
    struct Window *w;
    char line[48];
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 37);
    if (!io || !IntuitionBase)
        return 20;
    w = OpenWindowTags(0, WA_Left, 0, WA_Top, 20, WA_Width, 600, WA_Height, 300,
                       WA_Title, (ULONG)"condevscroll: console.device in own window",
                       WA_DragBar, TRUE, WA_SimpleRefresh, TRUE, WA_IDCMP, 0, TAG_DONE);
    if (!w)
        return 20;
    io->io_Data = w;
    io->io_Length = sizeof(struct Window);
    if (OpenDevice((STRPTR)"console.device", CONU_SNIPMAP, (struct IORequest *)io, 0)) {
        CloseWindow(w);
        return 20;
    }
    for (i = 1; i <= n; i++) {
        sprintf(line, "LINE %d%s\r\n", i, i == n ? " END" : "");
        io->io_Command = CMD_WRITE;
        io->io_Data = line;
        io->io_Length = strlen(line);
        DoIO((struct IORequest *)io);
    }
    for (i = 0; i < secs * 5 && !(SetSignal(0, 0) & SIGBREAKF_CTRL_C); i++)
        Delay(10);
    CloseDevice((struct IORequest *)io);
    CloseWindow(w);
    DeleteIORequest((struct IORequest *)io);
    DeleteMsgPort(p);
    CloseLibrary((struct Library *)IntuitionBase);
    return 0;
}
