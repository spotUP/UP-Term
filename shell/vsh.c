/* vsh -- a Unix-style shell for AmigaOS 3.x (vtcon phase S).
 *
 * The grammar, expansion and control logic are the portable core
 * (sh_parse.c, sh_expand.c, sh_exec.c); this file is the AmigaDOS side:
 * streams are DOS file handles, pipes are PTY: pipes (PIPE: without PTY:), commands run
 * through SystemTags (Resident commands, C:, the path, files), and
 * background or pipelined commands in a small runner process each, which
 * reports the exit status back on a message port.
 *
 * Lines are read in cooked mode, so XCON's line editor gives history,
 * Ctrl-R search, suggestions and completion. */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <dos/dosextens.h>
#include <dos/var.h>
#include <ctype.h>
#include <proto/exec.h>
#include <devices/timer.h>
#include <proto/dos.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <intuition/intuition.h>
#include <workbench/startup.h>
#include <workbench/workbench.h>
#include <stdlib.h>
#include <string.h>
#include "sh_exec.h"
#include "sh_pipe.h"
#include "sh_ixargv.h"
#include "sh_jobgone.h"
#include "sh_own.h"
#include "vsh_cmdline.h"
#include "../handler/vtcon_packets.h"
#include "../tty/ldisc.h"
#include "../tty/bmsg.h"
#include "../tty/qmark.h"
#define UPASSIGN_DOS
#include "../config/upassign.h"
#include "../config/termurl.h"
#define SEGSTACK_DOS
#define CMDPATH_DOS
#include "../config/cmdpath.h"
#include "../config/segstack.h"
#include "upterm_version.h"

#ifdef VSH_DEBUG
/* A trace on the serial port (the rig captures it in build/rig/serial.log). */
void vsh_rawputchar(__reg("a6") struct ExecBase *, __reg("d0") UBYTE) = "\tjsr\t-516(a6)";
static void tr(const char *s, long a, long b)
{
    static const char hex[] = "0123456789abcdef";
    struct ExecBase *eb = *(struct ExecBase **)4L;
    long v[2];
    int i, k;
    v[0] = a;
    v[1] = b;
    vsh_rawputchar(eb, 'V');
    vsh_rawputchar(eb, ' ');
    while (*s)
        vsh_rawputchar(eb, (UBYTE)*s++);
    for (i = 0; i < 2; i++) {
        vsh_rawputchar(eb, ' ');
        for (k = 28; k >= 0; k -= 4)
            vsh_rawputchar(eb, (UBYTE)hex[(v[i] >> k) & 15]);
    }
    vsh_rawputchar(eb, '\n');
}
#define TR(s, a, b) tr(s, (long)(a), (long)(b))
#else
#define TR(s, a, b)
#endif

static const char version[] = "$VER: vsh " UPTERM_VERSION " (" UPTERM_DATE ")";
/* the stack vsh wants: AmigaOS 3.2 and 4 start it with that, and so does
 * a vsh it runs; otherwise it swaps to 64 KB itself (main) */
static const char stack_cookie[] = "$STACK: 262144";

/* ---- the OS layer ------------------------------------------------------------- */

/* Every external command runs in a runner process of its own. A command
 * file found on disk is loaded here and run by RunCommand in the runner,
 * as the AmigaDOS Shell runs commands in its process: then the runner is
 * the command's process, and Ctrl-C can be passed on to it. Resident
 * commands and scripts go through SystemTags in the runner instead. */
typedef struct job {
    struct Message msg;
    char *cmd;              /* the whole line, for SystemTags */
    char *name;             /* the program name (SetProgramName) */
    char *args;             /* its argument string, ending in \n */
    BPTR seg;               /* the loaded command, or 0: SystemTags */
    BPTR home;              /* its directory, its PROGDIR: (a lock, or 0) */
    ULONG stack;            /* its stack for RunCommand */
    BPTR in, out, err;
    BPTR term_in, term_out; /* the shell's own input and output: its terminal, the runner's CLI streams */
    int close_in, close_out, close_err;
    struct Task *task;      /* the runner, while it runs */
    char tname[32];         /* the runner's task name, unique per job (runner_alive); CreateNewProc copies it */
    int has_child;          /* the command goes through SystemTags: a Shell process of its own (job_child) */
    int child_seen;         /* that process has been seen to exist (job_gone) */
    ULONG pend_sig;         /* a break job_signal could not deliver to the child, it not existing yet (job_flush_sig) */
    char *env;              /* exported variables: name\0value\0 ... \0 */
    char *ixvar;            /* the argv of the ixemul program a Shell starts for it (sh_ixargv.h) ... */
    long ixvarlen;          /* ... its bytes, the local variable __ixargv of the runner */
    sh_shell *sub;          /* a subshell: this shell clone runs tree with io */
    sh_parse *tree;
    sh_io io;
    int done;               /* set (under Forbid) as the runner ends */
    LONG rc;
    LONG ioerr;             /* the runner's IoErr() when the command ended (the secondary result), for why */
    struct Task *held;      /* its process, whose console reads wait (stopped, bg) */
    vt_termios tios;        /* the console's termios when it was suspended ... */
    int tios_saved;         /* ... if the job had set one (S8) */
    int tios_restored;      /* fg put it back: the prompt takes the Amiga mode again */
    struct job *next;       /* the runners not yet reaped (live_jobs) */
    /* bg_own_stream: the job's own handle on the shell's out (0) and err (1), the shell's handle it
     * copies, and where the job's handle ended when it was closed (-1: not yet). The shell, when it
     * reaps the job, moves its handle on to that end (bg_reaped): `echo a & wait; echo b` >file */
    BPTR bg_dup[2], bg_src[2];
    LONG bg_end[2];
} job;

/* The runners the shell has started and not reaped. A runner is a process running this program's
 * own code, so a shell that ends first (`vsh -c "cmd &"`) must not let its code or its reply port go
 * under it: orphan_jobs hands them over. Changed under Forbid. */
static job *live_jobs;

/* shell/vsh_mem.c: the heap outlives the shell while an orphaned subshell still uses it */
void vsh_heap_hold(void);
void vsh_heap_release(void);

/* The pipes vsh made. AmigaOS has no SIGPIPE: a PIPE: writer whose reader
 * has gone blocks for ever (rig: List | less, q, and the shell never came
 * back; a PTY: pipe drops what it writes, and it writes on). So closing a read end reads the pipe dry, which lets a blocked
 * Write return, and a writer that writes to it gets Ctrl-C (sh_pipe.h). */
typedef sh_pipe_rec pipe_rec; /* handles and jobs are kept as void * (shell/sh_pipe.h) */

static pipe_rec pipe_tab[32];

/* Which handles line reads take a byte at a time (os_read_line): a handle
 * and its handler's port (a PIPE: handler process serves one open, so a
 * reused handle with another port is another stream). */
static struct {
    BPTR fh;
    struct MsgPort *port;
    int stream;
} rl_kind[8];
static int rl_next;

/* Name j's task "<prefix> <n>", <n> counting up for the shell's whole life: never a repeat, as a freed
 * job's address is (runner_alive tells the runner from a later task at its address by this name). */
static const char *job_tname(job *j, const char *prefix)
{
    static unsigned long serial;
    sh_job_tname(j->tname, prefix, ++serial);
    return j->tname;
}

/* The Shell process SystemTags made for a Resident command or a script: SystemTags ignores NP_Name, so it is found as
 * a CLI process on the job's input handle that is neither the runner nor the shell nor another vsh
 * runner (sh_child_is; NP_ExitData cannot carry the job: AmiTCP programs read it, VSH-EXT-RC161).
 * 0 when there is none now. Call under Forbid. */
static struct Task *job_child(job *j)
{
    struct Node *n;
    struct List *l[2];
    int i;
    l[0] = &SysBase->TaskReady;
    l[1] = &SysBase->TaskWait;
    struct Task *self = FindTask(0);
    if (!j->has_child)
        return 0;
    for (i = 0; i < 2; i++)
        for (n = l[i]->lh_Head; n->ln_Succ; n = n->ln_Succ) {
            struct Process *p = (struct Process *)n;
            struct CommandLineInterface *cli;
            int isp = n->ln_Type == NT_PROCESS;
            cli = (isp && p->pr_CLI) ? (struct CommandLineInterface *)BADDR(p->pr_CLI) : 0;
            if (sh_child_is(isp, cli != 0, cli ? (unsigned long)cli->cli_StandardInput : 0,
                            (unsigned long)j->in, n == (struct Node *)j->task, n == (struct Node *)self,
                            n->ln_Name))
                return (struct Task *)n;
        }
    return 0;
}

/* A break (Ctrl-C, or ^\ as CTRL_E) to a running job: its runner, which
 * is the command's process for a loaded command, and the Shell process
 * SystemTags spawned for a Resident command or a script (job_child).
 * Call under Forbid. */
static void job_signal(job *j, ULONG sig)
{
    struct Task *t;
    if (j->done)
        return;
    Signal(j->task, sig);
    if ((t = job_child(j)) != 0)
        Signal(t, sig);
    else if (j->has_child)
        j->pend_sig |= sig; /* `script & kill %1`: SystemTags has not made the child yet (job_flush_sig) */
}

/* Send the break kept by job_signal to the SystemTags child once it exists, and forget it (also when the
 * job ended). Called from job_gone, which the wait loop and the done check run under Forbid. */
static void job_flush_sig(job *j)
{
    struct Task *t;
    if (j->done) {
        j->pend_sig = 0;
        return;
    }
    if (!j->pend_sig)
        return;
    t = job_child(j);
    if (!sh_flush_pending(j->pend_sig, t != 0))
        return;
    Signal(t, j->pend_sig);
    j->pend_sig = 0;
}

static void job_break(job *j)
{
    job_signal(j, SIGBREAKF_CTRL_C);
}

/* A Unix signal to the job's process through ixkill (vsh cannot send
 * one itself): 0 when it went out, -1 when the job is no ixemul process
 * (a native command cannot be stopped) or ixkill is missing. */
/* The job's process: the runner for a loaded command, the Shell process
 * SystemTags made for a Resident command or a script; 0 when it ended. */
static struct Task *job_process(job *j)
{
    struct Task *t;
    Forbid();
    t = j->done ? 0 : (j->has_child ? job_child(j) : j->task);
    Permit();
    return t;
}

static int resolve(const char *name, const char *path, BPTR *seg, char *found, long max, int *ixres, BPTR *home);
static int same_name(const char *a, const char *b);

/* The ixkill that sends a Unix signal (vsh itself cannot call ixemul): the one beside vsh first (the kit
 * has both in C:; a vsh run from another drawer, the rig's VTC:vsh, has its ixkill there and none in C:,
 * and kill -9 on a job said "No such process"), else where the shell finds a command (path: $PATH,
 * then the Shell's path and C:). 0 when there is none: kill names that, not "No such process". Found
 * once and kept; not found is looked up again next time (it may have been installed since). */
static const char *ixkill_name(const char *path)
{
    static char name[200]; /* shared by vsh's processes: built aside, published once under Forbid */
    char t[200], found[200];
    struct Process *me;
    BPTR l, seg;
    if (name[0])
        return name;
    t[0] = 0;
    me = (struct Process *)FindTask(0);
    if (me->pr_HomeDir && NameFromLock(me->pr_HomeDir, (STRPTR)t + 1, sizeof(t) - 10) &&
        AddPart((STRPTR)t + 1, (STRPTR)"ixkill", sizeof(t) - 10) &&
        (l = Lock((STRPTR)t + 1, SHARED_LOCK)) != 0) {
        UnLock(l);
        t[0] = '"';
        strcat(t, "\"");
    } else {
        if (resolve("ixkill", path, &seg, found, sizeof(found), 0, 0) < 0)
            return 0;
        if (seg)
            UnLoadSeg(seg);
        if (found[0]) {
            t[0] = '"';
            strcpy(t + 1, found);
            strcat(t, "\"");
        } else
            strcpy(t, "ixkill");
    }
    Forbid();
    if (!name[0])
        strcpy(name, t);
    Permit();
    return name;
}

static const char ixkill_missing[] = "ixkill not found: looked beside vsh, in $PATH, the Shell's path and C: "
                                     "(without it only INT, QUIT, HUP and TERM reach a command)";

static long os_now(void *os, long *usec);
static void runner(void);
static char *job_dup(const char *s);
static void job_close_streams(job *j);
static void job_strings_free(job *j);
static void job_free(job *j);
static ULONG command_stack(BPTR seg);
static ULONG wait_or_tick(ULONG mask);
static int replied(struct MsgPort *port, job *j);
static int orphans;

/* 0 when the signal went out, -1 when it did not (the task ended, or ixkill found no ixemul process
 * there, or ixkill did not answer in time or the sender was interrupted), SH_SIG_NOSENDER when there is
 * no ixkill to send it.
 *
 * ixkill runs as a hidden job (a runner with SystemTags, as a Resident command does), not in a
 * synchronous SystemTags of the shell's own: ixkill is an ixemul program and its start needs lower
 * priority tasks (ramlib), which a target busy at the sender's priority starves. A synchronous call then
 * kept the sender, deaf to Ctrl-C, for as long as the target ran (s33 VSH-KILL-TERM-NATIVE-HANG). Here
 * the shell waits for the runner's reply, Ctrl-C or SH_KILL_LIMIT_MS (sh_killwait). On a break or the
 * limit the job is abandoned the way orphan_jobs abandons one: its reply port is cleared, the runner
 * ends when ixkill ends and frees the job (and its NIL: streams) itself, the program's code stays
 * loaded for it (orphans). The Ctrl-C is raised again for the interpreter, as os_wait does. */
static int task_unix_signal(struct MsgPort *port, struct Task *t, const char *sig, const char *path)
{
    char cmd[256];
    static const char hex[] = "0123456789abcdef";
    const char *ixkill;
    unsigned long a;
    int i, k, verdict, broke = 0;
    long usec, t0, rc;
    job *j;
    struct Process *p;
    if (!t)
        return -1;
    if (!(ixkill = ixkill_name(path)))
        return SH_SIG_NOSENDER;
    a = (unsigned long)t;
    strcpy(cmd, ixkill);
    strcat(cmd, " -");
    strcat(cmd, sig);
    strcat(cmd, " 0x");
    k = (int)strlen(cmd);
    for (i = 0; i < 8; i++)
        cmd[k++] = hex[(a >> (28 - 4 * i)) & 15];
    cmd[k] = 0;
    j = (job *)AllocVec(sizeof(job), MEMF_PUBLIC | MEMF_CLEAR);
    if (!j)
        return -1;
    j->cmd = job_dup(cmd);
    j->in = Open((STRPTR)"NIL:", MODE_OLDFILE);
    j->out = Open((STRPTR)"NIL:", MODE_NEWFILE);
    j->close_in = j->in != 0;
    j->close_out = j->out != 0;
    j->stack = command_stack(0);
    j->has_child = 1;
    j->msg.mn_ReplyPort = port;
    j->msg.mn_Length = sizeof(job);
    p = j->cmd ? CreateNewProcTags(NP_Entry, (ULONG)runner, NP_Name, (ULONG)job_tname(j, "vsh job"), NP_StackSize,
                                   8000, NP_Cli, TRUE, NP_CopyVars, FALSE, TAG_END)
               : 0;
    if (!p) {
        job_close_streams(j);
        job_strings_free(j);
        FreeVec(j);
        return -1;
    }
    j->task = &p->pr_Task;
    Forbid();
    j->next = live_jobs;
    live_jobs = j;
    Permit();
    PutMsg(&p->pr_MsgPort, &j->msg);
    t0 = os_now(0, &usec);
    for (;;) {
        ULONG got;
        long el;
        int isr;
        Forbid();
        isr = replied(port, j);
        Permit();
        el = (os_now(0, &usec) - t0) * 1000L;
        verdict = sh_killwait(isr, broke, el, SH_KILL_LIMIT_MS);
        if (verdict != SH_KW_WAIT)
            break;
        got = wait_or_tick((1UL << port->mp_SigBit) | SIGBREAKF_CTRL_C);
        if (got & SIGBREAKF_CTRL_C)
            broke = 1;
    }
    if (verdict == SH_KW_DONE) {
        Forbid();
        Remove(&j->msg.mn_Node);
        Permit();
        rc = j->rc;
        job_free(j);
        if (broke)
            SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
        return rc == 0 ? 0 : -1;
    }
    /* abandoned: decided under Forbid against the runner's own reply, which also runs under Forbid */
    Forbid();
    if (replied(port, j)) {
        Remove(&j->msg.mn_Node);
        Permit();
        rc = j->rc;
        job_free(j);
    } else {
        j->msg.mn_ReplyPort = 0;
        orphans++;
        Permit();
        rc = -1;
    }
    if (broke)
        SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
    return rc == 0 ? 0 : -1;
}

