/* vsh's executor: runs a parsed tree. The control logic (lists, && ||,
 * if/while/until/for/case, functions, builtins, redirections, pipelines)
 * is portable; everything the OS does goes through sh_os, which the
 * Amiga shell implements with DOS and the host tests fake. */
#ifndef SH_EXEC_H
#define SH_EXEC_H
#include "sh_parse.h"
#include "sh_expand.h"
#include "sh_path.h"

/* An open stream: an opaque handle of the OS layer (a BPTR on the Amiga). */
typedef long sh_fh;

#define SH_SIG_NOSENDER (-2) /* os.signal: the sender is missing, os.signal_why names it */
#define SH_NOFH 0L

/* A command's standard streams. */
typedef struct sh_io {
    sh_fh in, out, err;
    int owned;             /* SH_OWN_*: streams opened for this command, closed when it ends */
    int fdmark;            /* with SH_OWN_FDS: the shell's fd table undo height before this command's redirections */
} sh_io;

#define SH_OWN_IN  1
#define SH_OWN_OUT 2
#define SH_OWN_ERR 4
#define SH_OWN_FDS 8   /* the command changed the shell's fd table (fds 3 and up): undone when it ends */
#define SH_FDMAX   61  /* the table holds fds 3 .. 63 */
#define SH_FDUNDO  64

#define SH_OPEN_READ   0
#define SH_OPEN_WRITE  1   /* create / truncate */
#define SH_OPEN_APPEND 2
#define SH_OPEN_RDWR   3   /* read and write an existing or new file, no truncation (<>) */

struct sh_shell;

/* os.spawn's wait argument */
#define SH_SPAWN_BG    0
#define SH_SPAWN_FG    1
#define SH_SPAWN_STAGE 2

/* What stat says about a name (test -e -f -d -s -r -w -x -L -nt -ef ...). */
#define SH_ST_FILE  1
#define SH_ST_DIR   2
#define SH_ST_CHAR  3
#define SH_ST_BLOCK 4
#define SH_ST_FIFO  5
#define SH_ST_SOCK  6
#define SH_ST_OTHER 7
typedef struct sh_stat {
    int type;              /* SH_ST_* */
    int link;              /* a symbolic link (nofollow lookup only) */
    long size;
    long mtime, atime;     /* seconds */
    long mtime_ns, atime_ns; /* and their nanoseconds (0 where the system has none) */
    unsigned mode;         /* rwxrwxrwx plus 04000 set-uid, 02000 set-gid, 01000 sticky */
    unsigned access;       /* what this user may do: 4 read, 2 write, 1 execute */
    int owned, group;      /* owned by the effective user / group */
    long dev, ino;         /* identity, for -ef */
} sh_stat;

/* run(wait) and wait: the command was suspended (^Z) and still exists;
 * sh_os.stopped holds its job id (see sh_os.cont). */
#define SH_STOPPED (-1000L)
/* os.run(wait SH_SPAWN_FG) of a file that does not load and is an AmigaDOS script (sh_amiga_script_file): nothing
 * was started and no stream was touched; the executor runs the script in this shell (start_program) */
#define SH_RUN_AMIGA_SCRIPT (-1001L)
/* $? of a suspended command: 128 + SIGTSTP (18, as ixemul numbers it) */
#define SH_STATUS_STOPPED 146

/* signals 1..31 as ixemul (BSD) numbers them; index 0 of the trap table is EXIT */
#define SH_NSIG 32
#define TRAP_ERR   SH_NSIG
#define TRAP_DEBUG (SH_NSIG + 1)
#define TRAP_RETURN (SH_NSIG + 2)
#define SH_NTRAP   (SH_NSIG + 3)

#define SH_ID_PPID 0
#define SH_ID_UID  1
#define SH_ID_EUID 2

