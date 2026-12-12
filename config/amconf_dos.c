/* amconf_dos: the DOS side of Patina's settings file (amconf_core.h). Linked by the commodity, patina-gui
 * and patina-index. */
#include <dos/dos.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include "amconf_dos.h"
#include <dos/dosextens.h>
#include "../prefs/prefs_dos.h"

/* Reads and listings run with requesters off (pr_WindowPtr -1, as upassign.h does): a path on an unassigned
 * volume (Flat: after `Assign Flat: REMOVE`) is a missing file, not a "Please insert volume" requester that
 * hangs the caller (PFP-18). */
static long dos_read(void *ctx, const char *path, char *buf, long cap)
{
    struct Process *me = (struct Process *)FindTask(0);
    APTR oldwin = me->pr_WindowPtr;
    BPTR f;
    LONG got = -1;
    (void)ctx;
    me->pr_WindowPtr = (APTR)-1;
    f = Open((STRPTR)path, MODE_OLDFILE);
    if (f) {
        got = Read(f, buf, cap);
        Close(f);
        if (got < 0)
            got = 0;
    }
    me->pr_WindowPtr = oldwin;
    return got;
}

static int dos_dir(const prefs_paths *p, int t)
{
    return prefs_dos_dir(p, t);
}

static int dos_list(const char *dir, void (*add)(void *ud, const char *file), void *ud)
{
    struct Process *me = (struct Process *)FindTask(0);
    APTR oldwin = me->pr_WindowPtr;
    BPTR lock;
    struct FileInfoBlock *fib;
    int ok = 0;
    me->pr_WindowPtr = (APTR)-1;
    lock = Lock((STRPTR)dir, ACCESS_READ);
    if (lock) {
        fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, 0);
        if (fib) {
            if (Examine(lock, fib)) {
                ok = 1;
                while (ExNext(lock, fib))
                    if (fib->fib_DirEntryType < 0)
                        add(ud, (const char *)fib->fib_FileName);
            }
            FreeDosObject(DOS_FIB, fib);
        }
        UnLock(lock);
    }
    me->pr_WindowPtr = oldwin;
    return ok;
}

static void *dos_alloc(unsigned long n)
{
    return AllocVec(n, MEMF_ANY);
}

static void dos_release(void *p)
{
    FreeVec(p);
}

static const amconf_io dos_io = { &prefs_dos_fs, dos_read, dos_dir, dos_list, dos_alloc, dos_release };

const amconf_io *amconf_dos_io(void)
{
    return &dos_io;
}

am_prefs *amconf_borrow(void)
{
    return amconf_borrow_with(&dos_io);
}

void amconf_return(am_prefs *p)
{
    amconf_return_with(&dos_io, p);
}

int amconf_load(am_prefs *out)
{
    return amconf_load_with(&dos_io, out);
}

int amconf_save(const am_prefs *p, int keep, int *failed)
{
    return amconf_save_with(&dos_io, p, keep, failed);
}

int amconf_save_fields(am_prefs *cur, int *src, const prefs_fields *f, int keep, int *failed)
{
    return amconf_save_fields_with(&dos_io, cur, src, f, keep, failed);
}

int amconf_migrate(void)
{
    return amconf_migrate_with(&dos_io);
}