static int job_unix_signal(struct MsgPort *port, job *j, const char *sig, const char *path)
{
    return task_unix_signal(port, job_process(j), sig, path);
}

/* The console's termios, if a program set one (TCGETA's Res2, see
 * vtcon_packets.h); 0 when it is in the Amiga mode or no vtcon console. */
static int console_termios(vt_termios *t)
{
    struct FileHandle *fh = (struct FileHandle *)BADDR(Input());
    if (!fh || !fh->fh_Type)
        return 0;
    return DoPkt(fh->fh_Type, ACTION_VTCON_TCGETA, fh->fh_Arg1, (LONG)t, 0, 0, 0) && IoErr() == 1;
}

/* Reads from process t wait while held (a stopped or background job:
 * ACTION_VTCON_HOLD); a console that does not know it refuses. */
static void console_hold(struct Task *t, int on)
{
    struct FileHandle *fh = (struct FileHandle *)BADDR(Input());
    if (t && fh && fh->fh_Type)
        DoPkt(fh->fh_Type, ACTION_VTCON_HOLD, fh->fh_Arg1, (LONG)t, on, 0, 0);
}

static void console_set_termios(const vt_termios *t)
{
    struct FileHandle *fh = (struct FileHandle *)BADDR(Input());
    if (fh && fh->fh_Type)
        DoPkt(fh->fh_Type, ACTION_VTCON_TCSETA, fh->fh_Arg1, (LONG)t, LD_TCSANOW, 0, 0);
}

/* Close a stream; every close of a stream vsh handed out comes here. */
static void close_stream(BPTR fh)
{
    pipe_rec *pr = 0;
    int i;
    if (!fh)
        return;
    {
        /* a job's own handle on a shell stream (bg_own_stream): where it ended, for the shell's
         * reap (bg_reaped); a shell stream a job copied: gone, nothing to move on at the reap */
        job *j, *dup = 0;
        int k, dk = 0;
        Forbid();
        for (j = live_jobs; j; j = j->next)
            for (k = 0; k < 2; k++) {
                if (j->bg_src[k] == fh)
                    j->bg_src[k] = 0;
                if (j->bg_dup[k] == fh) {
                    j->bg_dup[k] = 0;
                    dup = j;
                    dk = k;
                }
            }
        Permit();
        if (dup) {
            LONG end;
            Flush(fh);
            end = Seek(fh, 0, OFFSET_CURRENT);
            Forbid();
            dup->bg_end[dk] = end;
            Permit();
        }
    }
    Forbid();
    for (i = 0; i < 8; i++)
        if (rl_kind[i].fh == fh)
            rl_kind[i].fh = 0;
    for (i = 0; i < 32; i++)
        if (pipe_tab[i].rd == (void *)fh || pipe_tab[i].wr == (void *)fh)
            pr = &pipe_tab[i];
    if (pr && pr->rd == (void *)fh) {
        int drain = sp_reader_closed(pr);
        Permit();
        if (drain) {
            static char sink[512]; /* only read into, never used: shared is fine */
            LONG n;
            while ((n = Read(fh, sink, sizeof(sink))) > 0) {
                Forbid();
                if (sp_drained(pr, (long)n))
                    job_break((job *)pr->writer);
                Permit();
            }
        }
        Forbid();
        pr->rd = 0;
    } else if (pr) {
        sp_writer_gone(pr);
    }
    Permit();
    Close(fh);
}

static BPTR lock_name(const char *path, char *used, int max);

/* Is the shell running a script (not SO_INTERACTIVE: a file, -c, piped input)? Set once sh_invoke has
 * read the options, which never change it afterwards; subshells are processes in this address space and
 * share it, so $( ) and a function or sourced file at a prompt read names as the prompt does. */
static int in_script;

/* name (no colon) is a volume, assign or device of this machine: the DOS list, never a Lock, which could
 * ask for a disk. */
static int has_volume(const char *name)
{
    const ULONG kinds = LDF_DEVICES | LDF_VOLUMES | LDF_ASSIGNS;
    int there = FindDosEntry(LockDosList(kinds | LDF_READ), (STRPTR)name, kinds) != 0;
    UnLockDosList(kinds | LDF_READ);
    return there;
}

/* The process's requesters off ("insert volume"); gives what pr_WindowPtr is to be set back to. */
static APTR no_requesters(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    APTR win = me->pr_WindowPtr;
    me->pr_WindowPtr = (APTR)-1;
    return win;
}

static sh_fh os_open(void *os, const char *path, int mode)
{
    BPTR fh;
    char p[256], other[256];
    const char *vol = path, *slash = strrchr(path, '/');
    APTR win = ((struct Process *)FindTask(0))->pr_WindowPtr;
    (void)os;
    while (*vol == '/')
        vol++; /* "//vol/x" is "/vol/x" to ixemul (sh_unix_root) */
    /* p: "./x" and "../x" as AmigaDOS names them (AmigaDOS has no "." entry: ". ./e.sh" and
     * ENV=./e.sh could not open a file that was there) */
    if (sh_slash_name(path, in_script, has_volume, p, sizeof(p))) {
        no_requesters(); /* the volume may be one whose disk is not in a drive */
    } else if (path[0] == '/' && p[0] == '/' && *vol) {
        /* "/vol/x" as Unix means it when the Amiga meaning (the parent's
         * x) has nothing there: the file itself, or for a new file its
         * directory */
        BPTR l;
        char dir[256];
        if ((l = lock_name(path, other, sizeof(other))) != 0) {
            UnLock(l);
            strcpy(p, other);
        } else if (mode != SH_OPEN_READ && slash > vol && slash - path < (long)sizeof(dir)) {
            memcpy(dir, path, (size_t)(slash - path));
            dir[slash - path] = 0;
            if ((l = lock_name(dir, other, sizeof(other))) != 0) {
                UnLock(l);
                if (strchr(other, ':') && other[0] != '/') {
                    AddPart((STRPTR)other, (STRPTR)(slash + 1), sizeof(other));
                    strcpy(p, other);
                }
            }
        }
    }
    fh = Open((STRPTR)p, mode == SH_OPEN_READ ? MODE_OLDFILE : mode == SH_OPEN_WRITE ? MODE_NEWFILE : MODE_READWRITE);
    ((struct Process *)FindTask(0))->pr_WindowPtr = win;
    if (fh && mode == SH_OPEN_APPEND)
        Seek(fh, 0, OFFSET_END);
    return (sh_fh)fh;
}

static int os_remove(void *os, const char *path)
{
    char an[256];
    BPTR lock;
    APTR win;
    int ok;
    (void)os;
    /* the file os_open made by this name (it was the Amiga meaning alone) */
    if ((lock = lock_name(path, an, sizeof(an))) != 0)
        UnLock(lock);
    win = no_requesters();
    ok = DeleteFile((STRPTR)an) != 0;
    ((struct Process *)FindTask(0))->pr_WindowPtr = win;
    return ok ? 0 : -1;
}

/* where process substitution puts its files: T: (RAM: when no T: is assigned) */
static const char *os_tmpdir(void *os)
{
    BPTR l = Lock((STRPTR)"T:", ACCESS_READ);
    (void)os;
    if (!l)
        return "RAM:";
    UnLock(l);
    return "T:";
}

static void os_close(void *os, sh_fh fh)
{
    (void)os;
    close_stream((BPTR)fh);
}

static long pipes;

static void hex_cat(char *s, unsigned long k)
{
    char digits[12];
    int d = 0;
    do
        digits[d++] = "0123456789abcdef"[k & 15];
    while ((k >>= 4) && d < 8);
    while (d)
        strncat(s, &digits[--d], 1);
}

/* A pipe on PTY: (handler/pty_name.h): a Read answers with what the pipe
 * holds. PIPE: (Queue-Handler) holds a Read until its whole length is there
 * or the writer closes: `coproc cat` never got its line (cat reads 4096
 * bytes), and a pipeline's reader saw nothing until 4 KB had been written
 * (rig: tests/amiga/pipeprobe). 0 when PTY: is not mounted (no "insert
 * volume" requester) or its handler has no pipes: then PIPE: it is. */
static int pty_pipe(sh_fh *rd, sh_fh *wr)
{
    char name[32];
    struct DosList *dl;
    int i, mounted;
    dl = LockDosList(LDF_DEVICES | LDF_READ);
    mounted = FindDosEntry(dl, (STRPTR)"PTY", LDF_DEVICES) != 0;
    UnLockDosList(LDF_DEVICES | LDF_READ);
    if (!mounted)
        return 0;
    for (i = 0; i < 16; i++) {
        long n;
        Forbid();
        n = ++pipes;
        Permit();
        strcpy(name, "PTY:v");
        hex_cat(name, (unsigned long)FindTask(0));
        hex_cat(name, (unsigned long)n & 0xffff); /* the id: 15 characters at most */
        strcat(name, "/w");
        *wr = (sh_fh)Open((STRPTR)name, MODE_NEWFILE);
        if (*wr)
            break;
        if (IoErr() != ERROR_OBJECT_IN_USE)
            return 0;
    }
    if (!*wr)
        return 0;
    name[strlen(name) - 1] = 'r';
    *rd = (sh_fh)Open((STRPTR)name, MODE_OLDFILE);
    if (!*rd) {
        Close((BPTR)*wr);
        *wr = 0;
        return 0;
    }
    return 1;
}

static int os_pipe(void *os, sh_fh *rd, sh_fh *wr)
{
    char name[48];
    long k;
    (void)os;
    *rd = *wr = 0;
    if (!pty_pipe(rd, wr)) {
        strcpy(name, "PIPE:vsh.");
        hex_cat(name, (unsigned long)FindTask(0));
        strcat(name, ".");
        Forbid();
        k = ++pipes;
        Permit();
        hex_cat(name, (unsigned long)k);
        *wr = (sh_fh)Open((STRPTR)name, MODE_NEWFILE);
        *rd = (sh_fh)Open((STRPTR)name, MODE_OLDFILE);
        if (!*wr || !*rd) {
            if (*wr)
                Close((BPTR)*wr);
            if (*rd)
                Close((BPTR)*rd);
            return -1;
        }
    }
    Forbid();
    for (k = 0; k < 32; k++)
        if (!pipe_tab[k].rd && !pipe_tab[k].wr) {
            sp_init(&pipe_tab[k], (void *)*rd, (void *)*wr);
            break;
        }
    Permit();
    return 0;
}

static int is_stream(BPTR fh);

/* A command's own handle on the shell's stream `shared` (0: the shell has none there): "*" opened at
 * the port sh_own_port names, the handler of that stream when it is interactive. On a pseudo-terminal
 * that is the pty's slave, not pr_ConsoleTask, the window the shell was started from (`ptyrun /bin/sh
 * -c "sed p"`: sed read the window). 0 when it is a file or a pipe (the caller shares the handle) or
 * the open failed. */
static BPTR own_handle(BPTR shared, LONG mode)
{
    struct Process *me = (struct Process *)FindTask(0);
    struct MsgPort *port, *old;
    BPTR fh;
    port = (struct MsgPort *)sh_own_port(shared ? ((struct FileHandle *)BADDR(shared))->fh_Type : 0, shared != 0,
                                         shared && IsInteractive(shared), me->pr_ConsoleTask);
    if (!port)
        return 0;
    old = SetConsoleTask(port);
    fh = Open((STRPTR)"*", mode);
    SetConsoleTask(old);
    return fh;
}

/* A background command's own handle on the shell's non-interactive stream `shared` (VSH-JOB-SIGNALS).
 * A job can outlive the shell, and an AmigaDOS handle has no reference count: whoever ran the shell
 * Closes it when the shell returns (wasabid's T:wasabi-run-N after `sh -c "cmd &"`), and a borrowed
 * handle is then freed memory. A killed ixemul job writes "Terminated" to it and waits for ever.
 * A file: a second handle on the same file (DupLockFromFH + OpenFromLock), at the shell's position
 * after a Flush. A file opened MODE_NEWFILE holds an exclusive lock that cannot be duplicated: its lock
 * is made shared first (ChangeMode). The offsets are separate, unlike Unix: `cmd & echo b` into one
 * file can overwrite instead of interleave. A stream without a lock (a PIPE: pipe, a handler without
 * ACTION_COPY_DIR_FH): NIL:. A second writer on a Queue-Handler pipe has no defined end of file and the
 * pipe's owner closes it when the shell ends; losing a background job's output there is safe, writing
 * through a freed handle is not. Never 0 unless NIL: cannot open. */
static BPTR bg_own_stream(job *j, int k, BPTR shared)
{
    BPTR lock, fh = 0;
    LONG pos;
    Flush(shared);
    pos = Seek(shared, 0, OFFSET_CURRENT);
    lock = DupLockFromFH(shared);
    if (!lock && ChangeMode(CHANGE_FH, shared, SHARED_LOCK))
        lock = DupLockFromFH(shared);
    if (lock) {
        fh = OpenFromLock(lock);
        if (!fh)
            UnLock(lock);
        else if (pos > 0)
            Seek(fh, pos, OFFSET_BEGINNING);
    }
    if (fh) {
        Forbid(); /* close_stream reads these from any process */
        j->bg_dup[k] = fh;
        j->bg_src[k] = shared;
        j->bg_end[k] = -1;
        Permit();
    }
    return fh ? fh : Open((STRPTR)"NIL:", MODE_NEWFILE);
}

/* The shell reaps job j (os_wait): its own handles on the shell's file streams (bg_own_stream) have
 * separate offsets, so the shell's handle is moved on to where the job's ended, if that is further.
 * Sequential output then never overwrites: `echo one; echo two & wait; echo three` >file is one two
 * three, as on Unix where the two share one offset. A shell handle closed since (close_stream cleared
 * bg_src) or a job handle not closed (bg_end -1) is left alone. Writes that run at the same time,
 * without a wait between, can still overwrite (separate offsets; accepted). */
static void bg_reaped(job *j)
{
    int k;
    for (k = 0; k < 2; k++) {
        BPTR src;
        LONG end, cur;
        Forbid();
        src = j->bg_src[k];
        end = j->bg_end[k];
        j->bg_src[k] = 0;
        Permit();
        if (!src || end < 0)
            continue;
        Flush(src);
        cur = Seek(src, 0, OFFSET_CURRENT);
        if (cur >= 0 && cur < end)
            Seek(src, end, OFFSET_BEGINNING);
    }
}

/* Where a command's input file is before it runs: -1 on a console or a pipe. RunCommand (and the Shell
 * of SystemTags) put the argument line into the input handle's buffer; an ixemul command flushes that
 * buffer unread when it ends, and a flush of unread bytes seeks the file BACK by their number. The
 * shell then read the end of its own input again: `ls /nonexist_q` in `vsh -s <file` sent the shell 12
 * bytes back (`!ls` repeated forever, fc listed twice, "vsh: ho: not found"). No command moves its
 * input before where it started: a position below that one is the argument line, and is undone.
 * The patched ixemul (ixemul-vtcon _cli_parse.c) now reads that copy out at startup, as ReadArgs
 * does, so its programs also start reading where the shell's line ended (`head -n 1` in `vsh -s`);
 * this stays for the programs that still leave it: a stock ixemul, a native command without ReadArgs. */
static long input_mark(BPTR in)
{
    if (!in || IsInteractive(in) || is_stream(in))
        return -1;
    Flush(in);
    return Seek(in, 0, OFFSET_CURRENT);
}