typedef struct sh_os {
    sh_fh (*open)(void *os, const char *path, int mode);
    void  (*close)(void *os, sh_fh fh);
    /* a pipe: data written to *wr is read from *rd; 0 = ok */
    int   (*pipe)(void *os, sh_fh *rd, sh_fh *wr);
    /* start argv as a command with io; the streams io->owned marks become
     * the OS layer's to close -- when the command ends, or at once if it
     * cannot start (the caller never closes them again). wait, as for spawn:
     * SH_SPAWN_FG returns its exit status (-1: not found); SH_SPAWN_BG (a `&`
     * job, a coproc) and SH_SPAWN_STAGE (a pipeline stage the caller waits
     * for) return a job id (> 0) for sh_os.wait, or -1. A BG job gets handles
     * of its own for the streams it does not own (it can outlive the shell);
     * a STAGE shares them: the last stage of `a | b` inside $( ) or in a
     * stage of an outer pipeline writes to a pipe, which has no lock to
     * duplicate, and a BG handle there was NIL: */
    long  (*run)(void *os, char **argv, const char *quoted, const sh_io *io, int wait);
    /* quoted: 0, or per argv word nonzero when the word had a quoted part in the source (sh_list.q); the OS
     * layer sends such a word to a command quoted whole, so "rc=0" stays one item, not a KEY=value keyword */
    long  (*wait)(void *os, long job);            /* its exit status */
    int   (*done)(void *os, long job);            /* 1: it has ended (wait returns at once) */
    /* Run a subshell: tree in a process of its own with child, a clone of
     * the shell (sh_shell_clone). The OS layer sets child->os.data (and
     * ctx.pid) for that process and calls sh_run_child there, which runs
     * the tree, closes io's owned streams and frees child and tree. The
     * streams io->owned marks are the OS layer's from here, as with run.
     * wait SH_SPAWN_FG: the exit status; SH_SPAWN_BG (a `&` job) and
     * SH_SPAWN_STAGE (a pipeline stage the caller waits for): a job id for
     * wait/done. A BG job gets handles of its own for the streams it does
     * not own; a STAGE keeps exactly the streams it is given. -1: it could
     * not start -- child and tree stay the caller's (the streams do not).
     * 0 (no spawn): subshells run in the shell's own process. */
    long  (*spawn)(void *os, struct sh_shell *child, sh_parse *tree, const sh_io *io, int wait);
    long  (*read)(void *os, sh_fh fh, char *buf, long max); /* raw; 0 at the end */
    /* the signal that arrived since the last call: 2 INT (Ctrl-C), 3 QUIT (the Amiga's
     * break bit E, as kill sends QUIT); 0 = none */
    int   (*interrupted)(void *os);
    long  (*write)(void *os, sh_fh fh, const char *buf, long n);
    long  (*read_line)(void *os, sh_fh fh, char *buf, long max); /* -1 at the end */
    int   (*chdir)(void *os, const char *path);    /* 0 = ok */
    /* 0 = ok; nofollow: do not follow a symbolic link (test -L) */
    int   (*stat)(void *os, const char *path, sh_stat *st, int nofollow);
    char *(*cwd)(void *os);                        /* malloc'ed */
    int   (*isatty)(void *os, sh_fh fh);           /* test -t (0 = none: never) */
    /* the stack commands get, in bytes: set it (bytes > 0), and return it
     * (0 = none: the builtin stack says so) */
    long  (*stack)(void *os, long bytes);
    /* Job control (cont 0: none). While the shell sets `suspendable` (it
     * waits for one simple command in the foreground), run(wait) and wait
     * may return SH_STOPPED: the command was suspended and still exists,
     * and `stopped` is its job id for wait/done/cont. cont continues a
     * stopped job (SIGCONT); 0 = ok. */
    int   (*cont)(void *os, long job);
    int   suspendable;
    long  stopped;
    /* The umask builtin's mask, passed to the OS layer so commands it starts
     * inherit it (0 = none: the mask is kept by the shell only). */
    void  (*umask)(void *os, int mask);
    /* kill: send sig (0: only test it exists) to a process, or a job id (is_job) of this shell; 0 = ok,
     * -1 no such process or job, SH_SIG_NOSENDER: the target is there but the OS layer's way to send
     * the signal is missing, and signal_why says what (vsh: no ixkill); 0 in the table: kill reports
     * it cannot */
    int   (*signal)(void *os, long target, int sig, int is_job);
    /* the pid of a job id as the process sees it (ixemul getpid: the Task address); 0: none known (the job id is its pid);
     * 0 in the table: the job id is the pid */
    long  (*job_pid)(void *os, long job);
    const char *signal_why;
    /* read -t: 1 when input is waiting (or at its end) within ms milliseconds, 0 on timeout;
     * 0 in the table: always ready */
    int   (*ready)(void *os, sh_fh fh, long ms);
    /* read -s: terminal echo off (0) or on (1) for fh; 0 in the table: no effect */
    void  (*echo)(void *os, sh_fh fh, int on);
    /* the time of day: seconds since 1970 and, in *usec, the microseconds (SECONDS, EPOCHSECONDS,
     * EPOCHREALTIME, the RANDOM seed); 0 in the table: always 0 */
    long  (*now)(void *os, long *usec);
    /* PPID, UID, EUID: what is SH_ID_*; 0 in the table: 0 */
    long  (*sysid)(void *os, int what);
    /* the size of the terminal the shell reads from: 1 with *cols and *rows, 0 not a terminal; 0 in the table: none */
    int   (*winsize)(void *os, long *cols, long *rows);
    /* delete a file (process substitution and here-document temp files); 0 = ok; 0 in the table: files stay */
    int   (*remove)(void *os, const char *path);
    /* the directory prefix of process substitution temp files, ending in : or / ("T:", "RAM:", "/tmp/"); 0 in the table: "T:" */
    const char *(*tmpdir)(void *os);
    /* the processor time this shell and its children have used, in microseconds (times, time): own user,
     * own system, children user, children system; 0 in the table: all 0 (the Amiga keeps no per-process times) */
    void  (*cpu)(void *os, long *t4);
    /* the physical form of a path: symbolic links and soft assigns resolved (cd -P, pwd -P); malloc'ed, 0 when it
     * cannot be resolved; 0 in the table: the paths the shell has are taken as physical */
    char *(*realpath)(void *os, const char *path);
    /* the console's line history (history): op is SH_HIST_*; a result below 0 for COUNT means the console does not
     * have one, and the shell keeps a list of its own from then on; 0 in the table: the shell's own list */
    long  (*hist)(void *os, int op, long arg, char *buf, long max);
    /* the system's variable of this name (vsh: ENV:), copied into buf (max bytes, NUL ended): 1 when it is set,
     * 0 when not; a $name the shell has no variable for is looked up here, so a SetEnv done before the shell
     * started or by a command it ran is seen as in the AmigaDOS Shell. 0 in the table: no such store */
    int   (*getenv)(void *os, const char *name, char *buf, long max);
    /* the secondary result (AmigaDOS IoErr) of the last command run(wait)/wait finished, returned once and
     * cleared (a second call gives 0); 0 in the table: none. `why` explains it */
    long  (*ioerr)(void *os);
    /* the system's text for a secondary result (AmigaDOS Fault), copied into buf (max bytes, NUL ended); 1 when
     * there is one; 0 in the table: no text */
    int   (*fault)(void *os, long code, char *buf, long max);
    /* set (value) or delete (value 0) the system's variable of this name (vsh: ENV:), as the AmigaDOS Shell's
     * SetEnv and UnsetEnv; 1 when done; 0 in the table: no store, setenv/unsetenv refuse */
    int   (*setenv)(void *os, const char *name, const char *value);
    /* the CLI number of a background job's process (AmigaDOS Run's `[CLI n]` banner; the Amiga: its pr_TaskNum); 0 or
     * 0 in the table: none known, Run prints no banner */
    long  (*cli_num)(void *os, long job);
    void *data;
} sh_os;
#define SH_HIST_COUNT 0   /* the number of lines */
#define SH_HIST_GET   1   /* line arg (0 = oldest) into buf (max bytes): its length, -1 none */
#define SH_HIST_ADD   2   /* buf: one more line, in memory only */
#define SH_HIST_DEL   3   /* delete line arg: 0 ok, -1 none */
#define SH_HIST_CONFIG 5  /* buf: "HISTSIZE\nHISTFILESIZE\nHISTCONTROL" for the console that keeps the list */
#define SH_HIST_CLEAR 4   /* empty the list, in memory only */
#define SH_HIST_FILE  6   /* buf: the shell's HISTFILE, "" none: the file the console keeps the list in */

