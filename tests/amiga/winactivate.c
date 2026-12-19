/* winactivate -- ActivateWindow() on one window and nothing else (a rig tool, not shipped). Wasabi's own "window to
 * front" also calls WindowToFront, so it cannot show whether the window manager raises the active window.
 *   winactivate HEXADDR   rc 0 = asked Intuition, 5 = no such window, 10 = wrong arguments */
#include <stdlib.h>
#include <intuition/intuitionbase.h>
#include <proto/exec.h>
#include <proto/intuition.h>

struct IntuitionBase *IntuitionBase;

int main(int argc, char **argv)
{
    struct Window *want, *w = NULL;
    struct Screen *s;
    ULONG lock;
    if (argc != 2 || !(want = (struct Window *)strtoul(argv[1], NULL, 16)))
        return 10;
    if (!(IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 37)))
        return 20;
    lock = LockIBase(0);
    for (s = IntuitionBase->FirstScreen; s && !w; s = s->NextScreen)
        for (w = s->FirstWindow; w && w != want; w = w->NextWindow)
            ;
    UnlockIBase(lock);
    if (w)
        ActivateWindow(w);
    CloseLibrary((struct Library *)IntuitionBase);
    return w ? 0 : 5;
}