static void input_restore(BPTR in, long mark)
{
    if (mark < 0)
        return;
    Flush(in);
    if (Seek(in, 0, OFFSET_CURRENT) < mark)
        Seek(in, mark, OFFSET_BEGINNING);
}

/* The strings a runner reads (cmd, name, args, env, ixvar) are AllocVec memory, never malloc: vbcc's
 * library keeps every malloc block in one pool and deletes the pool at exit (vc.lib __EXIT_1_malloc ->
 * LibDeletePool), and an orphaned runner (orphan_jobs) reads them, and frees them, after the shell
 * has exited. Reading freed pool memory, then free() into a deleted pool, was the fault. */
static char *job_mem(long n)
{
    return (char *)AllocVec((ULONG)n, MEMF_ANY);
}

static char *job_dup(const char *s)
{
    char *d = s ? job_mem((long)strlen(s) + 1) : 0;
    if (d)
        strcpy(d, s);
    return d;
}

static void job_strings_free(job *j)
{
    FreeVec(j->name);
    FreeVec(j->args);
    FreeVec(j->cmd);
    FreeVec(j->env);
    FreeVec(j->ixvar);
}

/* A job's resources, once it has ended and its result is read (or nobody will read it). */
static void job_free(job *j)
{
    job **pp;
    Forbid();
    sp_job_gone(pipe_tab, 32, j); /* no pipe keeps the freed job as its writer (orphan and kill paths) */
    for (pp = &live_jobs; *pp; pp = &(*pp)->next)
        if (*pp == j) {
            *pp = j->next;
            break;
        }
    Permit();
    if (j->seg)
        UnLoadSeg(j->seg);
    if (j->home)
        UnLock(j->home);
    job_strings_free(j);
    FreeVec(j);
}

/* This program's code while orphaned runners still run in it (orphan_jobs takes it from cli_Module),
 * and how many of them there are. Changed under Forbid. */
static BPTR orphan_code;

/* An orphaned runner ends: the last one gives this program's code to DOS to unload once the runner
 * has returned (its own process's seglist array, entry 3, with PRF_FREESEGLIST, as for a process
 * started with NP_Seglist and NP_FreeSeglist). Unloading it here would pull the code from under the
 * return. The last call a runner makes. Entry 3 is not empty: for an NP_Entry process DOS puts a small
 * jump segment there, inside the seglist array's own allocation (size word 0, freed with the array, no
 * PRF_FREESEGLIST; Kickstart 40.68). Replacing it is safe; only a seglist DOS unloads itself is kept. */
static void orphan_end(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    BPTR *segs = (BPTR *)BADDR(me->pr_SegList);
    Forbid();
    if (--orphans == 0 && orphan_code && segs && !(me->pr_Flags & PRF_FREESEGLIST)) {
        segs[3] = orphan_code;
        me->pr_Flags |= PRF_FREESEGLIST;
        orphan_code = 0;
    }
    Permit();
}

/* Close the streams job j owns, once: each flag is cleared before its close, so a runner removed from
 * outside part way through leaves the rest to the shell (os_wait) and nothing is closed twice. */
static void job_close_streams(job *j)
{
    if (j->close_in) {
        j->close_in = 0;
        close_stream(j->in);
    }
    if (j->close_out) {
        j->close_out = 0;
        close_stream(j->out);
    }
    if (j->close_err) {
        j->close_err = 0;
        if (j->err != j->out)
            close_stream(j->err);
    }
}

static void runner(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    job *j;
    long mark;
    WaitPort(&me->pr_MsgPort);
    j = (job *)GetMsg(&me->pr_MsgPort);
    TR("runner start", j, me);
    /* the exported variables, as local variables of this process: the
     * command's own (a Shell SystemTags starts copies them) */
    if (j->env) {
        const char *e = j->env;
        while (*e) {
            const char *v = e + strlen(e) + 1;
            SetVar((STRPTR)e, (STRPTR)v, -1, GVF_LOCAL_ONLY);
            e = v + strlen(v) + 1;
        }
    }
    /* the argv of the ixemul program a Shell starts here (a Resident command, Run's command): the
     * Shell (and Run's CLI) copy this process's local variables into the program's process, which
     * takes it out (ixemul-vtcon cli_args.c); after the exported ones, so none of them replaces it */
    if (j->ixvar)
        SetVar((STRPTR)"__ixargv", (STRPTR)j->ixvar, j->ixvarlen, GVF_LOCAL_ONLY);
    /* its CLI carries the command's stack: a Shell SystemTags starts takes
     * its stack from there, and ixemul's stack extension reads it (it was
     * CreateNewProc's 8000, whatever vsh's stack said) */
    if (Cli())
        Cli()->cli_DefaultStack = (j->stack + 3) / 4;
    mark = input_mark(j->in);
    /* the runner has the shell's current directory (CreateNewProc copies it) */
    if (j->seg) {
        BPTR oin = SelectInput(j->in), oout = SelectOutput(j->out);
        /* the CLI's standard streams are the shell's terminal, as the Shell keeps them: a command
         * whose Input() is not cli_StandardInput takes its input as redirected. C:Type 47.4 (OS 3.2)
         * then takes its template without FROM, and `Type file` failed with "wrong number of
         * arguments" under the NIL: CreateNewProc put there (A1200, 2026-10-20). Put back before
         * the runner ends: the process's own end closes what it opened. */
        struct CommandLineInterface *cli = Cli();
        BPTR ostdin = cli ? cli->cli_StandardInput : 0, ostdout = cli ? cli->cli_StandardOutput : 0;
        if (cli && j->term_in)
            cli->cli_StandardInput = j->term_in;
        if (cli && j->term_out)
            cli->cli_StandardOutput = j->term_out;
        BPTR oerr = me->pr_CES;
        /* the command's seglist is in cli_Module while it runs, as the Shell has it, and what is still
         * there afterwards is what gets unloaded. A program that detaches (cback.o, which CygnusEd and
         * HiP link) takes its code by setting cli_Module to 0 and leaves a child running in it: freeing
         * j->seg under that child was a Guru / reboot loop from vsh, fine from AmigaShell. */
        BPTR omod = cli ? cli->cli_Module : 0;
        if (cli)
            cli->cli_Module = j->seg;
        BPTR ohome = j->home ? SetProgramDir(j->home) : 0;
        if (j->err)
            me->pr_CES = j->err;
        SetProgramName((STRPTR)j->name);
        /* its program directory (PROGDIR:) is the drawer it was loaded from, as the Shell gives it:
         * python3 finds its library beside its own file (sys.prefix from GetProgramDir) */
        j->rc = RunCommand(j->seg, j->stack, (STRPTR)j->args, (LONG)strlen(j->args));
        if (j->home)
            SetProgramDir(ohome);
        /* what the command left in its output's buffer goes out now, as the Shell does after a
         * command: the shell writes the same handle unbuffered (`List ...; echo x` printed x first) */
        Flush(j->out);
        if (j->err && j->err != j->out)
            Flush(j->err);
        TR("runcommand back", j, j->rc);
        if (cli) {
            j->seg = cli->cli_Module; /* 0 when the command took its code: nothing left to unload */
            cli->cli_Module = omod;
            cli->cli_StandardInput = ostdin;
            cli->cli_StandardOutput = ostdout;
        }
        me->pr_CES = oerr;
        SelectInput(oin);
        SelectOutput(oout);
    } else {
        /* a Shell process of its own: named, so Ctrl-C can find it, and
         * given the error stream (CreateNewProc takes NP_Error from V39) */
        j->rc = SystemTags((STRPTR)j->cmd, SYS_Input, j->in, SYS_Output, j->out,
                           SYS_UserShell, TRUE,
                           j->err ? NP_Error : TAG_IGNORE, j->err, TAG_END);
    }
    /* the program ran: its return code is an exit status, which a POSIX shell reads as 0-255
     * (exit(-1) is 255). A negative status is sh_os.run's "not found": upkg (opkg's main returns
     * -1 on an error) printed "vsh: upkg: not found" after its own message. */
    if (j->rc < 0)
        j->rc &= 255;
    j->ioerr = IoErr(); /* the runner's own, read before any call below sets it */
    input_restore(j->in, mark);
    job_close_streams(j);
    TR("runner end", j, j->rc);
    Forbid(); /* the reply and our end, before the shell can free anything */
    j->done = 1;
    if (j->msg.mn_ReplyPort) {
        ReplyMsg(&j->msg);
        return;
    }
    /* orphaned: the shell that started this job has ended (orphan_jobs) and nobody will wait for
     * it, so the job is freed here, as os_wait frees it */
    Permit();
    job_free(j);
    orphan_end();
}

/* The shell ends: the runners still going are no longer its to wait for. Their reply port goes
 * with the shell, so they get none (ReplyMsg of a message with no reply port only marks it), and
 * this program's code stays loaded for them: the Shell that started us unloads cli_Module when we
 * return, under a runner that is still in it (the runner then never ran the command: `sh -c
 * "cmd &"` left "vsh job" waiting for ever and froze the rig). The last orphaned runner to end
 * has DOS unload that code (orphan_end); before, every shell that orphaned a job leaked its
 * program's segments (about 240 KB) for good. The job's strings are AllocVec memory (job_mem): the
 * shell's malloc pool is deleted at its exit. */
static void orphan_jobs(struct MsgPort *port)
{
    job *j;
    int any = 0;
    Forbid();
    for (j = live_jobs; j; j = j->next)
        if (j->msg.mn_ReplyPort == port && !j->done) {
            j->msg.mn_ReplyPort = 0;
            if (j->sub)
                vsh_heap_hold(); /* its shell and tree are malloc blocks (subshell_proc ends it) */
            orphans++;
            any = 1;
        }
    /* a kill's abandoned ixkill runner (task_unix_signal) is orphaned without the shell ending: it counts
     * (orphans) and its code is handed over now, if no orphaning did before */
    if (Cli() && (any || (orphans && !orphan_code && Cli()->cli_Module))) {
        orphan_code = Cli()->cli_Module;
        Cli()->cli_Module = 0;
    }
    Permit();
}

/* The OS layer's data per process that runs the interpreter (the shell,
 * and each subshell): its shell, and the port its jobs report to. */
typedef struct vproc {
    sh_shell *sh;
    struct MsgPort *port;
    LONG ioerr;             /* the secondary result of the last command waited for (os_ioerr takes it) */
} vproc;

#define PORT(os) (((vproc *)(os))->port)

/* Has job j replied on port? Call under Forbid. */
static int replied(struct MsgPort *port, job *j)
{
    struct Node *n;
    for (n = port->mp_MsgList.lh_Head; n->ln_Succ; n = n->ln_Succ)
        if (n == &j->msg.mn_Node)
            return 1;
    return 0;
}

static int task_alive(struct Task *t);

/* Is job j's runner alive: a task at its address (task_alive) that still is the runner and not a later
 * task given the address of a dead one (sh_runner_is). Call under Forbid. */
static int runner_alive(job *j)
{
    return task_alive(j->task) &&
           sh_runner_is(j->task->tc_Node.ln_Type == NT_PROCESS, j->task->tc_Node.ln_Name, j->tname);
}

/* Was job j's process removed from outside (wasabi kill --force is a RemTask: no exit code runs, no
 * reply comes)? Then it never replies and the shell must not wait for one (sh_jobgone.h). Call under
 * Forbid. */
static int job_gone(job *j)
{
    struct Task *c = job_child(j);
    if (c)
        j->child_seen = 1;
    job_flush_sig(j);
    return sh_job_gone(runner_alive(j), j->has_child, c != 0, j->child_seen);
}

/* Is a loaded command an ixemul program? The first longs of its first hunk (sh_ixargv.h). */
static int seg_is_ixemul(BPTR seg)
{
    ULONG *h = (ULONG *)BADDR(seg);
    /* the hunk's allocation (its size long, the next-hunk link, the code) holds three longs of code */
    if (h[-1] < 4 + 4 + 12)
        return 0;
    return ixa_is_ixemul((const unsigned long *)(h + 1));
}

#define MIN_COMMAND_STACK 16000

/* The stack for a command: its file's $STACK: when that is more, else
 * the Shell's stack setting (vsh's stack builtin), at least 16000. */
static ULONG command_stack(BPTR seg)
{
    struct CommandLineInterface *cli = Cli();
    ULONG st = cli ? (ULONG)cli->cli_DefaultStack * 4 : 0, want = seg ? seg_stack(seg) : 0;
    if (st < MIN_COMMAND_STACK)
        st = MIN_COMMAND_STACK;
    return want > st ? want : st;
}

/* The umask builtin's mask for the commands vsh starts. vsh is a native
 * program (no ixemul), so it cannot call umask() for them: an ixemul program
 * takes its mask from the local variable UMASK at startup (ixemul's
 * ix_open.c), and the processes vsh starts (CreateNewProc, SystemTags) copy
 * vsh's local variables. */
static void os_umask(void *os, int mask)
{
    char v[8];
    int i = 0;
    (void)os;
    v[i++] = '0';
    v[i++] = (char)('0' + ((mask >> 6) & 7));
    v[i++] = (char)('0' + ((mask >> 3) & 7));
    v[i++] = (char)('0' + (mask & 7));
    v[i] = 0;
    SetVar((STRPTR)"UMASK", (STRPTR)v, -1, GVF_LOCAL_ONLY);
}

static long os_stack(void *os, long bytes)
{
    struct CommandLineInterface *cli = Cli();
    (void)os;
    if (!cli)
        return 0;
    if (bytes > 0)
        cli->cli_DefaultStack = (bytes + 3) / 4;
    return (long)cli->cli_DefaultStack * 4;
}

/* A command name to something to run: *seg a loaded command file, or 0
 * for SystemTags (Resident commands, scripts). -1: found nowhere. The
 * Shell's order: a path as given; else the current directory, the
 * Shell's path, C:. */
/* Find a command the way a Shell does: residents, a name with a path or
 * in the current directory, then the directories of $PATH (path, Unix
 * form: sh_path_next), the Shell's path, C:. *seg is the loaded command (0
 * for a script or a resident: SystemTags runs those). A command found
 * through $PATH has its full name in found (found[0] = 0 otherwise), so a
 * script there runs as that file and not as a same-named command of the
 * Shell's path (C:Sort for sort). -1: not found. */
/* A directory is never a command (bash: a name is looked up as a file through $PATH; a directory name
 * only cd's under shopt -s autocd, and only when no command is found). A drawer named like a command
 * in the current directory, a $PATH entry or C: was taken as the command, and SystemTags gave its name
 * to the Shell, whose implicit CD entered it: `man` in a directory holding a drawer man failed. */
static int lock_is_dir(BPTR lock)
{
    struct FileInfoBlock *fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, 0);
    int dir = fib && Examine(lock, fib) && fib->fib_DirEntryType > 0 && fib->fib_DirEntryType != 3; /* ST_SOFTLINK */
    if (fib)
        FreeDosObject(DOS_FIB, fib);
    return dir;
}

/* The directory of the command file name (relative to the current directory): its program directory,
 * PROGDIR:, as the Shell gives the command it loads. 0 when there is no such file or no home is asked. */
static BPTR home_of(const char *name, BPTR *home)
{
    BPTR f, d = 0;
    if (!home)
        return 0;
    if ((f = Lock((STRPTR)name, SHARED_LOCK)) != 0) {
        d = ParentDir(f);
        UnLock(f);
    }
    return *home = d;
}