typedef struct sh_func {
    char *name;
    char *src;             /* the file it was defined in (BASH_SOURCE) */
    sh_parse body;         /* its own copy of the body (body.tree) */
    int busy;              /* running: a redefinition retires the old body */
    int gone;              /* unset -f in a shared subshell: hides the parent's function (no body) */
    struct sh_func *next;
} sh_func;

/* One level of the call stack: a function call or a sourced file (FUNCNAME, BASH_SOURCE, BASH_LINENO) */
typedef struct sh_frame {
    char *name, *src;      /* the function (or "source") and the file its code is in */
    long line;             /* the line it was called from */
} sh_frame;

typedef struct sh_retired {
    sh_parse p;            /* a function body replaced while it ran */
    struct sh_retired *next;
} sh_retired;

/* Shell options (sh_shell.opts): one table in sh_exec.c names them, gives their
 * letter for set/$-/invocation. SO_INTERACTIVE, SO_STDIN, SO_COMMAND are the
 * invocation's i, s, c. */
#define SO_ALLEXPORT   0x1UL
#define SO_BRACEEXPAND 0x2UL
#define SO_ERREXIT     0x4UL
#define SO_HASHALL     0x8UL
#define SO_NOCLOBBER   0x10UL
#define SO_NOEXEC      0x20UL
#define SO_NOGLOB      0x40UL
#define SO_NOUNSET     0x80UL
#define SO_PIPEFAIL    0x100UL
#define SO_VERBOSE     0x200UL
#define SO_XTRACE      0x400UL
#define SO_INTERACTIVE 0x800UL
#define SO_COMMAND     0x1000UL
#define SO_STDIN       0x2000UL
#define SO_POSIX       0x4000UL
#define SO_LASTPIPE    0x8000UL   /* shopt lastpipe: the last stage of a pipeline runs in the shell */
#define SO_ICOMMENTS   0x10000UL
#define SO_ERRTRACE    0x40000UL  /* set -E: functions and subshells inherit the ERR trap */
#define SO_FUNCTRACE   0x80000UL  /* set -T: functions and subshells inherit DEBUG and RETURN */
#define SO_HISTEXP     0x100000UL /* set -H: history expansion (!! !$ ^a^b) of an interactive shell's lines, on by default there */
#define SO_INERT       0x20000UL  /* the accepted names with no effect (emacs vi history ...): first of many */