static int resolve(const char *name, const char *path, BPTR *seg, char *found, long max, int *ixres, BPTR *home)
{
    struct CommandLineInterface *cli = Cli();
    BPTR lock, old;
    BPTR *node;
    *seg = 0;
    found[0] = 0;
    if (home)
        *home = 0;
    if (ixres)
        *ixres = 0;
    if (!strchr(name, ':') && !strchr(name, '/')) {
        struct Segment *r;
        Forbid();
        r = FindSegment((STRPTR)name, 0, 0);
        if (!r)
            r = FindSegment((STRPTR)name, 0, 1);
        /* a Resident ixemul program (the Shell's own commands have a negative count: no segment of theirs) */
        if (r && ixres && r->seg_UC >= 0 && r->seg_Seg)
            *ixres = seg_is_ixemul(r->seg_Seg);
        Permit();
        if (r)
            return 1; /* Resident: the Shell runs it */
    }
    {
        char used[256], other[256];
        /* a bare name naming a drawer here goes on to $PATH; a path to a drawer is no command either (the
         * Shell SystemTags started for it entered the drawer in its own process, a cd that never reached
         * vsh): not found, and the executor's bare-directory cd takes it */
        if ((lock = lock_name(name, used, sizeof(used))) != 0 && !lock_is_dir(lock)) {
            /* the parent's "/T/x.sh" ("../T/x.sh", or typed so at the prompt): the new vsh that runs the
             * script would read T:x.sh, so the script goes by its full name */
            if (sh_slash_name(used, 1, has_volume, other, sizeof(other)) &&
                NameFromLock(lock, (STRPTR)other, sizeof(other)))
                strcpy(used, other);
            UnLock(lock);
            if ((*seg = LoadSeg((STRPTR)used)) != 0)
                home_of(used, home);
            if (strcmp(used, name) && (long)strlen(used) < max)
                strcpy(found, used); /* "/vol/x" ran as vol:x: a script there runs as that file */
            return 0; /* not loadable (a script): SystemTags */
        }
        if (lock)
            UnLock(lock);
    }
    if (strchr(name, ':') || strchr(name, '/'))
        return -1;
    if (path) {
        /* no "insert volume GG" requester for a $PATH volume this machine
         * does not have: the entry is skipped */
        struct Process *me = (struct Process *)FindTask(0);
        APTR win = me->pr_WindowPtr;
        const char *p = path;
        char dir[256];
        BPTR f = 0;
        me->pr_WindowPtr = (APTR)-1;
        while (!f && sh_path_next(&p, dir, sizeof(dir))) {
            if (!dir[0])
                continue; /* the current directory: looked at above */
            if (!(lock = Lock((STRPTR)dir, SHARED_LOCK)))
                continue;
            old = CurrentDir(lock);
            if ((f = Lock((STRPTR)name, SHARED_LOCK)) != 0 && lock_is_dir(f)) {
                UnLock(f);
                f = 0;
            }
            if (f) {
                UnLock(f);
                if ((*seg = LoadSeg((STRPTR)name)) != 0)
                    home_of(name, home);
                if ((long)(strlen(dir) + strlen(name) + 2) <= max) {
                    strcpy(found, dir);
                    AddPart((STRPTR)found, (STRPTR)name, max);
                }
            }
            UnLock(CurrentDir(old));
        }
        me->pr_WindowPtr = win;
        if (f)
            return 0;
    }
    for (node = cli ? (BPTR *)BADDR(cli->cli_CommandDir) : 0; node; node = (BPTR *)BADDR(node[0])) {
        if (!node[1])
            continue;
        old = CurrentDir(node[1]);
        lock = Lock((STRPTR)name, SHARED_LOCK);
        if (lock && lock_is_dir(lock)) {
            UnLock(lock);
            lock = 0;
        }
        if (lock) {
            UnLock(lock);
            if ((*seg = LoadSeg((STRPTR)name)) != 0)
                home_of(name, home);
            CurrentDir(old);
            return 0;
        }
        CurrentDir(old);
    }
    lock = Lock((STRPTR)"C:", SHARED_LOCK);
    if (lock) {
        BPTR f;
        old = CurrentDir(lock);
        f = Lock((STRPTR)name, SHARED_LOCK);
        if (f && lock_is_dir(f)) {
            UnLock(f);
            f = 0;
        }
        if (f) {
            UnLock(f);
            if ((*seg = LoadSeg((STRPTR)name)) != 0)
                home_of(name, home);
        }
        UnLock(CurrentDir(old));
        if (f)
            return 0;
    }
    return -1;
}

static long os_wait(void *os, long id);

/* Is the command name finds (the way vsh finds a command) an ixemul program? */
static int command_is_ixemul(const char *name, const char *path)
{
    BPTR seg;
    char found[256];
    int ixres, r;
    if (resolve(name, path, &seg, found, sizeof(found), &ixres, 0) < 0)
        return 0;
    if (!seg)
        return ixres;
    r = seg_is_ixemul(seg);
    UnLoadSeg(seg);
    return r;
}

/* Start argv. As ixemul's execve (library/__load_seg.c): the file is loaded first, and only a file
 * that does not load is looked at for a #! line naming /bin/sh or /bin/bash (sh_script_argv), which
 * runs it in this shell; interp 0 on that second start, so it never expands again. Any other file
 * that does not load (an AmigaDOS script) goes to SystemTags. */
static long os_start(void *os, char **argv, const char *quoted, const sh_io *io, int wait, int interp);

static long os_run(void *os, char **argv, const char *quoted, const sh_io *io, int wait)
{
    return os_start(os, argv, quoted, io, wait, 1);
}

static long os_start(void *os, char **argv, const char *quoted, const sh_io *io, int wait, int interp)
{
    sh_shell *sh = ((vproc *)os)->sh;
    char *cmd = vsh_command_line(argv, quoted), *sp;
    int ixres, r;
    BPTR home;
    const sh_var *v;
    sh_var_iter it;
    job *j;
    struct Process *p;
    BPTR seg;
    char found[256];
    if (!cmd)
        return -1;
    if ((r = resolve(argv[0], sh_get(&sh->ctx, "PATH"), &seg, found, sizeof(found), &ixres, &home)) < 0) {
        free(cmd);
        if ((io->owned & SH_OWN_IN) && io->in)
            close_stream((BPTR)io->in);
        if ((io->owned & SH_OWN_OUT) && io->out)
            close_stream((BPTR)io->out);
        return -1;
    }
    if (r == 0 && !seg && interp) {
        /* a file that did not load: a script for /bin/sh or /bin/bash runs in this shell */
        char *a0 = argv[0], **sb;
        if (found[0])
            argv[0] = found;
        sb = sh_script_argv(sh, argv);
        argv[0] = a0;
        if (sb) {
            char *own = sb[1] != (found[0] ? found : a0) ? sb[1] : 0;
            long st;
            free(cmd);
            if (home)
                UnLock(home);
            st = os_start(os, sb, 0, io, wait, 0);
            free(own);
            free(sb);
            return st;
        }
        if (wait == SH_SPAWN_FG) {
            /* an AmigaDOS script run by name (S bit or .key, no #! line) runs in this shell (D3): nothing is
             * started here and no stream touched; the executor runs it (start_program). Background and
             * pipeline stages keep the Shell process below. */
            char *a0b = argv[0];
            int is;
            if (found[0])
                argv[0] = found;
            is = sh_amiga_script_file(sh, argv);
            argv[0] = a0b;
            if (is) {
                free(cmd);
                if (home)
                    UnLock(home);
                return SH_RUN_AMIGA_SCRIPT;
            }
        }
    }
    if (seg && same_name((const char *)FilePart((STRPTR)argv[0]), "execute")) {
        /* AmigaDOS Execute only queues its script as the Shell's next input: run here by
         * RunCommand, no Shell read it, so the script never ran and stayed open (upkg remove ran
         * no Uninstall). A Shell of its own runs it, as for a Resident command */
        UnLoadSeg(seg);
        seg = 0;
        if (home) {
            UnLock(home);
            home = 0;
        }
    }
    if (found[0]) {
        /* found through $PATH: the command line names that file */
        char *a0 = argv[0], *full;
        argv[0] = found;
        full = vsh_command_line(argv, quoted);
        argv[0] = a0;
        if (full) {
            free(cmd);
            cmd = full;
        }
    }
    j = (job *)AllocVec(sizeof(job), MEMF_PUBLIC | MEMF_CLEAR);
    if (!j) {
        if (seg)
            UnLoadSeg(seg);
        if (home)
            UnLock(home);
        free(cmd);
        return -1;
    }
    j->msg.mn_ReplyPort = PORT(os);
    j->msg.mn_Length = sizeof(job);
    {
        /* exported variables go to the runner, which makes them its local
         * variables (never the shell's own: NAME=v cmd must not stay) */
        long need = 1;
        char *e;
        for (v = sh_var_first(&sh->ctx, &it); v; v = sh_var_next(&sh->ctx, &it))
            if ((v->attr & SH_ATTR_EXPORT) && !v->arr)
                need += (long)strlen(v->name) + (long)strlen(sh_var_str(v) ? sh_var_str(v) : "") + 2;
        j->env = e = job_mem(need);
        if (e) {
            for (v = sh_var_first(&sh->ctx, &it); v; v = sh_var_next(&sh->ctx, &it))
                if ((v->attr & SH_ATTR_EXPORT) && !v->arr) {
                    strcpy(e, v->name);
                    e += strlen(e) + 1;
                    strcpy(e, sh_var_str(v) ? sh_var_str(v) : "");
                    e += strlen(e) + 1;
                }
            *e = 0;
        }
    }
    j->seg = seg;
    j->home = home;
    j->stack = command_stack(seg);
    j->name = job_dup(argv[0]);
    /* the argument string: the line after the name, ending in a newline */
    sp = cmd;
    if (*sp == '"') {
        for (sp++; *sp && *sp != '"'; sp++)
            if (*sp == '*' && sp[1])
                sp++;
        if (*sp)
            sp++;
    } else {
        while (*sp && *sp != ' ')
            sp++;
    }
    while (*sp == ' ')
        sp++;
    if (seg && seg_is_ixemul(seg)) {
        /* an ixemul program: after the line, its argv byte for byte (sh_ixargv.h). It is
         * this RunCommand's argument alone: no other process, and no native program, sees it */
        j->args = job_mem(ixa_len(sp, argv + 1) + 1);
        if (j->args)
            ixa_put(j->args, sp, argv + 1);
    } else {
        j->args = job_mem((long)strlen(sp) + 2);
        if (j->args) {
            strcpy(j->args, sp);
            strcat(j->args, "\n");
        }
    }
    {
        /* a Shell starts the program, so vsh writes no argument string for it: a Resident ixemul
         * command, or the ixemul command of AmigaDOS Run (`run cmd args`). Its argv goes in a local
         * variable, matched against the line the Shell gives it */
        char **targ = 0;
        if (!seg && ixres)
            targ = argv;
        else if (same_name((const char *)FilePart((STRPTR)argv[0]), "run") && argv[1] &&
                 command_is_ixemul(argv[1], sh_get(&sh->ctx, "PATH")))
            targ = argv + 1;
        if (targ) {
            char *line = vsh_command_line(targ + 1, quoted ? quoted + (targ - argv) + 1 : 0);
            long n = line ? ixa_len(line, targ + 1) : 0;
            char *all = line ? job_mem(n + 1) : 0;
            if (all) {
                long skip = (long)strlen(line) + 1; /* the variable is the argv alone */
                ixa_put(all, line, targ + 1);
                memmove(all, all + skip, (size_t)(n - skip + 1));
                j->ixvar = all;
                j->ixvarlen = n - skip;
            }
            free(line);
        }
    }
    if (wait == SH_SPAWN_FG) {
        /* in the foreground: the shell's own streams, not handed over */
        j->in = (BPTR)io->in;
        j->out = (BPTR)io->out;
        j->err = (BPTR)io->err;
        j->term_in = Input();
        j->term_out = Output();
        j->close_in = (io->owned & SH_OWN_IN) != 0;
        j->close_out = (io->owned & SH_OWN_OUT) != 0;
        j->close_err = (io->owned & SH_OWN_ERR) != 0;
        if (!j->close_in && j->in == Input() && IsInteractive(j->in)) {
            /* its own handle on the console, not the shell's: RunCommand
             * puts the argument line in the input handle's buffer and takes
             * it back when the command returns. A suspended command has not
             * returned: the prompt read its argument line (an empty
             * command, a second prompt), and its late return put the
             * buffer back under the shell (rig: the machine rebooted when a
             * job continued with bg ended). Only on an interactive input,
             * and at that input's handler (own_handle): pr_ConsoleTask is
             * the window vsh was started from, not a pipe vsh reads (vsh -c
             * under screen's printcmd waited on screen's window) and not a
             * pty slave (ptyrun /bin/sh -c "sed p" read the window). */
            BPTR own = own_handle(j->in, MODE_OLDFILE);
            if (own) {
                j->in = own;
                j->close_in = 1;
            }
        }
    } else {
        /* streams it does not own are the shell's. Input: NIL:. Output on
         * a console: its own handle on that console, not the shell's.
         * Output to a file or a pipe: its own handle on that stream
         * (bg_own_stream), not the shell's: the job can outlive the shell,
         * and the shell's caller Closes that handle when the shell returns
         * (VSH-JOB-SIGNALS). "*" there was a console the process may not have:
         * the last stage of "seq 3 | cat" in "vsh script >file" wrote
         * nowhere. */
        j->in = (io->owned & SH_OWN_IN) ? (BPTR)io->in : Open((STRPTR)"NIL:", MODE_OLDFILE);
        j->close_in = 1;
        /* in the background the terminal is not its input: its standard input is the input it
         * has, as Run's Shell gives NIL: for both (`Type file &`) */
        j->term_in = j->in;
        j->term_out = Output();
        if (io->owned & SH_OWN_OUT) {
            j->out = (BPTR)io->out;
            j->close_out = 1;
        } else if (io->out && !IsInteractive((BPTR)io->out) && wait == SH_SPAWN_STAGE) {
            /* a pipeline stage: the shell waits for it, so it shares the shell's handle (one
             * offset, as Unix shares the descriptor). bg_own_stream gave a PIPE: stream NIL:
             * (no lock to duplicate): `echo "$(echo abc | sed s/b/X/)"` printed nothing */
            j->out = (BPTR)io->out;
            j->close_out = 0;
        } else if (io->out && !IsInteractive((BPTR)io->out)) {
            j->out = bg_own_stream(j, 0, (BPTR)io->out);
            j->close_out = j->out != 0;
        } else {
            j->out = own_handle((BPTR)io->out, MODE_NEWFILE);
            j->close_out = 1;
        }
        /* errors: the shell's error stream, never 0 (a process without one wrote its errors to
         * its output: `cat nofile | tr` sent cat's message down the pipe) */
        if (io->owned & SH_OWN_ERR) {
            j->err = (BPTR)io->err;
            j->close_err = 1;
        } else if (io->err && io->err == io->out && !(io->owned & SH_OWN_OUT) && !IsInteractive((BPTR)io->err)) {
            j->err = j->out; /* one stream (2>&1 outside): one handle, one offset; closed as out */
            j->close_err = 0;
        } else if (io->err && !IsInteractive((BPTR)io->err) && wait == SH_SPAWN_STAGE) {
            j->err = (BPTR)io->err; /* a stage: the shell's handle, as its output */
            j->close_err = 0;
        } else if (io->err && !IsInteractive((BPTR)io->err)) {
            j->err = bg_own_stream(j, 1, (BPTR)io->err);
            j->close_err = j->err != 0;
        } else {
            j->err = own_handle((BPTR)io->err, MODE_NEWFILE);
            j->close_err = j->err != 0;
        }
    }
    /* NP_CopyVars FALSE: the command's environment is the shell's exported variables (runner sets
     * them) and nothing else; a copy of this process's local variables brought back the ones the
     * shell had unset (`unset SHLVL` in a vsh run by vsh: the child still saw the outer SHLVL) */
    /* cmd: the runner's own copy (the original is the shell's malloc memory) */
    j->cmd = job_dup(cmd);
    free(cmd);
    cmd = 0;
    p = (j->name && j->args && j->cmd)
        ? CreateNewProcTags(NP_Entry, (ULONG)runner, NP_Name, (ULONG)job_tname(j, "vsh job"), NP_StackSize, 8000,
                            NP_Cli, TRUE, NP_CopyVars, FALSE, TAG_END)
        : 0;
    if (!p) {
        job_close_streams(j);
        if (seg)
            UnLoadSeg(seg);
        if (home)
            UnLock(home);
        job_strings_free(j);
        FreeVec(j);
        return -1;
    }
    j->task = &p->pr_Task;
    j->has_child = !seg;
    if (j->close_out) {
        int i;
        Forbid();
        for (i = 0; i < 32; i++)
            if (pipe_tab[i].wr == (void *)j->out)
                pipe_tab[i].writer = j;
        Permit();
    }
    SetSignal(0, SIGBREAKF_CTRL_C); /* an old Ctrl-C is not for this command */
    Forbid();
    j->next = live_jobs;
    live_jobs = j;
    Permit();
    PutMsg(&p->pr_MsgPort, &j->msg);
    if (wait == SH_SPAWN_FG)
        return os_wait(os, (long)j);
    return (long)j;
}

/* ^Z while a job runs in the foreground: SIGTSTP to it. It stays (its
 * reply comes when it ends, after fg or bg); the console's termios, if
 * the job had set one, is kept for fg, and the prompt gets the Amiga mode
 * back. 0: suspended. */
static int suspend_job(void *os, job *j)
{
    sh_shell *sh = ((vproc *)os)->sh;
    int rc;
    TR("suspend", j, j->task);
    if ((rc = job_unix_signal(PORT(os), j, "TSTP", sh_get(&sh->ctx, "PATH"))) != 0) {
        const char *m = rc == SH_SIG_NOSENDER ? ixkill_missing : "only ixemul programs can be suspended";
        Write((BPTR)sh->io.err, (APTR)"\nvsh: ", 6);
        Write((BPTR)sh->io.err, (APTR)m, (LONG)strlen(m));
        Write((BPTR)sh->io.err, (APTR)"\n", 1);
        return -1;
    }
    /* a read it sent before it stopped waits: the prompt's line is ours */
    j->held = job_process(j);
    console_hold(j->held, 1);
    j->tios_saved = console_termios(&j->tios);
    SetMode(Input(), 0);
    sh->os.stopped = (long)j;
    return 0;
}

static int os_cont(void *os, long id)
{
    TR("cont", id, 0);
    return job_unix_signal(PORT(os), (job *)id, "CONT", sh_get(&((vproc *)os)->sh->ctx, "PATH")) ? -1 : 0;
}

/* The secondary result of the last command this process waited for, once (why) */
static long os_ioerr(void *os)
{
    vproc *vp = (vproc *)os;
    long e = vp->ioerr;
    vp->ioerr = 0;
    return e;
}

/* dos.library's text for a secondary result, as Why prints it ("object not found") */
static int os_fault(void *os, long code, char *buf, long max)
{
    (void)os;
    return Fault(code, 0, (STRPTR)buf, max) > 0;
}

/* Wait(mask), but at most one second: timer.device's UNIT_VBLANK, opened for the call. If the
 * timer cannot be had, a plain Wait (the old behaviour). */
static ULONG wait_or_tick(ULONG mask)
{
    struct MsgPort *mp = CreateMsgPort();
    struct timerequest *tr = mp ? (struct timerequest *)CreateIORequest(mp, sizeof(*tr)) : 0;
    ULONG got;
    if (!tr || OpenDevice((STRPTR)"timer.device", UNIT_VBLANK, (struct IORequest *)tr, 0)) {
        if (tr)
            DeleteIORequest((struct IORequest *)tr);
        if (mp)
            DeleteMsgPort(mp);
        return Wait(mask);
    }
    tr->tr_node.io_Command = TR_ADDREQUEST;
    tr->tr_time.tv_secs = 1;
    tr->tr_time.tv_micro = 0;
    SendIO((struct IORequest *)tr);
    got = Wait(mask | (1UL << mp->mp_SigBit));
    AbortIO((struct IORequest *)tr);
    WaitIO((struct IORequest *)tr);
    CloseDevice((struct IORequest *)tr);
    DeleteIORequest((struct IORequest *)tr);
    DeleteMsgPort(mp);
    return got & mask;
}

/* Wait for a job. Ctrl-C (and ^\) while waiting goes on to the job's
 * runner, the command's process, as long as it runs (the console signals
 * the shell); ^Z suspends it when the shell allows (SH_STOPPED). */
static long os_wait(void *os, long id)
{
    job *j = (job *)id;
    sh_shell *sh = ((vproc *)os)->sh;
    LONG rc;
    int broke = 0;
    TR("wait", j, sh->os.suspendable);
    if (sh->os.suspendable) {
        SetSignal(0, SIGBREAKF_CTRL_E | SIGBREAKF_CTRL_F); /* an old ^Z or ^\ is not for this job */
        /* fg: the terminal is the job's again */
        console_hold(j->held, 0);
        j->held = 0;
    }
    if (sh->os.suspendable && j->tios_saved) {
        /* fg: the job's own terminal settings again */
        console_set_termios(&j->tios);
        j->tios_saved = 0;
        j->tios_restored = 1;
    }
    for (;;) {
        ULONG got;
        Forbid();
        if (replied(PORT(os), j)) {
            Remove(&j->msg.mn_Node);
            Permit();
            break;
        }
        if (job_gone(j)) {
            /* removed from outside: nothing will reply. A runner left alive (its Shell child removed)
             * is blocked in SystemTags for ever (the child it waits for is gone): it is removed the way
             * the child was, so it neither leaks nor touches the job again, and the job is the shell's to end here */
            if (runner_alive(j))
                RemTask(j->task);
            j->done = 1;
            j->rc = 20;
            j->ioerr = 0;
            Permit();
            /* the streams the runner would have closed at its end are the shell's now: left open, a
             * redirected file stayed locked ("object in use") and a pipe's reader never saw its end */
            job_close_streams(j);
            break;
        }
        Permit();
        /* CTRL_D: the console window closed (vtcon_packets.h). The console signals the shell, which
         * opened it; the job's ixemul turns the break into SIGHUP. Not passed on, nano outlived its
         * closed window (tools/rig/hangup_rig.py nano) */
        /* a removed process sends nothing, so the wait wakes every second to look (job_gone) */
        got = wait_or_tick((1UL << PORT(os)->mp_SigBit) | SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_D |
                           SIGBREAKF_CTRL_E | SIGBREAKF_CTRL_F);
        if (got & (SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_D | SIGBREAKF_CTRL_E)) {
            Forbid(); /* still running: its reply is not in yet */
            if (!replied(PORT(os), j))
                job_signal(j, got & (SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_D | SIGBREAKF_CTRL_E));
            Permit();
            if (got & SIGBREAKF_CTRL_C)
                broke = 1;
        }
        if ((got & SIGBREAKF_CTRL_F) && sh->os.suspendable && !j->done && suspend_job(os, j) == 0)
            return SH_STOPPED;
    }
    TR("waited", j, j->rc);
    if (j->held) /* it ended in the background */
        console_hold(j->held, 0);
    if (j->tios_restored)
        SetMode(Input(), 0); /* the settings were vsh's to put back: the prompt's mode */
    /* the break was for the whole line: raised again for the interpreter,
     * which stops what follows (a loop around the command) */
    if (broke)
        SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
    rc = j->rc;
    ((vproc *)os)->ioerr = j->ioerr;
    bg_reaped(j);
    job_free(j);
    return rc;
}

/* Has a job ended? Its reply is on the job port then. */
static int os_done(void *os, long id)
{
    int r;
    Forbid();
    r = replied(PORT(os), (job *)id) || job_gone((job *)id);
    Permit();
    return r;
}

/* Is t a task that exists now? (a pid kill is given is a task's address, as ixemul numbers it) */
static int task_alive(struct Task *t)
{
    struct Node *n;
    int found = t == FindTask(0);
    Forbid();
    for (n = SysBase->TaskReady.lh_Head; !found && n->ln_Succ; n = n->ln_Succ)
        found = n == (struct Node *)t;
    for (n = SysBase->TaskWait.lh_Head; !found && n->ln_Succ; n = n->ln_Succ)
        found = n == (struct Node *)t;
    Permit();
    return found;
}

/* The pid of a job as ixemul numbers it (getpid, what kill and ps -p take): the job's process, or its
 * runner while the Shell process of a Resident command or script has not started yet. 0: it has ended. */
static long os_job_pid(void *os, long id)
{
    job *j = (job *)id;
    struct Task *t = job_process(j);
    (void)os;
    return (long)(t ? t : j->task);
}

/* The CLI number of a job's process: its pr_TaskNum, what AmigaDOS Run prints as `[CLI n]`; 0 when it has none
 * (a runner without a CLI) or has ended. */
static long os_cli_num(void *os, long id)
{
    struct Task *t = job_process((job *)id);
    (void)os;
    if (!t && !((job *)id)->done)
        t = ((job *)id)->task;   /* a script's Shell child (has_child) is not up yet when Run prints: the runner is a CLI too (S7c-5 R27b) */
    if (t && t->tc_Node.ln_Type == NT_PROCESS && ((struct Process *)t)->pr_CLI)
        return (long)((struct Process *)t)->pr_TaskNum;
    return 0;
}

/* Is t a vsh: a process whose CLI command is a program named like this one (the command's last path
 * component, "vsh" when this process has no CLI)? A vsh polls Ctrl-D as TERM (os_interrupted); another
 * program takes Ctrl-D as nothing or as an end of file. Call under Forbid. */
static int cmd_base_eq(const UBYTE *a, const UBYTE *b)
{
    int la = a[0], lb = b[0], i;
    while (la && a[la] != '/' && a[la] != ':')
        la--;
    while (lb && b[lb] != '/' && b[lb] != ':')
        lb--;
    la = a[0] - la;
    lb = b[0] - lb;
    if (la != lb)
        return 0;
    for (i = 0; i < la; i++)
        if ((a[a[0] - la + 1 + i] | 32) != (b[b[0] - la + 1 + i] | 32))
            return 0;
    return 1;
}

static int task_is_vsh(struct Task *t)
{
    static const UBYTE vsh_bstr[] = {3, 'v', 's', 'h'};
    struct Process *p = (struct Process *)t;
    struct CommandLineInterface *cli, *mine = Cli();
    const UBYTE *own = vsh_bstr;
    if (t->tc_Node.ln_Type != NT_PROCESS || !p->pr_CLI)
        return 0;
    cli = (struct CommandLineInterface *)BADDR(p->pr_CLI);
    if (!cli->cli_CommandName)
        return 0;
    if (mine && mine->cli_CommandName)
        own = (const UBYTE *)BADDR(mine->cli_CommandName);
    return cmd_base_eq((const UBYTE *)BADDR(cli->cli_CommandName), own);
}

/* Is job j's work a vsh: a subshell's process (named "vsh subshell <n>"), or the Shell process SystemTags
 * made for a script that is a vsh. Call under Forbid. */
static int job_is_vsh(job *j)
{
    struct Task *c = job_child(j);
    if (c)
        return task_is_vsh(c);
    return j->task && j->task->tc_Node.ln_Name && strncmp(j->task->tc_Node.ln_Name, "vsh subshell ", 13) == 0;
}

/* kill: sig (0: only test) to a job of this shell, a pid, or the shell. Ctrl-C and ^\ go
 * the way the console's go: the break bits, which a native command honours too. Any other
 * signal goes through ixkill, so only an ixemul process gets it; HUP and TERM fall back to
 * the break to a command that is no ixemul process. The shell itself: INT is a Ctrl-C to
 * it, TERM HUP QUIT and KILL end it, the rest are ignored. 0 = sent. */
static int os_signal(void *os, long target, int sig, int is_job)
{
    sh_shell *sh = ((vproc *)os)->sh;
    struct Task *self = FindTask(0), *t = 0;
    job *j = 0;
    char num[8];
    int i, ok, rc;
    if (!target)
        return -1;
    if (is_job)
        j = (job *)target;
    else
        for (i = 0; i < 32; i++)
            if (sh->jobs[i] == target)
                j = (job *)target;
    if (!j) {
        t = (struct Task *)target;
        if (!task_alive(t))
            return -1;
    } else if (j->done)
        return -1;
    if (sig == 0)
        return 0;
    if (t == self) {
        if (sig == 2)
            Signal(self, SIGBREAKF_CTRL_C);
        else if (sig == 1 || sig == 3 || sig == 9 || sig == 15) {
            sh->exiting = 1;
            sh->exit_status = 128 + sig;
        }
        return 0;
    }
    if (sig == 2 || sig == 3) {
        ULONG bit = sig == 2 ? SIGBREAKF_CTRL_C : SIGBREAKF_CTRL_E;
        Forbid();
        if (j)
            job_signal(j, bit);
        else
            Signal(t, bit);
        Permit();
        return 0;
    }
    sh_ltoa(sig, num);
    rc = j ? job_unix_signal(PORT(os), j, num, sh_get(&sh->ctx, "PATH")) : task_unix_signal(PORT(os), t, num, sh_get(&sh->ctx, "PATH"));
    ok = rc == 0;
    if (!ok && (sig == 1 || sig == 15)) {
        /* ixkill gave no answer (SH_KILL_LIMIT_MS): the break stands in for the signal. TERM to a vsh is
         * Ctrl-D (os_interrupted runs its TERM trap, an untrapped script exits 143); to any other program
         * it is Ctrl-C, the one break a native program honours. HUP stays Ctrl-C: vsh polls no break bit
         * for it, so a Ctrl-D would be TERM, not HUP. */
        ULONG bit = SIGBREAKF_CTRL_C;
        Forbid();
        if (sig == 15 && (j ? job_is_vsh(j) : task_is_vsh(t)))
            bit = SIGBREAKF_CTRL_D;
        if (j) {
            if (bit == SIGBREAKF_CTRL_C)
                job_signal(j, bit);
            else {
                struct Task *c = job_child(j);
                Signal(c && task_is_vsh(c) ? c : j->task, bit);
            }
        } else
            Signal(t, bit);
        Permit();
        ok = 1;
    }
    if (!ok && rc == SH_SIG_NOSENDER) {
        sh->os.signal_why = ixkill_missing;
        return SH_SIG_NOSENDER;
    }
    return ok ? 0 : -1;
}

static int os_isatty(void *os, sh_fh fh)
{
    (void)os;
    return fh && IsInteractive((BPTR)fh);
}

/* read -t: an interactive handle is asked with WaitForChar (microseconds); a file or pipe is
 * ready at once (unconfirmed for pipes: the rig decides) */
/* time of day from the DOS clock (local time, 50 ticks a second), seconds since 1970 */
static long os_now(void *os, long *usec)
{
    struct DateStamp ds;
    (void)os;
    DateStamp(&ds);
    *usec = (ds.ds_Tick % 50) * 20000L;
    return (ds.ds_Days + 2922L) * 86400L + ds.ds_Minute * 60L + ds.ds_Tick / 50L;
}

static int os_ready(void *os, sh_fh fh, long ms)
{
    (void)os;
    if (!IsInteractive((BPTR)fh))
        return 1;
    return WaitForChar((BPTR)fh, ms > 2000000 ? 2000000000L : ms * 1000L) != 0;
}

/* read -s: raw mode has no echo (and no line editing; read -s ends a line at CR) */
static void os_echo(void *os, sh_fh fh, int on)
{
    (void)os;
    SetMode((BPTR)fh, on ? 0 : 1);
}

static long os_write(void *os, sh_fh fh, const char *b, long n)
{
    (void)os;
    return Write((BPTR)fh, (APTR)b, n);
}

/* A stream that cannot seek (a pipe, a socket): Seek fails on it. Asked
 * once per handle (rl_kind), not per line. */
static int is_stream(BPTR fh)
{
    struct FileHandle *f = (struct FileHandle *)BADDR(fh);
    int i, st;
    if (!f || IsInteractive(fh))
        return 0;
    Forbid();
    for (i = 0; i < 8; i++)
        if (rl_kind[i].fh == fh && rl_kind[i].port == f->fh_Type) {
            st = rl_kind[i].stream;
            Permit();
            return st;
        }
    Permit();
    /* the rig's L:Queue-Handler answers Seek with 0 and ERROR_ACTION_NOT_KNOWN, not -1 */
    SetIoErr(0);
    st = Seek(fh, 0, OFFSET_CURRENT) < 0 || IoErr() == ERROR_ACTION_NOT_KNOWN;
    Forbid();
    i = rl_next++ & 7;
    rl_kind[i].fh = fh;
    rl_kind[i].port = f->fh_Type;
    rl_kind[i].stream = st;
    Permit();
    return st;
}

/* One line. From a stream a byte at a time, as bash reads one: a buffered
 * read (FGets) waits on PIPE: until its whole buffer is filled or the
 * writer closes, so a coproc that answered a line and waited for the next
 * never got the line to the shell (both hung), and FGets took bytes past
 * the line that the next reader of the pipe should get. */