/* a temp file of a here-document or process substitution: removed when the command using it ends;
 * cmd (>( ) only) runs first, reading the file */
typedef struct sh_tmp {
    char *path, *cmd;
} sh_tmp;

typedef struct sh_shell {
    sh_ctx ctx;
    unsigned long opts;    /* SO_* */
    unsigned long inert;   /* set -o options with no effect (vi, emacs ...): bit i for sh_optab[i]; per shell, a
                            * subshell process shares vsh's static data (set +o vi there turned it off here) */
    sh_fh cp_close[2];     /* coproc: the shell's ends of its pipes; an OS layer whose subshell process has copies of
                            * the handles (a fork) closes them there, or the command never sees the end of its input */
    int dirstack_gone;     /* unset DIRSTACK: it stops mirroring the directory stack */
    unsigned long bi_errs; /* builtin error messages so far (err2): posix mode tells a failed special builtin by it */
    int cond_depth;        /* errexit is ignored while > 0: if/while conditions, !, && || lists */
    int xlevel;            /* xtrace nesting: $( ) adds a PS4 character */
    char flagbuf[40];      /* $- */
    sh_os os;
    sh_io io;              /* the shell's own streams */
    int io_own;            /* SH_OWN_IN/OUT/ERR: the streams of io the shell opened itself (exec >f):
                            * closed when exec replaces them or when the shell is freed */
    sh_func *funcs;
    sh_list aliases;       /* "name=value" */
    /* a shared subshell (sh_shell_clone, share) reads its parent's functions and aliases in place, as
     * ctx.base its variables: funcs and aliases hold only what it defines or unsets itself (a function
     * with gone set, an alias "name" without =, hides the parent's) */
    const sh_func *funcs_base;
    const sh_list *aliases_base;
    sh_list hist;          /* history: the shell's own list, used only when the console has none (os.hist) */
    int hist_native;       /* 0 not asked yet, 1 the console keeps the list, -1 the shell does */
    char *hx_old, *hx_new, *hx_find; /* history expansion: the last :s/old/new/ and the last !?str? */
    char *hist_cfg;        /* what sh_hist_config last sent */
    char *hist_file_sent;  /* the HISTFILE sh_hist_config last told the console */
    int ps0_on;            /* the interactive loop is reading: sh_run_text shows PS0 before a command runs */
    long hist_base;        /* history numbers start after this many lines that HISTSIZE dropped */
    long hist_saved;       /* history -a: the lines before this index are in the file already */
    sh_list hashtab;       /* hash: "name\tpath\thits" in the order they were added */
    char *hashpath;        /* the PATH the hash table was built for */
    sh_list disabled;      /* enable -n: the builtins switched off */
    sh_list env_hidden;    /* names the script unset: the system's variable of that name (ENV:) stays hidden from $name */
    int exiting;           /* exit ran: stop */
    int failat_leak;       /* a finished script called FailAt: the script that ran it takes failat_leak_val */
    long failat_leak_val;
    int amiscr_depth;     /* AmigaDOS scripts running inside run_tokens: a nested one starts at amiscr_failat */
    long amiscr_failat;
    int run_banner;        /* the background job being added is AmigaDOS Run's: add_job prints no `[n] pid` line */
    int amiscr_reported;   /* the running script already printed its "X failed returncode" line */
    int amiscr_load_rc;    /* rc when the .key binding refuses the call (20, or 10 for a missing /A) */
    int amiscr_q1;         /* execute: the first script argument was quoted, so a "?" there is a plain argument, not the template request (S7c-7 b) */
    const char *cmd_q;     /* the running builtin's argv quoted flags (sh_list.q), for exec; 0 outside a builtin */
    long exit_status;
    int breaking;          /* break / continue levels pending */
    int continuing;
    int returning;         /* return in a function */
    int loop_depth, func_depth;
    long jobs[32];         /* background job ids, 0 = free */
    char *job_text[32];
    char job_stopped[32];  /* suspended (^Z), until fg or bg */
    long job_pid[32];      /* the process address of the job (what $! and kill/wait/jobs -p show, as ixemul's getpid), 0: the job id itself */
    long job_seq[32];      /* when the job was added or last stopped: the newest is the current job (%+) */
    long job_seqno;
    char job_foreign[32];  /* a clone's copy of its parent's job: listed by jobs, never waited for */
    char **dirstk;         /* pushd/popd: the directories under the current one, top first */
    int ndirstk;
    char job_nohup[32];    /* disown -h: kept in the table */
    int warned_stopped;    /* exit said once that jobs are stopped */
    sh_retired *retired;   /* freed with the shell */
    int intr;              /* Ctrl-C: unwinding to the prompt */
    unsigned long stack_limit; /* the OS layer's: below this stack address the
                               * interpreter stops ("nested too deeply"), 0 = none */
    int subst_ran;         /* a $( ) ran in the current command ... */
    long subst_status;     /* ... with this status (assignments only: the command's $?) */
    int heredocs;          /* numbering for here-document temp files */
    struct sh_tmp *tmps;   /* temp files to remove when the command that uses them ends (and >( ) bodies to run first) */
    int ntmp, captmp;
    struct { sh_fh fh; int own; } fdt[SH_FDMAX]; /* the shell's fds 3 and up (index = fd - 3); own: closed when no slot or stream uses it */
    struct { int slot; sh_fh fh; int own; } fdundo[SH_FDUNDO]; /* values the current commands' redirections replaced */
    int nundo;
    struct sh_fddefer *fddefer; /* handles a running background job still uses, closed when it is waited for */
    sh_fh closed[8];       /* null-device streams standing for a stream closed with n>&- (see put) */
    int nclosed;
    int wfail;             /* a builtin wrote to one of them: its status becomes 1 */
    char *traps[SH_NTRAP]; /* trap actions: [0] EXIT, [n] signal n, then ERR DEBUG RETURN (0: none, "": ignored) */
    int debug_done;        /* the DEBUG trap already ran for the simple command about to run (a pipeline stage) */
    signed char shopt_v[64]; /* shopt options that have no flag of their own: -1 the default, 0 off, 1 on */
    int trap_busy;         /* bit per ERR DEBUG RETURN trap that is running (a trap does not fire inside itself) */
    int in_trap;           /* a trap action is running */
    int exit_trap_ran;     /* the EXIT trap has run (once per shell) */
    void *locals;          /* local's saved variables, a stack (sh_exec.c: saved_var) */
    int n_locals, cap_locals;
    int local_mark;        /* the running function's locals are locals[local_mark..n_locals) */
    int umask;             /* the umask builtin's mask (default 022) */
    int optpos;            /* getopts: the next character inside a cluster (-abc), 0 = at an argument */
    long optind_seen;      /* the OPTIND getopts left, to notice a script resetting it */
    long lineno;           /* LINENO: the line of the command running */
    sh_frame *frames;      /* the call stack, innermost last */
    int nframes, capframes;
    const char *main_src;  /* the script file (BASH_SOURCE of the bottom frame); 0: -c, stdin, interactive */
    int main_run;          /* the script file has been started (the driver runs it as `source "$0"`) */
    const char *cur_src;   /* the file whose commands run now: new functions record it */
    unsigned long rseed, srnd; /* RANDOM and SRANDOM generators */
    long last_rand;
    int seeded;
    long secs0;            /* the time SECONDS counts from */
    int special_busy;      /* the store is being brought up to date (no recursion) */
    struct sh_comp *comps; /* complete: the specs (V93) */
    int ncomps;
    int comp_running;      /* a completion's -F function or -C command runs: compopt with no name changes ... */
    unsigned comp_opts;    /* ... these, its -o options */
    char binds[65];        /* bind, .inputrc (V92): pairs of a key and 0x20 + a function (handler/le_fns.h), NUL */
} sh_shell;