static long os_read_line(void *os, sh_fh fh, char *buf, long max)
{
    (void)os;
    if (is_stream((BPTR)fh)) {
        long n = 0;
        char c;
        while (n < max - 1 && Read((BPTR)fh, &c, 1) == 1) {
            buf[n++] = c;
            if (c == '\n')
                break;
        }
        buf[n] = 0;
        TR("read_line stream", fh, n);
        return n ? n : -1;
    }
    if (!FGets((BPTR)fh, (STRPTR)buf, max)) {
        TR("read_line eof", fh, IoErr());
        return -1;
    }
    /* A file: its position is where this line ends, not where the read-ahead stopped (bash seeks back
     * the same way). The handle and its buffer are shared with every command that inherits it: a
     * command that ran after a buffered line (an ixemul ls) left the shell reading the file's last
     * bytes a second time (`!ls` ran forever, fc listed twice) */
    if (!IsInteractive((BPTR)fh))
        Flush((BPTR)fh);
    TR("read_line", fh, strlen(buf));
    return (long)strlen(buf);
}

/* path as AmigaDOS names it, into used. In a script "/vol/x" is vol:x when there is such a volume
 * (sh_slash_name decides). Else the Amiga meaning first ("/x" is the parent's x), and when nothing is
 * there by it, the Unix one ("/vol/x" is vol:x, as $PATH and ixemul programs name it -- V2:
 * "/VTC/bin/nvim" was "not found"). The lock, or 0 with the name a new file gets in used. */
static BPTR lock_name(const char *path, char *used, int max)
{
    BPTR lock;
    APTR win;
    int unix_first = sh_slash_name(path, in_script, has_volume, used, max);
    if (!unix_first) {
        if ((lock = Lock((STRPTR)used, SHARED_LOCK)) != 0)
            return lock;
        if (!sh_unix_root(path, used, max))
            return 0;
    }
    /* the Unix reading is a guess ("/vol/x"): a volume this machine does
     * not have (UP-Term: before its assign) is "no such file", never an
     * "insert volume" requester */
    win = no_requesters();
    lock = Lock((STRPTR)used, SHARED_LOCK);
    ((struct Process *)FindTask(0))->pr_WindowPtr = win;
    if (!lock && !unix_first)
        sh_amiga_name(path, used, max); /* not there either way: the Amiga name */
    return lock;
}

static int os_chdir(void *os, const char *path)
{
    char p[256];
    BPTR lock;
    (void)os;
    lock = lock_name(path, p, sizeof(p));
    if (!lock)
        return -1;
    UnLock(CurrentDir(lock));
    {
        char name[256];
        if (NameFromLock(lock, (STRPTR)name, sizeof(name)))
            SetCurrentDirName((STRPTR)name);
    }
    return 0;
}

static char *os_cwd(void *os)
{
    char *name = (char *)malloc(256);
    (void)os;
    if (name && !NameFromLock(((struct Process *)FindTask(0))->pr_CurrentDir, (STRPTR)name, 256))
        name[0] = 0;
    return name;
}

/* cd -P, pwd -P: a Lock on the path and NameFromLock give the name AmigaDOS itself resolves it to (a
 * soft link followed, an assign turned into its volume and directory). Unconfirmed until the rig: that
 * a soft link in the middle of a path is followed by Lock() on every handler. */
static char *os_realpath(void *os, const char *path)
{
    char p[256], *name = (char *)malloc(256);
    BPTR lock;
    (void)os;
    if (!name)
        return 0;
    lock = lock_name(path, p, sizeof(p));
    if (!lock) {
        free(name);
        return 0;
    }
    if (!NameFromLock(lock, (STRPTR)name, 256)) {
        free(name);
        name = 0;
    }
    UnLock(lock);
    return name;
}

/* test -e -f -d -s -r -w -x ... : a FileInfoBlock. The owner's RWED bits are active-low;
 * the script bit also makes a file executable. Unconfirmed until the rig: how a soft
 * link is detected without following it (nofollow is ignored: -L is never true), and
 * which bits ixemul-built binaries carry. */
static int same_name(const char *a, const char *b)
{
    while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
        a++;
        b++;
    }
    return !*a && !*b;
}

/* Is `path` itself a soft link (not what it points to)? Lock follows links, so the entry is
 * looked up by name among its directory's entries, where ExNext reports ST_SOFTLINK. */
static int os_is_link(const char *path)
{
    struct Process *me = (struct Process *)FindTask(0);
    APTR win = me->pr_WindowPtr;
    char dir[512];
    const char *leaf = path, *q;
    BPTR lock;
    struct FileInfoBlock *fib;
    int found = 0;
    size_t dn;
    for (q = path; *q; q++)
        if (*q == '/' || *q == ':')
            leaf = q + 1;
    dn = (size_t)(leaf - path);
    if (!*leaf || dn >= sizeof(dir))
        return 0;
    memcpy(dir, path, dn);
    dir[dn] = 0;
    me->pr_WindowPtr = (APTR)-1;
    lock = Lock((STRPTR)dir, SHARED_LOCK);
    me->pr_WindowPtr = win;
    if (!lock)
        return 0;
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, 0);
    if (fib && Examine(lock, fib)) {
        while (ExNext(lock, fib)) {
            if (same_name(fib->fib_FileName, leaf)) {
                found = fib->fib_DirEntryType == 3;   /* ST_SOFTLINK */
                break;
            }
        }
    }
    if (fib)
        FreeDosObject(DOS_FIB, fib);
    UnLock(lock);
    return found;
}

/* Can a file be run? Amiga protection bits say "not forbidden" for every file a program made, a
 * text file included, so a file is executable when E allows it and it is a script (the S bit) or
 * starts with the hunk header 0x000003F3. */
static int os_runnable(const char *path, unsigned long prot)
{
    BPTR fh;
    unsigned long magic = 0;
    if (prot & (1UL << 6))
        return 1;
    fh = Open((STRPTR)path, MODE_OLDFILE);
    if (!fh)
        return 0;
    if (Read(fh, &magic, 4) != 4)
        magic = 0;
    Close(fh);
    return magic == 0x000003F3UL;
}

static int os_stat(void *os, const char *path, sh_stat *st, int nofollow)
{
    struct Process *me = (struct Process *)FindTask(0);
    APTR win = me->pr_WindowPtr;
    BPTR lock;
    struct FileInfoBlock *fib;
    int r = -1;
    char an[256];
    const char *name = path;
    (void)os;
    sh_amiga_name(path, an, sizeof(an)); /* test -r ./x: AmigaDOS has no "." entry */
    path = an;
    if (!strcmp(path, "NIL:") || !strcmp(path, "*")) {
        /* /dev/null and /dev/tty: character devices anybody reads and writes; no lock names them */
        memset(st, 0, sizeof(*st));
        st->type = SH_ST_CHAR;
        st->access = 6;
        st->mode = 0666u;
        st->owned = st->group = 1;
        return 0;
    }
    /* the name as cd and open read it (lock_name): test -d
     * /RAM/x was false, and a CDPATH entry in Unix form found nothing, while cd /RAM/x went there. A
     * question ("is there a file?"), never an "insert volume" requester: a $PATH entry on a volume this
     * machine does not have made `type x` wait for a click nobody gives */
    me->pr_WindowPtr = (APTR)-1;
    lock = lock_name(name, an, sizeof(an));
    me->pr_WindowPtr = win;
    if (nofollow && os_is_link(path)) {
        if (lock)
            UnLock(lock);
        memset(st, 0, sizeof(*st));
        st->type = SH_ST_FILE;
        st->link = 1;
        st->mode = 0777u;
        st->access = 7;
        st->owned = st->group = 1;
        return 0;
    }
    if (!lock)
        return -1;
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, 0);
    if (fib && Examine(lock, fib)) {
        long secs = (long)fib->fib_Date.ds_Days * 86400L + (long)fib->fib_Date.ds_Minute * 60L +
                    (long)fib->fib_Date.ds_Tick / 50L;
        unsigned long p = (unsigned long)fib->fib_Protection;
        memset(st, 0, sizeof(*st));
        st->type = fib->fib_DirEntryType > 0 ? SH_ST_DIR : SH_ST_FILE;
        st->size = st->type == SH_ST_DIR ? 512 : fib->fib_Size;   /* a directory takes a block, as on Unix: test -s */
        st->mtime = st->atime = secs;
        st->mtime_ns = 1;   /* AmigaDOS keeps no access time: a file counts as modified since it was read (test -N) */
        st->access = ((p & (1UL << 3)) ? 0u : 4u) | ((p & (1UL << 2)) ? 0u : 2u) |
                     ((!(p & (1UL << 1)) || (p & (1UL << 6))) ? 1u : 0u);
        if (st->type == SH_ST_FILE && (st->access & 1) && !os_runnable(path, p))
            st->access &= ~1u;
        st->mode = ((st->access & 4) ? 0444u : 0u) | ((st->access & 2) ? 0200u : 0u) | ((st->access & 1) ? 0111u : 0u);
        st->owned = st->group = 1;
        st->dev = (long)((struct FileLock *)BADDR(lock))->fl_Volume;
        st->ino = fib->fib_DiskKey;
        r = 0;
    }
    if (fib)
        FreeDosObject(DOS_FIB, fib);
    UnLock(lock);
    return r;
}

/* For globs: the names in a directory. The directory is named as the other callbacks take it (lock_name):
 * "./x" and the Unix "/vol/x" too -- a raw Lock read "/UP-Term/pkg/upkg/lists" as the parent's
 * UP-Term/..., so "$listsdir"/* stayed literal outside "/" and upkg browse ran an add-on with install
 * questions in the programbox. */
static int list_dir(sh_ctx *c, const char *dir, sh_list *out)
{
    char an[256];
    BPTR lock = lock_name(dir, an, sizeof(an));
    struct FileInfoBlock *fib;
    (void)c;
    if (!lock)
        return -1;
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, 0);
    if (fib && Examine(lock, fib))
        while (ExNext(lock, fib))
            sh_list_add(out, (const char *)fib->fib_FileName);
    if (fib)
        FreeDosObject(DOS_FIB, fib);
    UnLock(lock);
    return 0;
}

static long os_read(void *os, sh_fh fh, char *buf, long max)
{
    LONG n;
    (void)os;
    n = Read((BPTR)fh, buf, max);
    return n > 0 ? n : 0;
}

/* Ctrl-C since the last look (the console signals the interpreter's
 * process; os_wait raises it again after passing it on). */
/* Ctrl-C is INT; break bit E is QUIT, the bit vsh's kill sends for it (os_signal) and the console for ^\;
 * break bit D is TERM (owner 2026-10-29: the AmigaDOS Ctrl-D break, e.g. `Break <n> D`, runs the TERM
 * trap; the console also sends it when the window closes). One at a time: the others stay for the next
 * poll, INT first, then QUIT, then TERM. */
static int os_interrupted(void *os)
{
    const ULONG bits = SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_D | SIGBREAKF_CTRL_E;
    ULONG got = SetSignal(0, bits), one;
    (void)os;
    one = (got & SIGBREAKF_CTRL_C) ? SIGBREAKF_CTRL_C : (got & SIGBREAKF_CTRL_E) ? SIGBREAKF_CTRL_E : got & SIGBREAKF_CTRL_D;
    if (got & ~one & bits)
        SetSignal(got & ~one & bits, got & ~one & bits);
    return one == SIGBREAKF_CTRL_C ? 2 : one == SIGBREAKF_CTRL_E ? 3 : one ? 15 : 0;
}

#define VSH_STACK_SUB 131072
#define STACK_MARGIN 12288  /* the deepest path below a guard: read's buffers, DOS calls */

/* Where the interpreter must stop in this process: the bottom of its
 * stack plus a margin (the core reports "nested too deeply" there). */
static unsigned long stack_limit_here(void)
{
    struct Task *t = FindTask(0);
    return (unsigned long)t->tc_SPLower + STACK_MARGIN;
}

#ifdef VSH_STACKHW
/* The measurement build (make build/amiga/vsh_hw; the kit's vsh has none of this): the free part of a
 * process's stack is filled with a pattern at its start, and at its end the deepest byte the stack reached
 * goes to RAM:vsh_hw.log as "<kind> <bytes used> <stack size>". */
#define HW_PAT 0x5A5A5A5AUL
static void hw_fill(void)
{
    struct Task *t = FindTask(0);
    ULONG *p = (ULONG *)(((ULONG)t->tc_SPLower + 3) & ~3UL), *end = (ULONG *)((ULONG)&t - 512);
    while (p < end)
        *p++ = HW_PAT;
}

static void hw_report(const char *kind)
{
    struct Task *t = FindTask(0);
    ULONG *p = (ULONG *)(((ULONG)t->tc_SPLower + 3) & ~3UL);
    char num[24];
    BPTR f;
    while ((ULONG)p < (ULONG)t->tc_SPUpper && *p == HW_PAT)
        p++;
    if (!(f = Open((STRPTR) "RAM:vsh_hw.log", MODE_READWRITE)))
        return;
    Seek(f, 0, OFFSET_END);
    Write(f, (APTR)kind, (LONG)strlen(kind));
    sh_ltoa((long)((ULONG)t->tc_SPUpper - (ULONG)p), num);
    Write(f, (APTR) " ", 1);
    Write(f, num, (LONG)strlen(num));
    sh_ltoa((long)((ULONG)t->tc_SPUpper - (ULONG)t->tc_SPLower), num);
    Write(f, (APTR) " ", 1);
    Write(f, num, (LONG)strlen(num));
    Write(f, (APTR) "\n", 1);
    Close(f);
}
#define HW_FILL() hw_fill()
#define HW_REPORT(k) hw_report(k)
#else
#define HW_FILL()
#define HW_REPORT(k)
#endif

/* A subshell's process: the shell clone runs its tree (sh_run_child),
 * with a job port of its own for the commands it starts. */
static void subshell_proc(void)
{
    struct Process *me = (struct Process *)FindTask(0);
    job *j;
    vproc vp;
    HW_FILL();
    WaitPort(&me->pr_MsgPort);
    j = (job *)GetMsg(&me->pr_MsgPort);
    vp.sh = j->sub;
    vp.ioerr = 0;
    vp.port = CreateMsgPort();
    if (vp.port) {
        j->sub->os.data = &vp;
        j->sub->ctx.pid = (long)me;
        j->sub->stack_limit = stack_limit_here();
        {
            /* the subshell's own Input() and Output() are its streams, as a forked Unix subshell
             * has its parent's descriptors: a foreground command takes the shell's Input() as its
             * CLI standard input (the runner), and the NIL: CreateNewProc put here was not the
             * input it got. C:Type 47.x then took its input as redirected and its template without
             * FROM: Echo [`Type file`] in an Execute script printed [] with rc 10 (S7c-2, OS 3.2
             * rig). Put back before the process ends: its end closes the NIL: it opened. */
            BPTR oin = j->io.in ? SelectInput((BPTR)j->io.in) : 0;
            BPTR oout = j->io.out ? SelectOutput((BPTR)j->io.out) : 0;
            j->rc = sh_run_child(j->sub, j->tree, &j->io);
            if (oin)
                SelectInput(oin);
            if (oout)
                SelectOutput(oout);
        }
        DeleteMsgPort(vp.port);
    } else {
        /* cannot run: its streams and memory go all the same */
        if (j->io.owned & SH_OWN_IN)
            close_stream((BPTR)j->io.in);
        if (j->io.owned & SH_OWN_OUT)
            close_stream((BPTR)j->io.out);
        if ((j->io.owned & SH_OWN_ERR) && j->io.err != j->io.out)
            close_stream((BPTR)j->io.err);
        sh_parse_free(j->tree);
        free(j->tree);
        sh_shell_free(j->sub);
        free(j->sub);
        j->rc = 20;
    }
    HW_REPORT("sub");
    Forbid(); /* the reply and our end, before the shell can free anything */
    j->done = 1;
    if (j->msg.mn_ReplyPort) {
        ReplyMsg(&j->msg);
        return;
    }
    /* orphaned (orphan_jobs): nobody waits for it; the heap it ran on is held for it */
    Permit();
    job_free(j);
    vsh_heap_release();
    orphan_end();
}