/* What the command line asked for (sh_invoke). */
typedef struct sh_invoke_info {
    const char *command;   /* -c text, 0 = none */
    const char *script;    /* the file to run, 0 = none (stdin, or -c) */
    int norc;              /* --norc / --noprofile: skip the startup files */
    int login;             /* -l / --login */
    int exit_now;          /* --version, --help, or an error: end with status */
    int status;
} sh_invoke_info;

/* Parse vsh's command line (bash's: -c -e -u -x -v -f -C -a -n -h -i -l -s -o NAME +o NAME,
 * clusters, --, -, --login --norc --noprofile --posix --version --help) into sh's options,
 * $0 and positionals. tty: standard input is a terminal. Used by vsh.c and vsh_host.c. */
void sh_invoke(sh_shell *sh, int argc, char **argv, int tty, sh_invoke_info *info);

void sh_shell_init(sh_shell *sh);
void sh_shell_free(sh_shell *sh);

/* A subshell's copy of sh: variables (and which are exported), $0 $1.. $?,
 * functions (bodies copied), aliases, the OS table and streams; no jobs.
 * malloc'ed; 0 when memory runs out. share: the caller waits for the
 * subshell's end before sh runs anything again, so the subshell reads sh's
 * variables in place and copies only those it writes (sh_ctx.base); a
 * shell that is itself sharing (or share 0) copies them all. */