static long os_spawn(void *os, sh_shell *child, sh_parse *tree, const sh_io *io, int wait)
{
    job *j = (job *)AllocVec(sizeof(job), MEMF_PUBLIC | MEMF_CLEAR);
    struct Process *p = 0;
    if (j) {
        j->msg.mn_ReplyPort = PORT(os);
        j->msg.mn_Length = sizeof(job);
        j->sub = child;
        j->tree = tree;
        j->io = *io;
        if (wait == SH_SPAWN_BG) {
            /* in the background: streams it does not own are the shell's;
             * it gets its own handles on the same console (NIL: for input) */
            if (!(io->owned & SH_OWN_IN)) {
                j->io.in = (sh_fh)Open((STRPTR)"NIL:", MODE_OLDFILE);
                j->io.owned |= SH_OWN_IN;
            }
            /* output as os_run gives a background command: a file or a pipe is its own handle
             * on the shell's stream (bg_own_stream: it can outlive the shell, whose caller
             * Closes that stream); "*" was a console the process may not have: `echo bg &` in
             * `vsh script >file` (Run >NIL:) wrote nowhere */
            if (!(io->owned & SH_OWN_OUT)) {
                j->io.out = (sh_fh)((io->out && !IsInteractive((BPTR)io->out)) ? bg_own_stream(j, 0, (BPTR)io->out)
                                                                                 : own_handle((BPTR)io->out, MODE_NEWFILE));
                j->io.owned |= SH_OWN_OUT;
            }
            if (!(io->owned & SH_OWN_ERR)) {
                /* the shell's error stream: a file or a pipe its own handle on it (bg_own_stream),
                 * the same one as its output when the shell's two are one; a console its own
                 * handle on it. Never its output: the
                 * errors (and set -x) of a $( ) went into the capture */
                if (io->err && io->err == io->out && !(io->owned & SH_OWN_OUT))
                    j->io.err = j->io.out; /* one stream (2>&1 outside): its one own handle */
                else if (io->err && !IsInteractive((BPTR)io->err)) {
                    if ((j->io.err = (sh_fh)bg_own_stream(j, 1, (BPTR)io->err)) != 0)
                        j->io.owned |= SH_OWN_ERR;
                } else if (!(io->owned & SH_OWN_OUT) && !(io->out && !IsInteractive((BPTR)io->out)) &&
                           j->io.out != io->out)
                    j->io.err = j->io.out; /* the console handle opened for its output */
                else if ((j->io.err = (sh_fh)own_handle((BPTR)io->err, MODE_NEWFILE)) != 0)
                    j->io.owned |= SH_OWN_ERR;
            }
        }
        p = CreateNewProcTags(NP_Entry, (ULONG)subshell_proc, NP_Name, (ULONG)job_tname(j, "vsh subshell"),
                              NP_StackSize, VSH_STACK_SUB, NP_Cli, TRUE, TAG_END);
    }
    if (!p) {
        sh_io *o = j ? &j->io : 0;
        const sh_io *c = o ? o : io;
        if (c->owned & SH_OWN_IN)
            close_stream((BPTR)c->in);
        if (c->owned & SH_OWN_OUT)
            close_stream((BPTR)c->out);
        if ((c->owned & SH_OWN_ERR) && c->err != c->out)
            close_stream((BPTR)c->err);
        if (j)
            FreeVec(j);
        return -1;  /* child and tree stay the caller's */
    }
    j->task = &p->pr_Task;
    Forbid();
    j->next = live_jobs;
    live_jobs = j;
    Permit();
    if (j->io.owned & SH_OWN_OUT) {
        int i;
        Forbid();
        for (i = 0; i < 32; i++)
            if (pipe_tab[i].wr == (void *)j->io.out)
                pipe_tab[i].writer = j;
        Permit();
    }
    PutMsg(&p->pr_MsgPort, &j->msg);
    if (wait == SH_SPAWN_FG)
        return os_wait(os, (long)j);
    return (long)j;
}

/* The console's completion and colouring learn vsh's own words (its
 * builtins, functions, aliases and variables): sent before a prompt when
 * they have changed. A console that is not vtcon refuses the packet. */
static char words_sent[3][VTCON_WORDS_MAX];
static long words_sent_len[3] = { -1, -1, -1 };

static void send_words(sh_shell *sh)
{
    static char buf[VTCON_WORDS_MAX];
    struct FileHandle *fh = (struct FileHandle *)BADDR(Input());
    int kind;
    static int refused;
    if (refused || !fh || !fh->fh_Type)
        return;
    for (kind = 1; kind <= 2; kind++) {
        long n = sh_word_list(sh, kind == 1 ? SH_WORDS_COMMANDS : SH_WORDS_VARIABLES, buf,
                              sizeof(buf));
        if (n == words_sent_len[kind] && !memcmp(buf, words_sent[kind], n))
            continue;
        if (!DoPkt(fh->fh_Type, ACTION_VTCON_WORDS, fh->fh_Arg1,
                   kind == 1 ? VTCON_WORDS_COMMANDS : VTCON_WORDS_VARIABLES, (LONG)buf, n, 0)) {
            refused = 1; /* not vtcon (CON:): never again */
            return;
        }
        memcpy(words_sent[kind], buf, n);
        words_sent_len[kind] = n;
    }
}

/* COLUMNS and LINES (sh_check_winsize): the console window's size; another console refuses */
static int os_winsize(void *os, long *cols, long *rows)
{
    struct FileHandle *fh = (struct FileHandle *)BADDR(Input());
    vt_winsize w;
    (void)os;
    if (!fh || !fh->fh_Type || !DoPkt(fh->fh_Type, ACTION_VTCON_GWINSZ, fh->fh_Arg1, (LONG)&w, 0, 0, 0))
        return 0;
    *cols = w.ws_col;
    *rows = w.ws_row;
    return 1;
}

/* V93: programmable completion. Before a prompt a shell with `complete` specs arms the console; a Tab in the
 * line then answers the prompt's Read with the marker line (vtcon_packets.h ACTION_VTCON_COMPLETE), which
 * comp_answer runs through sh_complete and answers with the words. */
#if SH_COMP_NOSPACE != VTCON_COMP_NOSPACE || SH_COMP_DEFAULT != VTCON_COMP_DEFAULT
#error the completion flags of sh_exec.h and vtcon_packets.h differ
#endif
static int comp_refused;

static void comp_arm(sh_shell *sh)
{
    struct FileHandle *fh = (struct FileHandle *)BADDR(Input());
    if (!comp_refused && sh->ncomps && fh && fh->fh_Type &&
        !DoPkt(fh->fh_Type, ACTION_VTCON_COMPLETE, fh->fh_Arg1, 0, 0, VTCON_COMP_ARM, 0))
        comp_refused = 1; /* not vtcon: never again */
}

/* 1: line was the marker, answered */
static int comp_answer(sh_shell *sh, const char *line)
{
    static char words[4096];
    struct FileHandle *fh = (struct FileHandle *)BADDR(Input());
    size_t m = strlen(VTCON_COMPLETE_MARK);
    int flags;
    long n;
    if (strncmp(line, VTCON_COMPLETE_MARK, m) || !fh || !fh->fh_Type)
        return 0;
    n = sh_complete(sh, line + m, words, sizeof(words), &flags);
    DoPkt(fh->fh_Type, ACTION_VTCON_COMPLETE, fh->fh_Arg1, (LONG)words, n, flags, 0);
    return 1;
}

/* W46: the environment the window tells its programs (/term, /colors): asked
 * at the start and before a prompt, applied when it changed -- not every
 * prompt, so a `export TERM=x` typed by hand stays until the window says
 * something new. A console that does not know the packet is not asked again. */
static char env_sent[VTCON_ENV_MAX];
static long env_sent_len = -1;

static void sync_env(sh_shell *sh)
{
    char buf[VTCON_ENV_MAX];
    struct FileHandle *fh = (struct FileHandle *)BADDR(Input());
    static int refused;
    long n = 0;
    if (refused || !fh || !fh->fh_Type)
        return;
    memset(buf, 0, sizeof(buf));
    if (!DoPkt(fh->fh_Type, ACTION_VTCON_ENV, fh->fh_Arg1, (LONG)buf, sizeof(buf) - 2, 0, 0)) {
        refused = 1;
        return;
    }
    while (n < (long)sizeof(buf) - 1 && buf[n])
        n += (long)strlen(buf + n) + 1;
    if (n == env_sent_len && !memcmp(buf, env_sent, n))
        return;
    memcpy(env_sent, buf, n);
    env_sent_len = n;
    sh_apply_env(sh, buf, n);
}

/* The console's line history (history, V88): the vtcon handler owns the list (ACTION_VTCON_HISTORY in
 * vtcon_packets.h). A console that does not know the packet answers ERROR_ACTION_NOT_KNOWN to the first
 * COUNT, and the shell keeps its own list (sh_exec.c) and never asks again. */
#if SH_HIST_FILE != VTCON_HIST_FILE || SH_HIST_CONFIG != VTCON_HIST_CONFIG
#error the history operations of sh_exec.h and vtcon_packets.h differ
#endif
static int os_getenv(void *os, const char *name, char *buf, long max)
{
    (void)os;
    return GetVar((STRPTR)name, (STRPTR)buf, max, GVF_GLOBAL_ONLY) >= 0;
}

/* SetEnv / UnsetEnv: the global variable table (ENV:), the one os_getenv reads */
static int os_setenv(void *os, const char *name, const char *value)
{
    (void)os;
    if (!value)
        return DeleteVar((STRPTR)name, GVF_GLOBAL_ONLY) != 0;
    return SetVar((STRPTR)name, (STRPTR)value, -1, GVF_GLOBAL_ONLY) != 0;
}

static long os_hist(void *os, int op, long arg, char *buf, long max)
{
    struct FileHandle *fh = (struct FileHandle *)BADDR(Input());
    LONG r;
    (void)os;
    if (!fh || !fh->fh_Type)
        return -1;
    r = DoPkt(fh->fh_Type, ACTION_VTCON_HISTORY, fh->fh_Arg1, op, arg, (LONG)buf, max);
    if (op == SH_HIST_COUNT && r == DOSFALSE && IoErr() == ERROR_ACTION_NOT_KNOWN)
        return -1;
    if (op == SH_HIST_DEL || op == SH_HIST_ADD || op == SH_HIST_CLEAR || op == SH_HIST_CONFIG || op == SH_HIST_FILE)
        return r ? 1 : 0;
    return r;
}

/* ---- the prompt and the main loop ----------------------------------------------- */

/* On a vtcon console (term_marks) vsh tells the terminal where it is and
 * where its prompts are, as fish and VTE's vte.sh do: OSC 7 with the
 * directory (a new tab starts there), OSC 133 A/B around the prompt, C
 * before a command runs, D with its status after -- Right Amiga + Shift +
 * Up / Down then jump between prompts in the scrollback. */
static int term_marks;
static int command_ran;

static void put_str(const char *s)
{
    Write(Output(), (APTR)s, (LONG)strlen(s));
}

static void prompt(sh_shell *sh, int more)
{
    const char *ps;
    char *text;
    if (!more)
        sh_prompt_command(sh);
    ps = sh_get(&sh->ctx, more ? "PS2" : "PS1");
    text = sh_prompt(sh, ps ? ps : more ? "> " : SH_PS1_DEFAULT);
    if (term_marks && !more) {
        char b[600];
        char *dir = os_cwd(0);
        const char *host = sh_get(&sh->ctx, "HOSTNAME");
        if (command_ran) {
            char st[24];
            long v = sh->ctx.status, k = 0;
            char d[12];
            int m = 0;
            strcpy(st, "\033]133;D;");
            k = (long)strlen(st);
            do {
                d[m++] = (char)('0' + (v < 0 ? 0 : v) % 10);
                v /= 10;
            } while (v > 0 && m < 10);
            while (m)
                st[k++] = d[--m];
            st[k++] = 7;
            st[k] = 0;
            put_str(st);
            command_ran = 0;
        }
        if (dir && dir[0] && termurl_osc7(dir, host ? host : "", b, sizeof(b)))
            put_str(b);
        free(dir);
        put_str("\033]133;A\007");
    }
    if (text) {
        Write(Output(), text, (LONG)strlen(text));
        free(text);
    }
    if (term_marks && !more)
        put_str("\033]133;B\007");
}

/* $HOME as the name the current directory is shown by ("SYS:" is
 * "System:"), so the prompt can show it as ~ */
static void canonical_home(sh_shell *sh)
{
    const char *home = sh_get(&sh->ctx, "HOME");
    char name[256];
    BPTR lock = home ? Lock((STRPTR)home, SHARED_LOCK) : 0;
    if (!lock)
        return;
    if (NameFromLock(lock, (STRPTR)name, sizeof(name)) && strcmp(name, home))
        sh_set(&sh->ctx, "HOME", name);
    UnLock(lock);
}

/* Run a startup file if it is there. */
static void source_if(sh_shell *sh, const char *path)
{
    BPTR lock = Lock((STRPTR)path, SHARED_LOCK);
    char *cmd;
    if (!lock)
        return;
    UnLock(lock);
    cmd = (char *)malloc(strlen(path) + 12);
    if (!cmd)
        return;
    strcpy(cmd, "source '");
    strcat(cmd, path);
    strcat(cmd, "'");
    sh_run_text(sh, cmd, 0);
    free(cmd);
}

/* An environment variable of the system (ENV:) into the shell, if set. */
static void import_var(sh_shell *sh, const char *name)
{
    char v[256];
    if (GetVar((STRPTR)name, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) > 0)
        sh_set(&sh->ctx, name, v);
}

/* The process's local variables: the environment its parent gave it
 * (a Shell's Set variables; a Unix program -- screen, tcsh -- passing its
 * environment to vsh through ixemul's execve). Into the shell, exported,
 * as a Unix shell takes its environment. */
static void import_locals(sh_shell *sh)
{
    struct Process *me = (struct Process *)FindTask(0);
    struct LocalVar *lv;
    char v[512];
    for (lv = (struct LocalVar *)me->pr_LocalVars.mlh_Head; lv->lv_Node.ln_Succ;
         lv = (struct LocalVar *)lv->lv_Node.ln_Succ) {
        if (lv->lv_Node.ln_Type != LV_VAR || (lv->lv_Flags & GVF_BINARY_VAR) || !lv->lv_Node.ln_Name)
            continue;
        if (GetVar((STRPTR)lv->lv_Node.ln_Name, (STRPTR)v, sizeof(v), GVF_LOCAL_ONLY) < 0)
            continue;
        sh_set(&sh->ctx, lv->lv_Node.ln_Name, v);
        sh_export(&sh->ctx, lv->lv_Node.ln_Name);
    }
}