sh_shell *sh_shell_clone(const sh_shell *sh, int share);

/* In the subshell's process: run tree with io, close io's owned streams,
 * free child and tree (both malloc'ed); the exit status. */
long sh_run_child(sh_shell *child, sh_parse *tree, const sh_io *io);

#define SH_WORDS_COMMANDS 1   /* builtins, functions, aliases */
#define SH_WORDS_VARIABLES 2  /* variable names */

/* The names the shell knows, NUL-separated, into out (at most max bytes,
 * whole names only). Returns the bytes used. For the console's
 * completion and command colouring. */
long sh_word_list(const sh_shell *sh, int kind, char *out, long max);

/* Programmable completion (V93): the console's Tab sent the marker line (handler/vtcon_packets.h
 * ACTION_VTCON_COMPLETE); text is what followed VTCON_COMPLETE_MARK, "point line". The spec of the command
 * around point (`complete`) runs: COMP_WORDS, COMP_CWORD, COMP_LINE, COMP_POINT are set for its -F function
 * and -C command. The words, NUL-separated, go to out (whole words, at most max bytes); returns their bytes.
 * *flags: SH_COMP_NOSPACE, SH_COMP_DEFAULT (no spec, or none matched with -o default / bashdefault: the
 * console completes as it would without the shell). The values are the packet's. */