static int vsh_main(int argc, char **argv)
{
    static sh_shell sh;
    char line[1024];
    char *text = 0;
    long len = 0;
    const char *command = 0, *script = 0;
    int norc = 0, login = 0;
    static vproc vp;
    (void)version;
    (void)stack_cookie;
    HW_FILL();
    upassign_ensure(); /* vshrc's PATH names /UP-Term/bin: the assign first */
    vp.sh = &sh;
    vp.port = CreateMsgPort();
    if (!vp.port)
        return 20;
    sh_shell_init(&sh);
    sh.os.open = os_open;
    sh.os.close = os_close;
    sh.os.pipe = os_pipe;
    sh.os.run = os_run;
    sh.os.wait = os_wait;
    sh.os.ioerr = os_ioerr;
    sh.os.fault = os_fault;
    sh.os.done = os_done;
    sh.os.cont = os_cont;
    sh.os.isatty = os_isatty;
    sh.os.winsize = os_winsize;
    sh.os.stack = os_stack;
    sh.os.umask = os_umask;
    sh.os.spawn = os_spawn;
    sh.os.read = os_read;
    sh.os.ready = os_ready;
    sh.os.now = os_now;
    sh.os.remove = os_remove;
    sh.os.tmpdir = os_tmpdir;
    sh.os.echo = os_echo;
    sh.os.interrupted = os_interrupted;
    sh.os.signal = os_signal;
    sh.os.job_pid = os_job_pid;
    sh.os.cli_num = os_cli_num;
    sh.os.write = os_write;
    sh.os.read_line = os_read_line;
    sh.os.hist = os_hist;
    sh.os.getenv = os_getenv;
    sh.os.setenv = os_setenv;
    sh.os.chdir = os_chdir;
    sh.os.cwd = os_cwd;
    sh.os.realpath = os_realpath;
    sh.os.stat = os_stat;
    sh.os.data = &vp;
    sh.stack_limit = stack_limit_here();
    sh.ctx.listdir = list_dir;
    sh.ctx.nocase = 1;
    sh.ctx.pid = (long)FindTask(0);
    sh.io.in = (sh_fh)Input();
    sh.io.out = (sh_fh)Output();
    /* standard error is the process's error stream (RunCommand/SystemTags set it with SYS_Error),
     * Output() only when there is none: `vsh x 2>f` and a 2>f on a group around vsh must not
     * find the shell's own messages in stdout */
    sh.io.err = (sh_fh)(((struct Process *)FindTask(0))->pr_CES ? ((struct Process *)FindTask(0))->pr_CES : Output());
    sh.io.owned = 0;
    sh_set(&sh.ctx, "HOME", "SYS:");
    import_var(&sh, "HOME");
    import_var(&sh, "USER");
    import_var(&sh, "HOST");
    import_var(&sh, "HOSTNAME");
    import_locals(&sh);
    {
        /* a parent's UMASK (octal) is the shell's own mask too */
        char um[16];
        if (GetVar((STRPTR)"UMASK", (STRPTR)um, sizeof(um), GVF_LOCAL_ONLY) > 0) {
            const char *p = um;
            int m = 0;
            while (*p >= '0' && *p <= '7')
                m = m * 8 + (*p++ - '0');
            if (!*p && p != um && m <= 0777)
                sh.umask = m;
        }
    }
    {
        /* on a vtcon console (it answers TCGETA) the programs vsh runs get
         * its terminal type -- a global TERM is another console's -- and
         * its termcap unless one is set. Not globally: a ROM CON: window
         * cannot show vtcon's sequences (dist/Install). */
        vt_termios t;
        struct FileHandle *fh = (struct FileHandle *)BADDR(Input());
        if (fh && fh->fh_Type && DoPkt(fh->fh_Type, ACTION_VTCON_TCGETA, fh->fh_Arg1, (LONG)&t, 0, 0, 0)) {
            BPTR lock;
            import_var(&sh, "TERMCAP");
            /* a TERM the parent set is the terminal's (screen sets
             * "screen" for its windows, which are PTY: -- vtcon consoles
             * too); a global one is another console's */
            {
                char lt[64];
                if (GetVar((STRPTR)"TERM", (STRPTR)lt, sizeof(lt), GVF_LOCAL_ONLY) <= 0)
                    sh_set(&sh.ctx, "TERM", "vtcon");
            }
            sh_export(&sh.ctx, "TERM");
            term_marks = 1; /* OSC 7 and 133 around the prompts (prompt()) */
            if (!sh_get(&sh.ctx, "TERMCAP") && (lock = Lock((STRPTR)"ENV:up-term/termcap.vtcon", SHARED_LOCK))) {
                UnLock(lock);
                sh_set(&sh.ctx, "TERMCAP", "/ENV/up-term/termcap.vtcon");
            }
            if (sh_get(&sh.ctx, "TERMCAP"))
                sh_export(&sh.ctx, "TERMCAP");
            sync_env(&sh); /* the window's /term and /colors beat the default above */
        }
    }
    /* vsh -c COMMAND [NAME [ARG ...]] and vsh FILE [ARG ...], as sh: run
     * it and end with its status, no prompts ($- has no "i"). screen's
     * printcmd, vim's :! and other ports run $SHELL -c. */
    {
        sh_invoke_info inf;
        sh_invoke(&sh, argc, argv, IsInteractive(Input()), &inf);
        in_script = !(sh.opts & SO_INTERACTIVE);
        command = inf.command;
        script = inf.script;
        norc = inf.norc;
        login = inf.login;
        if (inf.exit_now) {
            command = "true";
            sh.exiting = 1;
            sh.exit_status = inf.status;
        }
    }
    /* AmigaDOS leaves a command's argument line in its input buffer (for
     * ReadArgs); unread, vsh took it as its first, empty, command line
     * and printed a second prompt (rig, 2026-09-29) */
    Flush(Input());
    /* the system's startup file (ENVARC:vsh/vshrc, copied to ENV: at boot),
     * then the user's */
    if (login && !norc)
        sh_startup_login(&sh);
    if (!norc)
        source_if(&sh, "ENV:vsh/vshrc");
    canonical_home(&sh);
    {
        const char *home = sh_get(&sh.ctx, "HOME");
        char *p = (char *)malloc(strlen(home) + 10);
        if (p) {
            strcpy(p, home);
            if (*p && p[strlen(p) - 1] != ':' && p[strlen(p) - 1] != '/')
                strcat(p, "/");
            strcat(p, ".vshrc");
            if (!norc)
                source_if(&sh, p);
            free(p);
        }
        canonical_home(&sh);
    }
    sh_startup_path(&sh);
    sh_startup_env(&sh);
    if (!command && !script && IsInteractive(Input())) {
        /* bash's HISTFILE. On a vtcon console the console keeps the list, in the shell's HISTFILE when it
         * has one (sh_hist_config tells it), else in its own default (handler/histfile.h: UP-Term:var/vtcon);
         * on another console the shell keeps it, by default in the file it always used */
        if (!sh_get(&sh.ctx, "HISTFILE") && !sh_hist_console(&sh))
            sh_set(&sh.ctx, "HISTFILE", "ENVARC:vtcon.history");
        sh_hist_load(&sh);
        sh_inputrc(&sh);
    }
    if (command)
        sh_run_text(&sh, command, 0);
    else if (script)
        sh_run_script(&sh); /* the arguments stay $1 ... */
    for (;;) {
        long n;
        int incomplete = 0;
        if (sh.exiting || command || script)
            break;
        if (!text) {
            sh_notify(&sh);
            send_words(&sh);
            sync_env(&sh);
            sh_hist_config(&sh);
            sh_check_winsize(&sh);
        }
        if (IsInteractive(Input())) /* a script or a pipe gets no prompts */
            prompt(&sh, text != 0);
        else if (!text && (sh.opts & SO_INTERACTIVE))
            sh_prompt_command(&sh); /* vsh -i reading a pipe: PROMPT_COMMAND still runs, as in bash */
        if (IsInteractive(Input())) {
            char *got;
            sh_prompt_mode(&sh, (sh_fh)Input()); /* cooked again, whatever the last command left (sh_exec.h) */
            if (!text)
                comp_arm(&sh);
            while ((got = (char *)FGets(Input(), (STRPTR)line, sizeof(line))) != 0 && comp_answer(&sh, line))
                ;
            if (!got)
                break;
        } else if (os_read_line(0, (sh_fh)Input(), line, sizeof(line)) < 0)
            break; /* a file or a pipe: line by line, as the commands that share it must see it */
        if (!text && (sh.opts & SO_INTERACTIVE) && (sh.opts & SO_HISTEXP)) {
            /* the first line of a command: !! !$ ^a^b ... (bash shows the expanded line on its
             * error stream, as vsh_host does: on Output() it was in the command's output) */
            char *ex;
            int po, r = sh_hist_expand(&sh, line, &ex, &po);
            if (r < 0)
                continue;
            if (r > 0) {
                long m = (long)strlen(ex);
                Write((BPTR)sh.io.err, ex, m);
                sh_hist_replace(&sh, ex, po);
                if (po) {
                    free(ex);
                    continue;
                }
                if (m >= (long)sizeof(line))
                    m = (long)sizeof(line) - 1;
                memcpy(line, ex, (size_t)m);
                line[m] = 0;
                free(ex);
            }
        }
        n = (long)strlen(line);
        {
            char *t = (char *)realloc(text, len + n + 1);
            if (!t)
                break;
            text = t;
            memcpy(text + len, line, n + 1);
            len += n;
        }
        SetSignal(0, SIGBREAKF_CTRL_C); /* a Ctrl-C at the prompt is not for this line */
        if (term_marks && !command_ran && text[strspn(text, " \t\n")]) {
            char cb[TERMURL_CMD_ENC + 40]; /* a command's output starts here, with its line */
            if (termurl_osc133c(text, cb, sizeof(cb)))
                put_str(cb);
            else
                put_str("\033]133;C\007");
            command_ran = 1;
        }
        sh.ps0_on = (sh.opts & SO_INTERACTIVE) != 0;
        sh_run_text(&sh, text, &incomplete);
        sh.ps0_on = 0;
        if (incomplete)
            continue;
        free(text);
        text = 0;
        len = 0;
    }
    free(text);
    sh_exit_trap(&sh); /* trap ... EXIT: end of input, exit, a script's end */
    sh_hist_save(&sh);
    {
        long st = sh.exiting ? sh.exit_status : sh.ctx.status;
        TR("exit free", st, 0);
        sh_shell_free(&sh);
        TR("exit port", 0, 0);
        orphan_jobs(vp.port);
        DeleteMsgPort(vp.port);
        TR("exit return", 0, 0);
        HW_REPORT("main");
        return (int)st;
    }
}

/* The interpreter recurses (a function in a loop in a pipeline ...); a
 * Shell's default stack is 4 KB on 3.1, so vsh runs on a 64 KB stack of
 * its own when it was given less, as its subshell processes do. Only
 * statics across the swap: locals of this frame live on the old stack. */
#define VSH_STACK 262144
static struct StackSwapStruct swap;
static int g_argc, g_rc;
static char **g_argv;

/* The call between the two StackSwaps takes no arguments and goes
 * through a volatile pointer: vbcc popped vsh_main's arguments only after
 * the second swap -- 8 bytes off the old stack, so main returned through a
 * wrong address (#8000000B when a vsh started by vsh ended: vsh's runner
 * gives it 16000 bytes, so it swaps). Nothing may be left to pop, and the
 * call must not be inlined into main. */
static int vsh_entry(void)
{
    return vsh_main(g_argc, g_argv);
}

static int (*volatile vsh_entry_ptr)(void) = vsh_entry;

struct Library *IconBase;

#define WB_WINDOW "XCON:0/20/640/400/UP-Term/CLOSE"

/* A copy of the Workbench process's command path, the user's (LoadWB
 * took it from the startup Shell), for the Shell vsh starts from
 * Workbench (NP_Path: that process frees it). 0: none. */
static BPTR wb_path(void)
{
    BPTR *field, head = 0;
    Forbid();
    field = cmdpath_field(cmdpath_workbench());
    if (field)
        head = cmdpath_copy(*field, 0);
    Permit();
    return head;
}

/* No console to print to (Workbench): the XCON: window did not open because
 * the handler is not mounted. Say so in a requester. Only that failure: any
 * other one (no memory, ...) keeps the plain return code. */
struct IntuitionBase *IntuitionBase;

static void wb_no_xcon(LONG err)
{
    if (err != ERROR_DEVICE_NOT_MOUNTED && err != ERROR_OBJECT_NOT_FOUND)
        return;
    if ((IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 36)) != 0) {
        struct EasyStruct es;
        es.es_StructSize = sizeof(es);
        es.es_Flags = 0;
        es.es_Title = (UBYTE *)"UP-Term";
        es.es_TextFormat = (UBYTE *)"%s";
        es.es_GadgetFormat = (UBYTE *)"Cancel";
        EasyRequest(0, &es, 0, (LONG)bmsg_xcon_missing());
        CloseLibrary((struct Library *)IntuitionBase);
    }
}

/* Started from Workbench (the UP-Term icon; P8): no console and no CLI.
 * Open the window the icon names (tooltype WINDOW=, from the project icon
 * when there is one) and run vsh in it as a Shell process of its own --
 * a CLI for the path and the stack, the window as its console -- then
 * end: the window belongs to that vsh (it closes when vsh exits). */
static int wb_start(struct WBStartup *wb)
{
    static char spec[256], self[256], cmd[280];
    struct WBArg *icon = &wb->sm_ArgList[wb->sm_NumArgs > 1 ? 1 : 0];
    struct Process *me = (struct Process *)FindTask(0);
    BPTR win, out;
    strcpy(spec, WB_WINDOW);
    if ((IconBase = OpenLibrary((STRPTR)"icon.library", 36)) != 0) {
        BPTR old = CurrentDir(icon->wa_Lock);
        struct DiskObject *d = GetDiskObject((STRPTR)icon->wa_Name);
        CurrentDir(old);
        if (d) {
            char *w = (char *)FindToolType((STRPTR *)d->do_ToolTypes, (STRPTR)"WINDOW");
            if (w && *w) {
                strncpy(spec, w, sizeof(spec) - 1);
                spec[sizeof(spec) - 1] = 0;
            }
            FreeDiskObject(d);
        }
        CloseLibrary(IconBase);
    }
    /* this program's own file, to run it again in the new Shell */
    if (!NameFromLock(wb->sm_ArgList[0].wa_Lock, (STRPTR)self, sizeof(self)) ||
        !AddPart((STRPTR)self, (STRPTR)wb->sm_ArgList[0].wa_Name, sizeof(self)))
        strcpy(self, "C:vsh");
    win = Open((STRPTR)spec, MODE_NEWFILE);
    if (!win) {
        wb_no_xcon(IoErr());
        return 20;
    }
    /* a second handle on the same window (another Open of XCON: would be
     * another window): "*" with the window as our console */
    me->pr_ConsoleTask = ((struct FileHandle *)BADDR(win))->fh_Type;
    out = Open((STRPTR)"*", MODE_NEWFILE);
    if (!out) {
        Close(win);
        return 20;
    }
    strcpy(cmd, "\"");
    strcat(cmd, self);
    strcat(cmd, "\"");
    {
        /* it starts at home ($HOME, else SYS:), not in the drawer vsh is in,
         * with the user's command path */
        char home[256];
        BPTR dir, old = 0, path = wb_path();
        LONG rc;
        if (GetVar((STRPTR)"HOME", (STRPTR)home, sizeof(home), GVF_GLOBAL_ONLY) <= 0)
            strcpy(home, "SYS:");
        if ((dir = Lock((STRPTR)home, SHARED_LOCK)) != 0)
            old = CurrentDir(dir);
        rc = SystemTags((STRPTR)cmd, SYS_Input, win, SYS_Output, out, SYS_UserShell, TRUE,
                        SYS_Asynch, TRUE, NP_ConsoleTask, (ULONG)me->pr_ConsoleTask,
                        path ? NP_Path : TAG_IGNORE, path, TAG_END);
        if (dir)
            UnLock(CurrentDir(old));
        if (rc == -1) {
            /* not started: the path and the streams are still ours */
            while (path) {
                BPTR *n = (BPTR *)BADDR(path);
                path = n[0];
                UnLock(n[1]);
                FreeVec(n);
            }
            Close(out);
            Close(win);
            return 20;
        }
    }
    me->pr_ConsoleTask = 0;
    return 0;
}

int main(int argc, char **argv)
{
    struct Task *me = FindTask(0);
    APTR stack;
    if (argc == 0)
        return wb_start((struct WBStartup *)argv);
    if (qmark_argv(argc, argv) && strcmp(argv[1], "-h"))
        argv[1] = (char *)"--help"; /* `vsh ?` shows the usage and ends, as --help does (sh_invoke); -h stays bash's hashall */
    g_argc = argc;
    g_argv = argv;
    if ((ULONG)me->tc_SPUpper - (ULONG)me->tc_SPLower >= VSH_STACK)
        return vsh_main(argc, argv);
    stack = AllocVec(VSH_STACK, MEMF_ANY);
    if (!stack)
        return vsh_main(argc, argv);
    swap.stk_Lower = stack;
    swap.stk_Upper = (ULONG)stack + VSH_STACK;
    swap.stk_Pointer = (APTR)swap.stk_Upper;
    StackSwap(&swap);
    g_rc = vsh_entry_ptr();
    StackSwap(&swap);
    FreeVec(stack);
    return g_rc;
}