#define SH_COMP_NOSPACE 2
#define SH_COMP_DEFAULT 4
long sh_complete(sh_shell *sh, const char *text, char *out, long max, int *flags);

/* W46: the console's environment for the programs (ACTION_VTCON_ENV): the
 * NAME=VALUE entries of list (each NUL-ended, an empty entry or len ends
 * it) exported; an empty VALUE unsets NAME. */
void sh_apply_env(sh_shell *sh, const char *list, long len);

/* The next directory of a Unix $PATH ("/gg/bin:/c:."), as AmigaDOS names
 * it, into dir (at most max bytes): /vol/rest is vol:rest, /vol is vol:,
 * an empty entry or "." the current directory (""), a relative entry
 * stays relative. "/" (the volume list) and entries too long for dir are
 * skipped. *p moves past the entry; 0 when the list is done. The same
 * $PATH is what ixemul programs search (execvp), so both agree. */
int sh_path_next(const char **p, char *dir, long max);

/* A Unix absolute name as AmigaDOS has it: "/vol/rest" is "vol:rest" and
 * "/vol" is "vol:", into out (max bytes); a run of leading slashes counts as
 * one, as ixemul has it ("//vol/rest" is "vol:rest" too). 0 for anything else
 * (slashes alone, a relative name, too long). On AmigaDOS a leading "/" is the
 * parent directory: sh_slash_name says which meaning comes first. */
int sh_unix_root(const char *in, char *out, long max);
/* The one place that decides what "/name/rest" means first (owner decision 2026-12-19). In a script
 * (script: the shell is not SO_INTERACTIVE) it is name:rest when has_volume("name") says there is such a
 * volume, assign or device, as ixemul programs read it: 1, that name in out, and there is no second
 * reading -- a new file is made there too. Otherwise 0 and the Amiga name (sh_amiga_name) in out: the
 * parent's name/rest comes first and the Unix meaning only when nothing is there. has_volume is asked
 * only for a script's name that starts with "/". */
int sh_slash_name(const char *path, int script, int (*has_volume)(const char *name), char *out, int max);
/* The OS layer, for a command file it found and could not load: the argv that runs it in this shell
 * when its #! (or ;!) line names /bin/sh or /bin/bash (ixemul's rule; sh_exec.c), else 0. Malloc'ed;
 * out[1] is malloc'ed too when it is not argv[0] (the interpreter's argument). */
char **sh_script_argv(struct sh_shell *sh, char **argv);
int sh_amiga_script_file(struct sh_shell *sh, char **argv);

/* A signal reached the shell (2 = INT, 15 = TERM): run its trap action. 1 =
 * a trap took it (the action ran, or the signal is ignored with trap '' SIG),
 * 0 = no trap: the caller's own handling follows. INT is polled by the core
 * itself (sh_os.interrupted, QUIT too); the OS layer calls this for TERM. */
int sh_trap_signal(sh_shell *sh, int sig);

/* Run the EXIT trap, once. The caller runs it where the shell ends (end of
 * input, after exit, a subshell's end -- sh_run_child does it for those). */
void sh_exit_trap(sh_shell *sh);

/* Run one input text (a line, or a script). Returns the exit status of
 * its last command; *incomplete is set when the text needs more lines. */
/* An interactive shell entered this command: it joins the history when the shell keeps the list itself (a console
 * that has one, vtcon, has taken the line already) */
void sh_hist_note(sh_shell *sh, const char *text);
/* An interactive shell with a list of its own (no console list) reads HISTFILE at its start and, at its end,
 * adds the lines of this session to it, keeping the last HISTFILESIZE (default 500) lines; with a console
 * list (vtcon) both do nothing, the console loads and appends the file itself. */
/* History expansion of an interactive line (set -H). Returns 0: nothing to expand; 1: *out is the expanded
 * line (malloc'ed; *print_only: it ends in :p, so it is shown and entered but not run); -1: an error was
 * said (event not found, bad word specifier) and the line is dropped. On a console that keeps the list
 * the line being read is its newest entry already, which !! does not mean. */
/* the line just expanded replaces the raw one the console list took on Enter (add_own: a print-only line the
 * shell must enter itself) */
void sh_hist_replace(sh_shell *sh, const char *text, int add_own);
int  sh_hist_expand(sh_shell *sh, const char *line, char **out, int *print_only);
/* PROMPT_COMMAND (a string, or every element of an array) runs before each primary prompt with $? kept; PS0,
 * expanded as a prompt, is what is shown after a command line is read and before it runs (malloc'ed, 0 if
 * PS0 is unset or empty). */
void sh_prompt_command(sh_shell *sh);
/* Before an interactive prompt reads its line from `in`: the terminal back in the shell's own line mode (echo
 * on, cooked: os.echo(in, 1)), whatever mode the last command left it in -- as readline puts its own mode in
 * at every prompt and the 3.2 Shell sets its mode per prompt. A program that ended raw (SetMode(1) without
 * SetMode(0): an error path, a crash) left the prompt with no line editing, CR not ending the line and Ctrl-C
 * typed as data, so the next Copy could not be broken (CTRLC-COPY / CTRLC-RAW, 2026-10-30) */
void sh_prompt_mode(sh_shell *sh, sh_fh in);
/* Before a prompt of an interactive shell: COLUMNS and LINES from the terminal's size (shopt checkwinsize,
 * on by default as in bash 5; V42) */
void sh_check_winsize(sh_shell *sh);
/* An interactive shell's start: the key bindings and `set editing-mode` of $INPUTRC, else $HOME/.inputrc (V92) */
void sh_inputrc(sh_shell *sh);
char *sh_ps0(sh_shell *sh);
/* Before a prompt: HISTSIZE, HISTFILESIZE, HISTCONTROL, the edit mode and bind for the console that keeps the
 * list, and the shell's HISTFILE ("" when unset), each sent when it changed. */
void sh_hist_config(sh_shell *sh);
/* 1: the console keeps the line history (vtcon), 0: the shell keeps its own (any other console) */
int sh_hist_console(sh_shell *sh);
void sh_hist_load(sh_shell *sh);
void sh_hist_save(sh_shell *sh);
long sh_run_text(sh_shell *sh, const char *text, int *incomplete);
/* BASH_ENV: a non-interactive shell sources it before its command or script */
void sh_startup_path(sh_shell *sh);   /* PATH unset or empty after the startup files: VSH_DEFAULT_PATH, exported */
void sh_startup_env(sh_shell *sh);
long sh_run_script(sh_shell *sh);      /* the script named on the command line: 127 when it is not there */
void sh_startup_login(sh_shell *sh);   /* a login shell: login_shell on, then ENV:vsh/profile and $HOME/.vsh_profile */

/* The prompt text for PS1/PS2 value ps: bash escapes (\w \W \u \h \$ \e \n,
 * \[ \] ignored) and zsh escapes (%~ %/ %c %n %m %# %? %F{c} %f %K{c} %k
 * %B %b %U %u %S %s %%), then parameter, command and arithmetic expansion.
 * $HOME in the directory shows as ~. malloc'ed. */
char *sh_prompt(sh_shell *sh, const char *ps);

/* The prompt when PS1 is unset: the full Amiga path of the current
 * directory (SYS:Work, not ~/Work: HOME is SYS: when nothing names it, and
 * a lone ~ hid the volume) and %, in cyan. */
#define SH_PS1_DEFAULT "%F{cyan}%/%f %# "

/* Report background jobs that have ended ("[1] Done  cmd") on the
 * shell's error stream and forget them; the shell calls it before each
 * prompt. */
void sh_notify(sh_shell *sh);

/* Run a parsed tree with io. */
long sh_exec(sh_shell *sh, const struct sh_node *n, const sh_io *io);

#endif
