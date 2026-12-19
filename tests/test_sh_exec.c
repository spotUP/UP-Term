/* vsh's executor against a fake OS: in-memory files and pipes, and a
 * few fake commands (cat, upper, wc, fail, ls). */
#include <stdio.h>
#include <stdlib.h>
#include "harness.h"
#include "../shell/sh_exec.h"

#define NF 64
typedef struct fbuf {
    char name[64];
    char data[4096];
    int len, rpos, used, is_pipe;
    int closes;             /* times the shell closed this handle */
} fbuf;

static fbuf fs[NF];
static char cwd[64];
typedef struct pending {
    char argv[8][64];
    int argc;
    sh_io io;
    int used;
    sh_shell *child;        /* a subshell: runs tree with sh_run_child */
    sh_parse *tree;
    int ran;
    long status;
    int stopped;            /* "stopper", suspended until f_cont */
} pending;
static pending jobs[16];
static int last_owned[16];   /* io.owned each background start was given, in order */
static int last_wait[16];    /* and the wait it was started with (SH_SPAWN_BG or SH_SPAWN_STAGE) */
static int last_spawn_wait = -1; /* the wait of the last os.spawn */
static int n_started;

static fbuf *slot(sh_fh fh)
{
    return fh > 0 && fh <= NF ? &fs[fh - 1] : 0;
}

static sh_fh f_open(void *os, const char *path, int mode)
{
    int i, free_i = -1;
    (void)os;
    for (i = 0; i < NF; i++) {
        if (fs[i].used && !fs[i].is_pipe && !strcmp(fs[i].name, path))
            break;
        if (!fs[i].used && free_i < 0)
            free_i = i;
    }
    if (i == NF) {
        if (mode == SH_OPEN_READ || free_i < 0)
            return SH_NOFH;
        i = free_i;
        memset(&fs[i], 0, sizeof(fs[i]));
        strcpy(fs[i].name, path);
        fs[i].used = 1;
    }
    if (mode == SH_OPEN_WRITE)
        fs[i].len = 0;
    fs[i].rpos = 0;
    return i + 1;
}

static void f_close(void *os, sh_fh fh)
{
    (void)os;
    if (slot(fh))
        slot(fh)->closes++; /* files persist; pipes are read to the end */
}

static int f_pipe(void *os, sh_fh *rd, sh_fh *wr)
{
    int i;
    (void)os;
    for (i = 0; i < NF; i++)
        if (!fs[i].used) {
            memset(&fs[i], 0, sizeof(fs[i]));
            fs[i].used = 1;
            fs[i].is_pipe = 1;
            *rd = *wr = i + 1;
            return 0;
        }
    return -1;
}

static long f_write(void *os, sh_fh fh, const char *b, long n)
{
    fbuf *f = slot(fh);
    (void)os;
    if (!f || f->len + n >= (long)sizeof(f->data))
        return -1;
    memcpy(f->data + f->len, b, n);
    f->len += (int)n;
    f->data[f->len] = 0;
    return n;
}

static void run_pending(pending *p);

/* the fake OS layer's secondary result (AmigaDOS IoErr) and its Fault text, for why */
static long fake_ioerr;
static int fault_calls;

static long f_ioerr(void *os)
{
    long e = fake_ioerr;
    (void)os;
    fake_ioerr = 0;
    return e;
}

static int f_fault(void *os, long code, char *buf, long max)
{
    (void)os;
    fault_calls++;
    if (code != 205)
        return 0;
    strncpy(buf, "object not found", (size_t)max);
    return 1;
}

/* An empty pipe with a job still to write it: run that job first, as a
 * reader blocks until its writer has written (the fake runs jobs whole). */
static void feed(sh_fh fh)
{
    int i;
    fbuf *f = slot(fh);
    if (!f || !f->is_pipe || f->rpos < f->len)
        return;
    for (i = 0; i < 16; i++)
        if (jobs[i].used && !jobs[i].ran && jobs[i].io.out == fh)
            run_pending(&jobs[i]);
}

static long f_read(void *os, sh_fh fh, char *buf, long max)
{
    fbuf *f = slot(fh);
    long n;
    (void)os;
    feed(fh);
    if (!f || f->rpos >= f->len)
        return 0;
    n = f->len - f->rpos < max ? f->len - f->rpos : max;
    memcpy(buf, f->data + f->rpos, n);
    f->rpos += (int)n;
    return n;
}

static long f_read_line(void *os, sh_fh fh, char *buf, long max)
{
    fbuf *f = slot(fh);
    long n = 0;
    (void)os;
    feed(fh);
    if (!f || f->rpos >= f->len)
        return -1;
    while (f->rpos < f->len && n < max - 1) {
        char ch = f->data[f->rpos++];
        buf[n++] = ch;
        if (ch == '\n')
            break;
    }
    buf[n] = 0;
    return n;
}

static int is_vshrc_cmd(const char *n)
{
    /* what the vshrc reaches: the coreutils commands, Type, and
     * Dir/List, which no ls may turn into again */
    static const char *const names[] = { "Dir", "List", "Type", "cp", "mv", "rm", "mkdir",
                                         "touch", "hl", "mdv", "less", 0 };
    int i;
    for (i = 0; names[i]; i++)
        if (!strcmp(n, names[i]))
            return 1;
    return 0;
}

/* The fake commands, run when they are waited for. */
static sh_shell sh; /* defined below; the fake remote logins read its TERM */

static long run_now(char argv[][64], int argc, const sh_io *io)
{
    char line[256];
    long n;
    if (!strcmp(argv[0], "bebbossh") || !strcmp(argv[0], "telnet") || !strcmp(argv[0], "uptelnet") ||
        !strcmp(argv[0], "rlogin")) {
        /* a remote login: <name><TERM it was given><args...> */
        const char *term = sh_get(&sh.ctx, "TERM");
        int i;
        f_write(0, io->out, "<", 1);
        f_write(0, io->out, argv[0], (long)strlen(argv[0]));
        f_write(0, io->out, "><TERM=", 7);
        f_write(0, io->out, term ? term : "", term ? (long)strlen(term) : 0);
        f_write(0, io->out, ">", 1);
        for (i = 1; i < argc; i++) {
            f_write(0, io->out, "<", 1);
            f_write(0, io->out, argv[i], (long)strlen(argv[i]));
            f_write(0, io->out, ">", 1);
        }
        f_write(0, io->out, "\n", 1);
        return 0;
    }
    if (!strcmp(argv[0], "cat")) {
        while ((n = f_read_line(0, io->in, line, sizeof(line))) >= 0)
            f_write(0, io->out, line, n);
        return 0;
    }
    if (!strcmp(argv[0], "upper")) {
        while ((n = f_read_line(0, io->in, line, sizeof(line))) >= 0) {
            long k;
            for (k = 0; k < n; k++)
                if (line[k] >= 'a' && line[k] <= 'z')
                    line[k] -= 32;
            f_write(0, io->out, line, n);
        }
        return 0;
    }
    if (!strcmp(argv[0], "wc")) {
        int lines = 0;
        char out[16];
        while (f_read_line(0, io->in, line, sizeof(line)) >= 0)
            lines++;
        out[0] = (char)('0' + lines);
        out[1] = '\n';
        f_write(0, io->out, out, 2);
        return 0;
    }
    if (!strcmp(argv[0], "fail")) {
        fake_ioerr = 205; /* object not found: the secondary result a failing command leaves */
        return argc > 1 ? atol(argv[1]) : 5;
    }
    if (!strcmp(argv[0], "ls")) {
        /* Bare ls is the fake listing the pipeline tests count. Given
         * arguments it echoes them instead, so a test can see what vshrc's
         * alias ls expanded to -- that is how the real C:ls is checked to
         * be reached rather than a Dir/List function. */
        if (argc > 1) {
            int i;
            for (i = 1; i < argc; i++) {
                f_write(0, io->out, "<", 1);
                f_write(0, io->out, argv[i], (long)strlen(argv[i]));
                f_write(0, io->out, ">", 1);
            }
            f_write(0, io->out, "\n", 1);
            return 0;
        }
        f_write(0, io->out, "a.c\nb.c\n", 8);
        return 0;
    }
    if (!strcmp(argv[0], "stopper")) {  /* suspended by ^Z when it may be; then goes on */
        f_write(0, io->out, "resumed\n", 8);
        return 0;
    }
    if (is_vshrc_cmd(argv[0])) {  /* the commands the vshrc reaches: <Name><arg>... */
        int i;
        for (i = 0; i < argc; i++) {
            f_write(0, io->out, "<", 1);
            f_write(0, io->out, argv[i], (long)strlen(argv[i]));
            f_write(0, io->out, ">", 1);
        }
        f_write(0, io->out, "\n", 1);
        return 0;
    }
    if (!strcmp(argv[0], "args")) {  /* prints its arguments, one per line in <> */
        int i;
        for (i = 1; i < argc; i++) {
            f_write(0, io->out, "<", 1);
            f_write(0, io->out, argv[i], (long)strlen(argv[i]));
            f_write(0, io->out, ">", 1);
        }
        f_write(0, io->out, "\n", 1);
        return 0;
    }
    return -1;
}

static sh_shell sh;

/* "stopper" in the foreground where the shell allows a suspend: ^Z at
 * once, it stays as job id for f_cont/f_wait */
static long f_stop(pending *p)
{
    int i;
    for (i = 0; i < 16; i++)
        if (!jobs[i].used) {
            jobs[i] = *p;
            jobs[i].used = 1;
            jobs[i].stopped = 1;
            sh.os.stopped = i + 1;
            return SH_STOPPED;
        }
    return -1;
}

static long fake_stack = 4096;
static long f_stack(void *os, long bytes)
{
    (void)os;
    if (bytes > 0)
        fake_stack = bytes;
    return fake_stack;
}

/* the fake's terminal: the shell's own output stream */
static sh_fh OUT;
static int f_isatty(void *os, sh_fh fh)
{
    (void)os;
    return fh == OUT;
}

static int f_cont(void *os, long job)
{
    (void)os;
    if (!jobs[job - 1].used || !jobs[job - 1].stopped)
        return -1;
    jobs[job - 1].stopped = 0;
    return 0;
}

static long f_run(void *os, char **argv, const char *quoted, const sh_io *io, int wait)
{
    pending p;
    int i;
    (void)os;
    (void)quoted;
    memset(&p, 0, sizeof(p));
    for (i = 0; argv[i] && i < 8; i++)
        strcpy(p.argv[i], argv[i]);
    p.argc = i;
    p.io = *io;
    if (wait == SH_SPAWN_FG && !strcmp(argv[0], "stopper") && sh.os.suspendable)
        return f_stop(&p);
    if (wait == SH_SPAWN_FG)
        return run_now(p.argv, p.argc, &p.io);
    if (strcmp(argv[0], "cat") && strcmp(argv[0], "upper") && strcmp(argv[0], "wc") &&
        strcmp(argv[0], "fail") && strcmp(argv[0], "ls") && strcmp(argv[0], "args") &&
        strcmp(argv[0], "stopper") && !is_vshrc_cmd(argv[0]))
        return -1; /* as the real layer: not found, nothing started */
    if (n_started < 16) {
        last_wait[n_started] = wait;
        last_owned[n_started++] = io->owned;
    }
    for (i = 0; i < 16; i++)
        if (!jobs[i].used) {
            jobs[i] = p;
            jobs[i].used = 1;
            return i + 1;
        }
    return -1;
}

/* A subshell "process": the fake's directory is one global, so the
 * child's own directory is put back when it ends. */
static long run_child(sh_shell *child, sh_parse *tree, const sh_io *io)
{
    char saved[64];
    long st;
    strcpy(saved, cwd);
    st = sh_run_child(child, tree, io);
    strcpy(cwd, saved);
    return st;
}

static void run_pending(pending *p)
{
    if (p->ran)
        return;
    p->ran = 1;
    p->status = p->child ? run_child(p->child, p->tree, &p->io)
                         : run_now(p->argv, p->argc, &p->io);
}

static long f_wait(void *os, long job)
{
    pending *p = &jobs[job - 1];
    (void)os;
    if (p->stopped)
        return SH_STOPPED; /* waited for while stopped: still stopped */
    run_pending(p);
    p->used = 0;
    return p->status;
}

static int n_spawned;

static long f_spawn(void *os, sh_shell *child, sh_parse *tree, const sh_io *io, int wait)
{
    int i;
    (void)os;
    n_spawned++;
    last_spawn_wait = wait;
    child->ctx.pid = 1000 + n_spawned;
    if (wait == SH_SPAWN_FG)
        return run_child(child, tree, io);
    for (i = 0; i < 16; i++)
        if (!jobs[i].used) {
            memset(&jobs[i], 0, sizeof(jobs[i]));
            jobs[i].used = 1;
            jobs[i].child = child;
            jobs[i].tree = tree;
            jobs[i].io = *io;
            return i + 1;
        }
    return -1;
}

static int f_done(void *os, long job)
{
    (void)os;
    if (jobs[job - 1].stopped)
        return 0;
    return jobs[job - 1].used; /* the fake runs a job when it is waited for */
}

static int f_chdir(void *os, const char *path)
{
    (void)os;
    if (!strcmp(path, "nowhere"))
        return -1;
    strcpy(cwd, path);
    return 0;
}

static char *f_cwd(void *os)
{
    char *r = (char *)malloc(64);
    (void)os;
    strcpy(r, cwd);
    return r;
}

static int f_stat(void *os, const char *path, sh_stat *st, int nofollow)
{
    int i;
    (void)os;
    (void)nofollow;
    memset(st, 0, sizeof(*st));
    st->mode = 0644;
    st->access = 6;
    if (!strcmp(path, "SYS:") || !strcmp(path, "tmpdir") || !strcmp(path, "ram:") || !strcmp(path, "cd")) {
        st->type = SH_ST_DIR;
        return 0;
    }
    for (i = 0; i < NF; i++)
        if (fs[i].used && !fs[i].is_pipe && !strcmp(fs[i].name, path)) {
            st->type = SH_ST_FILE;
            st->size = 1;
            st->ino = i + 1;
            if (!strcmp(path, "RAM:s7") || !strncmp(path, "RAM:abs", 7))
                st->access = 7; /* the S bit: an AmigaDOS script, runnable as it is */
            /* test -N: the times of four files, set by the name */
            if (!strcmp(path, "nmod")) {        /* modified after the read */
                st->mtime = 100; st->atime = 50;
            } else if (!strcmp(path, "nread")) { /* read after the modification */
                st->mtime = 50; st->atime = 100;
            } else if (!strcmp(path, "nsame")) { /* the same second, the modification a nanosecond later */
                st->mtime = st->atime = 100; st->mtime_ns = 2; st->atime_ns = 1;
            } else if (!strcmp(path, "nequal")) { /* the same instant */
                st->mtime = st->atime = 100; st->mtime_ns = st->atime_ns = 7;
            }
            return 0;
        }
    return -1;
}

static void sprintf_num(char *out, int v)
{
    char t[16];
    int n = 0, k = 0;
    do
        t[n++] = (char)('0' + v % 10);
    while ((v /= 10) > 0);
    while (n)
        out[k++] = t[--n];
    out[k] = 0;
}

static sh_fh ERR, IN;

static void fresh(void)
{
    sh_shell_free(&sh);
    memset(fs, 0, sizeof(fs));
    memset(jobs, 0, sizeof(jobs));
    memset(last_owned, 0, sizeof(last_owned));
    memset(last_wait, 0, sizeof(last_wait));
    last_spawn_wait = -1;
    n_started = 0;
    strcpy(cwd, "RAM:");
    sh_shell_init(&sh);
    sh.os.open = f_open;
    sh.os.close = f_close;
    sh.os.pipe = f_pipe;
    sh.os.run = f_run;
    sh.os.wait = f_wait;
    sh.os.ioerr = f_ioerr;
    sh.os.fault = f_fault;
    fake_ioerr = 0;
    fault_calls = 0;
    sh.os.done = f_done;
    sh.os.cont = f_cont;
    sh.os.isatty = f_isatty;
    sh.os.stack = f_stack;
    fake_stack = 4096;
    sh.os.suspendable = 0;
    sh.os.spawn = f_spawn;
    sh.os.read = f_read;
    n_spawned = 0;
    sh.os.write = f_write;
    sh.os.read_line = f_read_line;
    sh.os.chdir = f_chdir;
    sh.os.cwd = f_cwd;
    sh.os.stat = f_stat;
    OUT = f_open(0, "<out>", SH_OPEN_WRITE);
    ERR = f_open(0, "<err>", SH_OPEN_WRITE);
    IN = f_open(0, "<in>", SH_OPEN_WRITE);
    sh.io.in = IN;
    sh.io.out = OUT;
    sh.io.err = ERR;
    sh.io.owned = 0;
}

/* Run text in a fresh shell; the stdout text. */
static const char *run(const char *text)
{
    int inc = 0;
    fresh();
    sh_run_text(&sh, text, &inc);
    return slot(OUT)->data;
}

/* kill with the OS layer's signal sender missing (vsh without ixkill) names that, not "No such
 * process"; a target that is gone still says No such process. */
static int f_signal_nosender(void *os, long target, int sig, int is_job)
{
    (void)os;
    (void)sig;
    (void)is_job;
    if (target == 4242) {
        sh.os.signal_why = "ixkill not found: looked here";
        return SH_SIG_NOSENDER;
    }
    return -1;
}

static void kill_names_a_missing_signal_sender(void)
{
    fresh();
    sh.os.signal = f_signal_nosender;
    {
        int inc = 0;
        sh_run_text(&sh, "kill -9 4242; echo st=$?; kill -9 77", &inc);
    }
    CHECK_STR(slot(OUT)->data, "st=1\n");
    CHECK_STR(slot(ERR)->data, "vsh: kill: ixkill not found: looked here\nvsh: 77: No such process\n");
}

/* $! is the background process's pid as the process sees it (the OS layer's job_pid: ixemul's getpid, the
 * Task address on the Amiga), not the shell's job id; wait and kill take that pid and reach the job. */
static int sig_hits, sig_target, sig_job;
static long f_job_pid(void *os, long job)
{
    (void)os;
    return 5000 + job * 16;
}
static int f_signal_record(void *os, long target, int sig, int is_job)
{
    (void)os;
    (void)sig;
    sig_hits++;
    sig_target = (int)target;
    sig_job = is_job;
    return 0;
}

static void bang_is_the_process_pid(void)
{
    fresh();
    sh.os.job_pid = f_job_pid;
    sh.os.signal = f_signal_record;
    sig_hits = 0;
    {
        int inc = 0;
        sh_run_text(&sh, "cat & echo $!; kill $!; wait $!; echo st=$?", &inc);
    }
    CHECK_STR(slot(OUT)->data, "5016\nst=0\n"); /* job id 1 -> pid 5016 */
    CHECK_INT(sig_hits, 1);                      /* the kill went through os.signal ... */
    CHECK_INT(sig_target, 1);                    /* ... as the job (id 1), not the pid */
    CHECK_INT(sig_job, 1);
    CHECK_STR(slot(ERR)->data, "");
}

/* A bare directory word is a cd (AmigaDOS implicit cd, zsh AUTO_CD); a program or builtin of that name wins */
static void autocd(void)
{
    run("tmpdir; echo $PWD");
    CHECK_STR(slot(OUT)->data, "tmpdir\n");
    CHECK_STR(slot(ERR)->data, "");
    run("ram:; echo $PWD $OLDPWD");
    CHECK_STR(slot(OUT)->data, "ram: RAM:\n");
    run("tmpdir extra");
    CHECK_STR(slot(ERR)->data, "vsh: tmpdir: not found\n");
    CHECK_INT(sh.ctx.status, 127);
    run("nosuchdir:");
    CHECK_STR(slot(ERR)->data, "vsh: nosuchdir:: not found\n");
    CHECK_INT(sh.ctx.status, 127);
    run("cd; echo $PWD"); /* the builtin, not the directory named cd */
    CHECK_STR(slot(OUT)->data, "SYS:\n");
}

static void basics(void)
{
    CHECK_STR(run("echo hello world"), "hello world\n");
    CHECK_STR(run("A=x; echo $A ${A}y"), "x xy\n");
    CHECK_STR(run("echo -n a; echo b"), "ab\n");
    CHECK_STR(run("true && echo yes || echo no"), "yes\n");
    CHECK_STR(run("false && echo yes || echo no"), "no\n");
    CHECK_STR(run("fail 7; echo $?"), "7\n");
    CHECK_STR(run("! fail; echo $?"), "0\n");
    run("nosuch arg");
    CHECK_STR(slot(ERR)->data, "vsh: nosuch: not found\n");
    CHECK_INT(sh.ctx.status, 127);
    /* a kit command that is not on PATH says which drawer it lives in */
    run("ssh host");
    CHECK_STR(slot(ERR)->data, "vsh: ssh: not found (it lives in UP-Term:bin: put that drawer on PATH, or run the UP-Term Install)\n");
    CHECK_INT(sh.ctx.status, 127);
    run("nosuch arg");
    CHECK_STR(slot(ERR)->data, "vsh: nosuch: not found\n");
    CHECK_STR(run("args \"a b\" c* 'd e'"), "<a b><c*><d e>\n");
}

/* A subshell's shell is malloc memory (sh_shell_clone): sh_shell_init leaves no field as it
 * found it. nclosed and wfail were left, and on the rig `echo hello | wc -c` hung in the
 * subshell's echo (put walked a garbage count of closed streams). */
/* V86: a login shell reads ENV:vsh/profile then $HOME/.vsh_profile and logout leaves it; a posix shell
 * reads $ENV when it is interactive and BASH_ENV never */
static void a_login_shell_reads_its_profiles_and_a_posix_shell_reads_ENV(void)
{
    run("echo 'echo sys' > ENV:vsh/profile; echo 'echo user' > RAM:h/.vsh_profile; HOME=RAM:h");
    sh_startup_login(&sh);
    CHECK_STR(slot(OUT)->data, "sys\nuser\n");
    run("logout; echo not_reached");
    CHECK_STR(slot(OUT)->data, "not_reached\n");
    run("echo 'echo sys' > ENV:vsh/profile; HOME=RAM:h");
    sh_startup_login(&sh);
    sh_run_text(&sh, "logout; echo not_reached", 0);
    CHECK_STR(slot(OUT)->data, "sys\n");
    run("echo 'echo envfile' > RAM:envf; echo 'echo benv' > RAM:benv; ENV=RAM:envf; BASH_ENV=RAM:benv");
    sh.opts |= SO_POSIX;
    sh_startup_env(&sh);
    CHECK_STR(slot(OUT)->data, "");
    sh.opts |= SO_INTERACTIVE;
    sh_startup_env(&sh);
    CHECK_STR(slot(OUT)->data, "envfile\n");
}

/* W8a: with no PATH after the startup files (KS 3.2 install: no ENV:vsh/vshrc yet) the shell gets the default,
 * exported; a PATH from the parent or a vshrc stays */
static void a_shell_with_no_PATH_after_startup_gets_the_default_and_a_set_PATH_stays(void)
{
    fresh();
    sh_run_text(&sh, "unset PATH", 0);
    sh_startup_path(&sh);
    sh_run_text(&sh, "echo [$PATH]", 0);
    CHECK_STR(slot(OUT)->data, "[/UP-Term/bin:/UP-Term/Python3/bin:/SYS/Python3/bin:/UP-Term/nvim/bin:/gg/bin:/c]\n");
    sh_run_text(&sh, "PATH=", 0);
    sh_startup_path(&sh);
    sh_run_text(&sh, "echo [$PATH]", 0);
    CHECK_STR(slot(OUT)->data, "[/UP-Term/bin:/UP-Term/Python3/bin:/SYS/Python3/bin:/UP-Term/nvim/bin:/gg/bin:/c]\n[/UP-Term/bin:/UP-Term/Python3/bin:/SYS/Python3/bin:/UP-Term/nvim/bin:/gg/bin:/c]\n");
    sh_run_text(&sh, "PATH=/mine", 0);
    sh_startup_path(&sh);
    sh_run_text(&sh, "echo $PATH", 0);
    CHECK_STR(slot(OUT)->data, "[/UP-Term/bin:/UP-Term/Python3/bin:/SYS/Python3/bin:/UP-Term/nvim/bin:/gg/bin:/c]\n[/UP-Term/bin:/UP-Term/Python3/bin:/SYS/Python3/bin:/UP-Term/nvim/bin:/gg/bin:/c]\n/mine\n");
}

/* V88: a console that keeps the line list (vtcon) is asked through os.hist and the shell holds nothing;
 * this one is a plain array standing in for the handler's */
static char native_cfg[80];
static char native_file[80];
static int native_file_sent;
static char native_list[8][40];
static int native_n, native_asked;

/* the system's variables (ENV:) a console-less host stands in for: one name and its value */
static char sysenv_name[40], sysenv_val[80];
static int sysenv_asked;

static int f_getenv(void *os, const char *name, char *buf, long max)
{
    (void)os;
    sysenv_asked++;
    if (strcmp(name, sysenv_name) || strlen(sysenv_val) >= (size_t)max)
        return 0;
    strcpy(buf, sysenv_val);
    return 1;
}

static long f_hist(void *os, int op, long arg, char *buf, long max)
{
    (void)os;
    native_asked++;
    switch (op) {
    case SH_HIST_COUNT:
        return native_n;
    case SH_HIST_GET:
        if (arg < 0 || arg >= native_n || strlen(native_list[arg]) >= (size_t)max)
            return -1;
        strcpy(buf, native_list[arg]);
        return (long)strlen(buf);
    case SH_HIST_ADD:
        strcpy(native_list[native_n++], buf);
        return 1;
    case SH_HIST_DEL:
        if (arg < 0 || arg >= native_n)
            return 0;
        memmove(native_list[arg], native_list[arg + 1], (size_t)(native_n - arg - 1) * 40);
        native_n--;
        return 1;
    case SH_HIST_CLEAR:
        native_n = 0;
        return 1;
    case SH_HIST_CONFIG:
        strcpy(native_cfg, buf);
        return 1;
    case SH_HIST_FILE:
        strcpy(native_file, buf);
        native_file_sent++;
        return 1;
    }
    return -1;
}

static const char *file_data(const char *name)
{
    int i;
    for (i = 0; i < NF; i++)
        if (fs[i].used && !fs[i].is_pipe && !strcmp(fs[i].name, name))
            return fs[i].data;
    return "(no file)";
}

/* $name sees the system's variables (ENV:) the shell never assigned, as the AmigaDOS Shell does: one set before the
 * shell started, one a command set during the run (read again at each lookup), and a variable the shell assigns is its
 * own from then on. Without the os hook nothing changes. This is the path `echo "$pre1"` takes in a vsh script. */
static void dollar_name_reads_the_system_variables(void)
{
    int inc = 0;
    run("echo \"[$pre1]\"");                    /* no hook (run starts a fresh shell): unchanged */
    CHECK_STR(slot(OUT)->data, "[]\n");
    CHECK_INT(sysenv_asked, 0);
    /* one shell from here on: its output accumulates in OUT */
    strcpy(sysenv_name, "pre1");
    strcpy(sysenv_val, "fromshell");
    sh.os.getenv = f_getenv;
    sh_run_text(&sh, "echo \"[$pre1][$nosuch]\"", &inc);
    CHECK_STR(slot(OUT)->data, "[]\n[fromshell][]\n");
    CHECK(sysenv_asked > 0);                    /* the hook ran */
    strcpy(sysenv_val, "changed");              /* a SetEnv by a command during the run */
    sh_run_text(&sh, "echo \"[$pre1]\"", &inc);
    CHECK_STR(slot(OUT)->data, "[]\n[fromshell][]\n[changed]\n");
    sh_run_text(&sh, "pre1=local; echo \"[$pre1]\"", &inc); /* the shell's own assignment wins from then on */
    strcpy(sysenv_val, "again");
    sh_run_text(&sh, "echo \"[$pre1]\"", &inc);
    CHECK_STR(slot(OUT)->data, "[]\n[fromshell][]\n[changed]\n[local]\n[local]\n");
    sh_run_text(&sh, "x=mine", &inc);           /* a plain shell variable is never asked of the system */
    sysenv_asked = 0;
    sh_run_text(&sh, "echo \"[$x]\"", &inc);
    CHECK_INT(sysenv_asked, 0);
    sh.os.getenv = 0;
}

/* unset NAME of a system variable (ENV:) hides it from $name for the rest of the shell and its subshells, as bash's
 * unset does; a name never expanded before is hidden too, and the shell's own assignment still works afterwards */
static void unset_hides_the_system_variable(void)
{
    int inc = 0;
    run("");                                    /* a fresh shell, output from here on in OUT */
    strcpy(sysenv_name, "pre1");
    strcpy(sysenv_val, "fromshell");
    sh.os.getenv = f_getenv;
    sh_run_text(&sh, "echo \"[$pre1]\"; unset pre1; echo \"[$pre1]\"", &inc);
    CHECK_STR(slot(OUT)->data, "[fromshell]\n[]\n");
    strcpy(sysenv_val, "changed");              /* a later SetEnv by a command stays hidden too */
    sysenv_asked = 0;
    sh_run_text(&sh, "echo \"[$pre1]\"; (echo \"[$pre1]\")", &inc);
    CHECK_STR(slot(OUT)->data, "[fromshell]\n[]\n[]\n[]\n");
    CHECK_INT(sysenv_asked, 0);                 /* the hidden name is not even asked of the system */
    strcpy(sysenv_name, "pre2");                /* unset before the first $pre2 */
    sh_run_text(&sh, "unset pre2; echo \"[$pre2]\"; pre2=mine; echo \"[$pre2]\"", &inc);
    CHECK_STR(slot(OUT)->data, "[fromshell]\n[]\n[]\n[]\n[]\n[mine]\n");
    sh.os.getenv = 0;
}

static void history_has_one_owner_the_console_list_or_the_shell(void)
{
    /* the shell's own list: interactive notes, HISTCONTROL, HISTFILE loaded at start and kept at the end */
    run("echo old1 > RAM:hf; echo old2 >> RAM:hf; HISTFILE=RAM:hf; HISTCONTROL=ignoreboth");
    sh.opts |= SO_INTERACTIVE;
    sh_hist_load(&sh);
    sh_hist_note(&sh, "ls\n");
    sh_hist_note(&sh, "ls\n");        /* ignoredups */
    sh_hist_note(&sh, " secret\n");   /* ignorespace */
    sh_hist_note(&sh, "pwd");
    sh_run_text(&sh, "history", 0);
    CHECK_STR(slot(OUT)->data, "    1  old1\n    2  old2\n    3  ls\n    4  pwd\n");
    sh_hist_save(&sh);
    CHECK_STR(file_data("RAM:hf"), "old1\nold2\nls\npwd\n");
    sh_run_text(&sh, "history -d 2; history 2", 0);
    CHECK_STR(slot(OUT)->data, "    1  old1\n    2  old2\n    3  ls\n    4  pwd\n    2  ls\n    3  pwd\n");
    /* not interactive: a script's lines are not history */
    fresh();
    sh_hist_note(&sh, "x");
    sh_run_text(&sh, "history", 0);
    CHECK_STR(slot(OUT)->data, "");

    /* the console's list: the shell asks, adds nothing of its own, writes no file at the end */
    fresh();
    sh.os.hist = f_hist;
    native_n = 0;
    strcpy(native_list[native_n++], "from console 1");
    strcpy(native_list[native_n++], "from console 2");
    sh.opts |= SO_INTERACTIVE;
    sh_run_text(&sh, "HISTFILE=RAM:nf; history", 0);
    CHECK_STR(slot(OUT)->data, "    1  from console 1\n    2  from console 2\n");
    sh_hist_note(&sh, "typed");        /* the console took the line already */
    CHECK_INT(native_n, 2);
    CHECK_INT(sh.hist.n, 0);
    sh_run_text(&sh, "history -s added; history -d 1; history -w", 0);
    CHECK_INT(native_n, 2);
    CHECK_STR(native_list[0], "from console 2");
    CHECK_STR(native_list[1], "added");
    CHECK_STR(file_data("RAM:nf"), "from console 2\nadded\n");
    sh_hist_save(&sh);
    CHECK_INT(sh.hist.n, 0);
    sh_run_text(&sh, "history -c; history", 0);
    CHECK_INT(native_n, 0);
    /* the console took the typed line already (it is the newest entry): !! means the one before it, and the
     * expanded line takes its place; HISTIGNORE is the shell's; HISTSIZE and HISTCONTROL are sent once */
    fresh();
    sh.os.hist = f_hist;
    native_n = 0;
    strcpy(native_list[native_n++], "echo one two");
    strcpy(native_list[native_n++], "echo !!");
    sh.opts |= SO_INTERACTIVE | SO_HISTEXP;
    {
        char *ex;
        int po;
        CHECK_INT(sh_hist_expand(&sh, "echo !!\n", &ex, &po), 1);
        CHECK_STR(ex, "echo echo one two\n");
        free(ex);
        sh_hist_replace(&sh, "echo echo one two\n", 0);
        CHECK_INT(native_n, 2);
        CHECK_STR(native_list[1], "echo echo one two");
        CHECK_INT(sh_hist_expand(&sh, "echo nothing\n", &ex, &po), 0);
    }
    sh_run_text(&sh, "HISTIGNORE='ls*'; HISTSIZE=300; HISTFILESIZE=700; HISTCONTROL=ignoreboth", 0);
    strcpy(native_list[native_n++], "ls -l");
    sh_hist_note(&sh, "ls -l");
    CHECK_INT(native_n, 2);
    sh_hist_config(&sh);
    CHECK_STR(native_cfg, "300\n700\nignoreboth\nemacs\n");
    /* V91: set -o vi tells the console its line editor; set -o emacs takes it back (the two exclude each other) */
    sh_run_text(&sh, "set -o vi", 0);
    sh_hist_config(&sh);
    CHECK_STR(native_cfg, "300\n700\nignoreboth\nvi\n");
    sh_run_text(&sh, "set -o emacs", 0);
    sh_hist_config(&sh);
    CHECK_STR(native_cfg, "300\n700\nignoreboth\nemacs\n");
    sh_run_text(&sh, "set -o vi; set +o vi", 0);
    sh_hist_config(&sh);
    CHECK_STR(native_cfg, "300\n700\nignoreboth\nemacs\n");
    native_cfg[0] = 0;
    sh_hist_config(&sh);                /* unchanged: not sent again */
    CHECK_STR(native_cfg, "");
    /* a console that does not know the packet (COUNT below 0): the shell's own list, asked once */
    fresh();
    sh.os.hist = 0;
    sh.opts |= SO_INTERACTIVE;
    sh_hist_note(&sh, "mine");
    sh_run_text(&sh, "history", 0);
    CHECK_STR(slot(OUT)->data, "    1  mine\n");
}

/* A rig test's (or a user's) HISTFILE reaches the console that keeps the list, so its lines go to that file and
 * not into the console's default history; unset, the console is told to use its own; each change once */
static void histfile_is_told_to_the_console_that_keeps_the_list(void)
{
    fresh();
    sh.os.hist = f_hist;
    native_n = 0;
    native_file_sent = 0;
    strcpy(native_file, "(not sent)");
    sh.opts |= SO_INTERACTIVE;
    sh_hist_config(&sh);
    CHECK_STR(native_file, "");
    CHECK_INT(native_file_sent, 1);
    sh_run_text(&sh, "HISTFILE=RAM:rig.history", 0);
    sh_hist_config(&sh);
    CHECK_STR(native_file, "RAM:rig.history");
    CHECK_INT(native_file_sent, 2);
    sh_hist_config(&sh);                /* unchanged: not sent again */
    CHECK_INT(native_file_sent, 2);
    sh_run_text(&sh, "unset HISTFILE", 0);
    sh_hist_config(&sh);
    CHECK_STR(native_file, "");
    CHECK_INT(native_file_sent, 3);
    CHECK_INT(sh_hist_console(&sh), 1);
    /* a console without the list: the shell keeps it and tells nobody */
    fresh();
    sh.os.hist = 0;
    sh.opts |= SO_INTERACTIVE;
    native_file_sent = 0;
    sh_run_text(&sh, "HISTFILE=RAM:own", 0);
    sh_hist_config(&sh);
    CHECK_INT(native_file_sent, 0);
    CHECK_INT(sh_hist_console(&sh), 0);
}

/* V93: the console's Tab on a command with a `complete` spec (the marker line's "point line") runs the spec with
 * COMP_WORDS, COMP_CWORD, COMP_LINE, COMP_POINT set for the function, and answers with its words, sorted */
static void tab_on_a_command_with_a_spec_answers_with_its_words(void)
{
    char out[256];
    int fl;
    run("_f() { echo \"$COMP_CWORD|$COMP_LINE|$COMP_POINT|${COMP_WORDS[*]}|$1|$2|$3\"; COMPREPLY=(two three twelve);"
        " compopt -o nospace; }; complete -F _f kw; complete -W 'alpha beta' -o default wd; complete -W 'x' wx;"
        " _g() { echo \"$COMP_CWORD:${#COMP_WORDS[@]}:[$2]:[$3]\"; }; complete -F _g kg");
    CHECK_INT(sh_complete(&sh, "7 kw a tw", out, sizeof(out), &fl), 17);
    CHECK_STR(slot(OUT)->data, "2|kw a tw|7|kw a tw|kw|tw|a\n");
    CHECK_INT(memcmp(out, "three\0twelve\0two\0", 17), 0);
    CHECK_INT(fl, SH_COMP_NOSPACE);
    CHECK_INT(sh_get(&sh.ctx, "COMP_LINE") == 0 && sh_get(&sh.ctx, "COMP_WORDS") == 0, 1); /* gone after it */
    slot(OUT)->len = 0;
    slot(OUT)->data[0] = 0;
    sh_complete(&sh, "3 kg  x", out, sizeof(out), &fl); /* the cursor between words: an empty one there */
    CHECK_STR(slot(OUT)->data, "1:3:[]:[kg]\n");
    slot(OUT)->len = 0;
    slot(OUT)->data[0] = 0;
    sh_complete(&sh, "15 echo a | kg b=c", out, sizeof(out), &fl); /* the command after the pipe; = parts */
    CHECK_STR(slot(OUT)->data, "3:4:[c]:[=]\n");
    CHECK_INT(sh_complete(&sh, "4 wd b", out, sizeof(out), &fl), 5);
    CHECK_STR(out, "beta");
    CHECK_INT(fl, 0);
    CHECK_INT(sh_complete(&sh, "4 wd z", out, sizeof(out), &fl), 0); /* none, -o default: the console's own */
    CHECK_INT(fl, SH_COMP_DEFAULT);
    CHECK_INT(sh_complete(&sh, "4 wx z", out, sizeof(out), &fl), 0); /* none, no -o default: nothing */
    CHECK_INT(fl, 0);
    CHECK_INT(sh_complete(&sh, "5 ls ab", out, sizeof(out), &fl), 0); /* no spec */
    CHECK_INT(fl, SH_COMP_DEFAULT);
    CHECK_INT(sh_complete(&sh, "2 kw", out, sizeof(out), &fl), 0);  /* the command word */
    CHECK_INT(fl, SH_COMP_DEFAULT);
    CHECK_INT(sh_complete(&sh, "9 kw", out, sizeof(out), &fl), 0);  /* the cursor past the line */
    CHECK_INT(sh_complete(&sh, "/usr/bin/kw x", out, sizeof(out), &fl), 0); /* no point */
}

/* V92: bind and the .inputrc set the console's key bindings and edit mode; they travel with the history config
 * (a fifth line: key, 0x20 + function), reach a subshell, and bind -p / -q name them as readline does */
static void bind_and_inputrc_reach_the_console_line_editor(void)
{
    const char *cfg;
    run("echo '# keys' > RAM:irc; echo 'set editing-mode vi' >> RAM:irc; echo '$if mode=emacs' >> RAM:irc;"
        " echo '\"\\C-x\": undo' >> RAM:irc; echo '$endif' >> RAM:irc; echo 'Control-b: backward-char' >> RAM:irc;"
        " echo 'Meta-x: kill-word' >> RAM:irc; INPUTRC=RAM:irc");
    sh.os.hist = f_hist;
    sh_inputrc(&sh);
    sh_run_text(&sh, "bind '\"\\C-a\": end-of-line'", 0);
    sh_hist_config(&sh);
    cfg = strrchr(native_cfg, '\n');
    CHECK_INT(cfg != 0, 1);
    CHECK_STR(cfg ? cfg + 1 : "", "\002!\370-\001(");  /* C-b backward-char, M-x kill-word, C-a end-of-line */
    CHECK_INT(strstr(native_cfg, "\nvi\n") != 0, 1); /* set editing-mode vi; the $if block skipped */
    sh_run_text(&sh, "bind -q end-of-line; (bind -q backward-char); bind -q undo; bind -r '\\C-a';"
                     " bind -q beginning-of-line; bind -p | (read -r l; echo \"$l\"); bind -q nosuch", 0);
    CHECK_STR(slot(OUT)->data, "end-of-line can be invoked via \"\\C-a\", \"\\C-e\".\n"
                               "backward-char can be invoked via \"\\C-b\".\n"
                               "undo can be invoked via \"\\C-z\", \"\\C-_\".\n"
                               "beginning-of-line is not bound to any keys.\n"
                               "\"\\C-b\": backward-char\n");
    CHECK_INT((int)sh.ctx.status, 1);
    sh_run_text(&sh, "bind 'set editing-mode emacs'", 0);
}

/* vsh's subshell processes share its static data (one program image, one address space): a shell's
 * options lived there. On the rig a subshell's `set +o vi` turned vi off in the shell, and making the
 * subshell's clone (sh_shell_init) turned the shell's extglob off: after `( : )` an @( ) pattern was a
 * syntax error. The clone here is made and run in this process, as vsh's is. */
static void a_subshell_s_set_o_and_shopt_leave_the_shell_s_alone(void)
{
    sh_shell *c;
    run("shopt -s extglob; set -o vi");
    c = sh_shell_clone(&sh, 0);
    CHECK_INT(c != 0, 1);
    if (!c)
        return;
    sh_run_text(c, "shopt -oq vi && echo sub_vi; shopt -q extglob && echo sub_eg; set +o vi; shopt -u extglob", 0);
    CHECK_STR(slot(OUT)->data, "sub_vi\nsub_eg\n"); /* a subshell starts with its shell's options */
    sh_shell_free(c);
    free(c);
    sh_run_text(&sh, "shopt -oq vi && echo vi; shopt -q extglob && echo eg", 0);
    sh_run_text(&sh, "case ab in @(ab|cd)) echo matched;; esac", 0);
    CHECK_STR(slot(OUT)->data, "sub_vi\nsub_eg\nvi\neg\nmatched\n");
    sh_run_text(&sh, "set +o vi", 0);
}

/* $(cmd) copied every variable into its subshell (sh_shell_clone): with a 10,000-element array that was
 * about 24 bytes per element more while the substitution ran (rig 2, tools/rig/substmem_rig.py). A shared
 * clone reads the shell's table in place; what it writes or unsets is its own, and the shell's nodes stay
 * as they were. */
static void a_shared_subshell_reads_the_shell_s_variables_and_changes_none(void)
{
    sh_shell *c;
    const sh_var *x0;
    run("pfx_x=old; pfx_a=(a0 a1 a2); pfx_y=gone; export pfx_e=env; declare -A pfx_h=([k]=v)");
    x0 = sh_lookup_raw(&sh.ctx, "pfx_x");
    c = sh_shell_clone(&sh, 1);
    CHECK_INT(c != 0, 1);
    if (!c)
        return;
    CHECK_INT(c->ctx.base == sh.ctx.vars, 1);
    CHECK_INT(c->ctx.vars == 0, 1); /* nothing copied */
    sh_run_text(c, "echo \"$pfx_x ${pfx_a[1]} ${#pfx_a[@]} $pfx_y ${pfx_h[k]}\"; echo ${!pfx_*}", 0);
    sh_run_text(c, "pfx_x=new; pfx_a[1]=B; unset 'pfx_a[0]'; unset pfx_y; pfx_h[k]=w; pfx_z=1; export -n pfx_e", 0);
    sh_run_text(c, "echo \"$pfx_x ${pfx_a[*]} ${pfx_y-unset} ${pfx_h[k]} $pfx_z\"; echo ${!pfx_*}", 0);
    sh_run_text(c, "pfx_y=back; echo $pfx_y; declare -p pfx_e", 0);
    CHECK_STR(slot(OUT)->data, "old a1 3 gone v\npfx_a pfx_e pfx_h pfx_x pfx_y\n"
                               "new B a2 unset w 1\npfx_a pfx_e pfx_h pfx_x pfx_z\n"
                               "back\ndeclare -- pfx_e=\"env\"\n");
    CHECK_INT(c->ctx.base == sh.ctx.vars, 1);
    sh_shell_free(c);
    free(c);
    CHECK_INT(sh_lookup_raw(&sh.ctx, "pfx_x") == x0, 1);
    sh_run_text(&sh, "echo \"$pfx_x ${pfx_a[*]} $pfx_y ${pfx_h[k]} ${pfx_z-unset}\"; declare -p pfx_e", 0);
    CHECK_STR(slot(OUT)->data, "old a1 3 gone v\npfx_a pfx_e pfx_h pfx_x pfx_y\n"
                               "new B a2 unset w 1\npfx_a pfx_e pfx_h pfx_x pfx_z\n"
                               "back\ndeclare -- pfx_e=\"env\"\n"
                               "old a0 a1 a2 gone v unset\ndeclare -x pfx_e=\"env\"\n");
    run("unset pfx_x pfx_a pfx_y pfx_e pfx_h");
}

/* A shared subshell copied every function body (sh_parse_copy) and alias of the shell; it reads them in
 * place now, as the variables. What it defines, redefines or unsets is its own; the listings keep the order
 * an unshared copy had (declare -F sorted, alias in definition order), and the shell's own stay as they were. */
static void a_shared_subshell_reads_the_shell_s_functions_and_aliases_and_changes_none(void)
{
    sh_shell *c;
    const sh_func *g0;
    run("shopt -s expand_aliases; pfg_a() { echo A; }; pfg_b() { echo B; }; pfg_c() { echo C; }; "
        "alias pfa_x='echo X' pfa_y='echo Y' pfa_z='echo Z'");
    g0 = sh.funcs;
    c = sh_shell_clone(&sh, 1);
    CHECK_INT(c != 0, 1);
    if (!c)
        return;
    CHECK_INT(c->funcs == 0 && c->aliases.n == 0, 1); /* nothing copied */
    CHECK_INT(c->funcs_base == sh.funcs && c->aliases_base == &sh.aliases, 1);
    sh_run_text(c, "shopt -s expand_aliases\npfg_a; pfg_b; declare -F; alias\npfa_y\n", 0);
    sh_run_text(c, "pfg_b() { echo B2; }; unset -f pfg_c; pfg_d() { echo D; }; "
                   "alias pfa_x='echo X2' pfa_w='echo W'; unalias pfa_z\n", 0);
    sh_run_text(c, "pfg_b; pfg_c 2>/dev/null || echo no-c; pfg_d; declare -F; alias\n"
                   "pfa_x\npfa_z 2>/dev/null || echo no-z\n", 0);
    sh_run_text(c, "pfg_c() { echo C2; }; pfg_c; alias pfa_z='echo Z2'; alias pfa_z; unset -f pfg_d; declare -F\n", 0);
    CHECK_STR(slot(OUT)->data, "A\nB\ndeclare -f pfg_a\ndeclare -f pfg_b\ndeclare -f pfg_c\n"
                               "alias pfa_x=echo X\nalias pfa_y=echo Y\nalias pfa_z=echo Z\nY\n"
                               "B2\nno-c\nD\ndeclare -f pfg_a\ndeclare -f pfg_b\ndeclare -f pfg_d\n"
                               "alias pfa_x=echo X2\nalias pfa_y=echo Y\nalias pfa_w=echo W\nX2\nno-z\n"
                               "C2\npfa_z=echo Z2\ndeclare -f pfg_a\ndeclare -f pfg_b\ndeclare -f pfg_c\n");
    sh_shell_free(c);
    free(c);
    CHECK_INT(sh.funcs == g0, 1);
    sh_run_text(&sh, "pfg_a; pfg_b; pfg_c; pfg_d 2>/dev/null || echo no-d; alias\npfa_z\n", 0);
    CHECK_STR(slot(OUT)->data, "A\nB\ndeclare -f pfg_a\ndeclare -f pfg_b\ndeclare -f pfg_c\n"
                               "alias pfa_x=echo X\nalias pfa_y=echo Y\nalias pfa_z=echo Z\nY\n"
                               "B2\nno-c\nD\ndeclare -f pfg_a\ndeclare -f pfg_b\ndeclare -f pfg_d\n"
                               "alias pfa_x=echo X2\nalias pfa_y=echo Y\nalias pfa_w=echo W\nX2\nno-z\n"
                               "C2\npfa_z=echo Z2\ndeclare -f pfg_a\ndeclare -f pfg_b\ndeclare -f pfg_c\n"
                               "A\nB\nC\nno-d\nalias pfa_x=echo X\nalias pfa_y=echo Y\nalias pfa_z=echo Z\nZ\n");
    run("unset -f pfg_a pfg_b pfg_c; unalias pfa_x pfa_y pfa_z; shopt -u expand_aliases");
}

static void a_shell_made_on_dirty_memory_is_a_fresh_shell(void)
{
    /* one place for both, so the fields pointing into the shell itself agree */
    static sh_shell place, clean;
    memset(&place, 0, sizeof(place));
    sh_shell_init(&place);
    clean = place;
    sh_shell_free(&place);
    memset(&place, 0xA5, sizeof(place));
    sh_shell_init(&place);
    CHECK_INT(memcmp(&clean, &place, sizeof(clean)) == 0, 1);
    sh_shell_free(&place);
}

static void control_flow(void)
{
    CHECK_STR(run("if fail; then echo t; elif true; then echo e; else echo f; fi"), "e\n");
    CHECK_STR(run("i=0; while [ $i -lt 3 ]; do echo $i; i=$((i+1)); done"), "0\n1\n2\n");
    CHECK_STR(run("i=0; until [ $i -ge 2 ]; do echo u$i; i=$((i+1)); done"), "u0\nu1\n");
    CHECK_STR(run("for x in a b c; do echo -n $x; done; echo"), "abc\n");
    CHECK_STR(run("for x in 1 2 3 4; do if [ $x = 3 ]; then break; fi; echo $x; done"), "1\n2\n");
    CHECK_STR(run("for x in 1 2 3; do if [ $x = 2 ]; then continue; fi; echo $x; done"), "1\n3\n");
    CHECK_STR(run("case foo.c in *.h) echo h;; *.c) echo c;; esac"), "c\n");
    /* a quoted or escaped glob character in a case pattern or a ${x#pat} pattern matches itself; an unquoted one is a wildcard */
    CHECK_STR(run("case abc in \"?\"*) echo y;; *) echo n;; esac"), "n\n");
    CHECK_STR(run("case abc in \\?*) echo y;; *) echo n;; esac"), "n\n");
    CHECK_STR(run("case abc in '?'*) echo y;; *) echo n;; esac"), "n\n");
    CHECK_STR(run("case abc in \"*\") echo y;; *) echo n;; esac"), "n\n");
    CHECK_STR(run("case '[' in \"[\") echo y;; *) echo n;; esac"), "y\n");
    CHECK_STR(run("p='?'; case abc in \"$p\"*) echo y;; *) echo n;; esac"), "n\n");
    CHECK_STR(run("case abc in ?*) echo y;; *) echo n;; esac"), "y\n");
    CHECK_STR(run("x=aab; echo \"${x#\"?\"}\" \"${x#?}\""), "aab ab\n");
    CHECK_STR(run("f() { echo arg:$1; return 3; }; f one; echo $?"), "arg:one\n3\n");
    CHECK_STR(run("set -- x y; for a; do echo $a; done"), "x\ny\n");
    CHECK_STR(run("exit 4; echo never"), "");
    CHECK_INT(sh.exit_status, 4);
}

static void pipes_and_redirection(void)
{
    CHECK_STR(run("echo hi there | upper"), "HI THERE\n");
    /* /dev/null is NIL: (the vshrc's 2>/dev/null printed "cannot create"
     * on every vsh start), /dev/tty the console */
    CHECK_STR(run("echo gone >/dev/null; cat <NIL:"), "gone\n");
    CHECK_STR(run("echo here >/dev/tty; cat <'*'"), "here\n");
    CHECK_STR(run("ls | cat | wc"), "2\n");
    /* bash's default (lastpipe off): the last stage is a subshell too, x and y stay unset */
    CHECK_STR(run("echo a b | read x y; echo $y$x"), "\n");
    CHECK_STR(run("echo one >f; echo two >>f; cat <f"), "one\ntwo\n");
    CHECK_STR(run("echo gone >f; echo new >f; cat <f"), "new\n");
    CHECK_STR(run("cat <<EOF\nline $A\nEOF\n"), "line \n");
    CHECK_STR(run("A=v; cat <<EOF\n$A\nEOF\n"), "v\n");
    CHECK_STR(run("A=v; cat <<'EOF'\n$A\nEOF\n"), "$A\n");
    CHECK_STR(run("{ echo a; echo b; } | wc"), "2\n");
    /* redirections on compound commands (POSIX 2.9.4): the whole loop, if
     * or case reads and writes the file. vsh ignored them -- a
     * "while read l; do ...; done <in >out" read the shell's own input
     * (Uninstall's User-Startup filter wrote nothing) */
    CHECK_STR(run("echo one >f; echo two >>f; while read l; do echo got $l; done <f >g1; echo --; cat <g1"),
              "--\ngot one\ngot two\n");
    CHECK_STR(run("echo x >f; if read l; then echo in:$l; fi <f"), "in:x\n");
    CHECK_STR(run("if true; then echo a; echo b; fi >g2; echo --; cat <g2"), "--\na\nb\n");
    CHECK_STR(run("for i in 1 2; do echo $i; done >g3; echo --; cat <g3"), "--\n1\n2\n");
    CHECK_STR(run("case z in z) echo zed ;; esac >g4; echo --; cat <g4"), "--\nzed\n");
    CHECK_STR(run("n=0; until [ $n = 2 ]; do n=$((n+1)); echo $n; done >g5; echo --; cat <g5"),
              "--\n1\n2\n");
    run("nosuch 2>&1");
    CHECK_STR(slot(OUT)->data, "vsh: nosuch: not found\n");
    CHECK_STR(run("echo x >&2"), "");
    CHECK_STR(slot(ERR)->data, "x\n");
}

static void jobs_aliases_and_dirs(void)
{
    run("fail 3 & wait; echo $?");
    CHECK_STR(slot(OUT)->data, "0\n"); /* bash: wait with no argument is 0 */
    CHECK_STR(slot(ERR)->data, ""); /* only an interactive shell announces a job */
    CHECK_STR(run("shopt -s expand_aliases; alias ll='args -l'; ll x"), "<-l><x>\n");
    CHECK_STR(run("cd Work:; pwd; (cd SYS:; pwd); pwd"), "Work:\nSYS:\nWork:\n");
    CHECK_STR(run("cd nowhere; echo $?"), "1\n");
    CHECK_STR(run("[ -d SYS: ] && echo dir"), "dir\n");
    /* test -N as bash does it: the modification later than the access time, to the nanosecond; equal is not */
    CHECK_STR(run("echo x >nmod; echo x >nread; echo x >nsame; echo x >nequal; "
                  "for f in nmod nread nsame nequal nnone; do [ -N $f ]; echo $f $?; done"),
              "nmod 0\nnread 1\nnsame 0\nnequal 1\nnnone 1\n");
    CHECK_STR(run("stack; stack 100000; stack; stack 12 || echo refused"),
              "stack 4096\nstack 100000\nrefused\n");
    CHECK_STR(run("[ -t 1 ] && echo tty; [ -t 1 ] >f || echo redirected; [ -t 7 ] || echo no"),
              "tty\nredirected\nno\n");
    CHECK_STR(run("which echo f; f() { :; }; which f"), "echo is a shell builtin\nf is a function\n");
    /* A background stage gets its pipe ends to keep (rig: list's output
     * went to the console, the runner had been given no pipe) */
    run("ls | nosuch | cat");  /* a stage that cannot start says so */
    CHECK_STR(slot(ERR)->data, "vsh: nosuch: not found\n");
    run("ls | cat");
    CHECK_INT(last_owned[0] & SH_OWN_OUT, SH_OWN_OUT);
    CHECK_INT(last_owned[1] & SH_OWN_IN, SH_OWN_IN);
    /* a pipeline stage is waited for: the OS layer is told STAGE, so it shares the shell's streams.
     * Started as a `&` job (BG), its last stage's output was a handle of its own, NIL: on a pipe:
     * `echo "$(echo abc | sed s/b/X/)"` printed nothing on the rig (release-subst-empty) */
    CHECK_INT(last_wait[0], SH_SPAWN_STAGE);
    CHECK_INT(last_wait[1], SH_SPAWN_STAGE);
    run("ls &");
    CHECK_INT(last_wait[0], SH_SPAWN_BG); /* a real `&` job keeps its own handles (VSH-JOB-SIGNALS) */
    /* $( ) is waited for too: a stage, not a background job (its input was NIL:) */
    run("x=$(echo a); echo $x");
    CHECK_INT(last_spawn_wait, SH_SPAWN_STAGE);
}

static void job_notices(void)
{
    run("fail 3 &");
    sh_notify(&sh);
    CHECK_STR(slot(ERR)->data, "[1]+  Exit 3                     fail 3\n");
    run("args a b &");
    sh_notify(&sh);
    CHECK_STR(slot(ERR)->data, "[1]+  Done                       args a b\n");
    sh_notify(&sh);  /* reported once */
    CHECK_STR(slot(ERR)->data, "[1]+  Done                       args a b\n");
    CHECK_STR(run("fail 2 & jobs"), "[1]+  Exit 2                     fail 2\n");
    CHECK_STR(run("fail 4 & fg; echo $?"), "fail 4\n4\n");
    run("fg");
    CHECK_STR(slot(ERR)->data, "vsh: fg: no such job\n");
    CHECK_INT(sh.ctx.status, 1);
}

/* ^Z: a foreground command stops and waits in the table; bg and fg
 * continue it; exit warns once about stopped jobs (S8). */
static void suspend(void)
{
    int inc = 0;
    run("stopper; echo $?");
    CHECK_STR(slot(OUT)->data, "146\n");
    CHECK_STR(slot(ERR)->data, "\n[1]+  Stopped                    stopper\n");
    CHECK_STR(run("stopper; jobs"), "[1]+  Stopped                    stopper\n");
    /* (the fake runs a job when it is reaped: bg's job is done at once) */
    CHECK_STR(run("stopper; bg; jobs"), "[1] stopper &\nresumed\n[1]+  Done                       stopper\n");
    CHECK_STR(run("stopper; fg; echo $?; jobs"), "stopper\nresumed\n0\n");
    CHECK_STR(run("stopper; bg; wait; jobs"), "[1] stopper &\nresumed\n");
    CHECK_STR(run("stopper x; stopper y; fg %1; jobs"), "stopper x\nresumed\n[2]+  Stopped                    stopper y\n");
    run("bg");
    CHECK_STR(slot(ERR)->data, "vsh: bg: no stopped job\n");
    run("stopper; exit");
    CHECK_INT(sh.exiting, 0);
    CHECK_STR(slot(ERR)->data, "\n[1]+  Stopped                    stopper\nvsh: exit: there are stopped jobs (fg or bg them; exit again to leave them)\n");
    sh_run_text(&sh, "exit", &inc);
    CHECK_INT(sh.exiting, 1);
    /* only a simple command in the foreground stops: a pipeline stage and
     * a background job run on; without job control nothing stops */
    CHECK_STR(run("stopper | cat"), "resumed\n");
    fresh();
    sh.os.cont = 0;
    sh_run_text(&sh, "stopper", &inc);
    CHECK_STR(slot(OUT)->data, "resumed\n");
}

/* Function bodies outlive the line that defined them: only 16 parses were
 * kept, so the 17th function's body pointed into a freed parse. */
static void functions_outlive_their_lines(void)
{
    int i, inc = 0;
    char line[64];
    fresh();
    for (i = 1; i <= 20; i++) {
        strcpy(line, "f");
        sprintf_num(line + 1, i);
        strcat(line, "() { echo body; }");
        sh_run_text(&sh, line, &inc);
    }
    sh_run_text(&sh, "f1; f20", &inc);
    CHECK_STR(slot(OUT)->data, "body\nbody\n");
    /* a function that redefines itself while it runs */
    sh_run_text(&sh, "g() { g() { echo new; }; echo old; }; g; g", &inc);
    CHECK_STR(slot(OUT)->data, "body\nbody\nold\nnew\n");
}

static int last_umask;

static void f_umask(void *os, int mask)
{
    (void)os;
    last_umask = mask;
}

static int intr_after;  /* the fake's Ctrl-C arrives after this many polls (0: never) */

static int intr_sig = 2; /* which signal the fake reports: 2 INT, 3 QUIT */

static int f_interrupted(void *os)
{
    (void)os;
    return intr_after > 0 && --intr_after == 0 ? intr_sig : 0;
}

/* Subshells run as processes of their own (S3.4): what they change stays
 * in them; builtin pipeline stages run at the same time; & takes any
 * command; $( ) is a subshell too. */
/* how often the shell closed the file of that name, and what it holds */
static int closes_of(const char *name)
{
    int i;
    for (i = 0; i < NF; i++)
        if (fs[i].used && !strcmp(fs[i].name, name))
            return fs[i].closes;
    return -1;
}

static const char *data_of(const char *name)
{
    int i;
    for (i = 0; i < NF; i++)
        if (fs[i].used && !strcmp(fs[i].name, name))
            return fs[i].data;
    return "";
}

/* A handle behind several descriptors is closed once, by its last user (V70). */
static void fd_handles_are_counted(void)
{
    /* dup: closing the original keeps the copy open; the copy's close is the last */
    run("exec 3>f; exec 4>&3; exec 3>&-; echo x >&4");
    CHECK_INT(closes_of("f"), 0);
    CHECK_STR(data_of("f"), "x\n");
    sh_run_text(&sh, "exec 4>&-", 0);
    CHECK_INT(closes_of("f"), 1);
    /* a fd 1 that shares the handle stays open when the table slot goes */
    run("exec 3>f; echo a >&3; exec 3>&-");
    CHECK_INT(closes_of("f"), 1);
    /* unwind: a command's own redirections are closed when it ends, once, even when shared */
    run("echo hi 3>f 4>&3");
    CHECK_INT(closes_of("f"), 1);
    run("{ echo a >&3; } 3>f; echo b");
    CHECK_INT(closes_of("f"), 1);
    /* rig fd/fd12: fd 1 made another name for a command's own fd 3 (n>f m>&n): closed when it ends */
    run("echo cmd 3>f >&3");
    CHECK_INT(closes_of("f"), 1);
    run("echo e 3>f 2>&3 1>&3");
    CHECK_INT(closes_of("f"), 1);
    /* rig redir/redirexec: the stream exec opened for a subshell is closed when the subshell ends,
     * and the main shell closes the one a new exec replaces */
    run("( exec >f; echo captured )");
    CHECK_INT(closes_of("f"), 1);
    run("exec >f 2>&1; echo a; exec >g; echo b");
    CHECK_INT(closes_of("f"), 0);   /* still fd 2 */
    sh_run_text(&sh, "exec 2>g", 0);
    CHECK_INT(closes_of("f"), 1);
    CHECK_INT(closes_of("g"), 0);
    run("exec 3>f; echo c 3>&-; echo d >&3");
    CHECK_INT(closes_of("f"), 0);
    CHECK_STR(data_of("f"), "d\n");
    /* exec commit: the handle a new exec 3> replaces is closed then, the new one stays */
    run("exec 3>f; exec 3>g");
    CHECK_INT(closes_of("f"), 1);
    CHECK_INT(closes_of("g"), 0);
    run("exec 3>f 4>&3; exec 3>g; echo x >&4");
    CHECK_INT(closes_of("f"), 0);
    CHECK_STR(data_of("f"), "x\n");
    /* subshell: it shares the parent's handles and closes none of them */
    run("exec 3>f; ( echo s >&3; exec 3>&- ); echo t >&3");
    CHECK_INT(closes_of("f"), 0);
    CHECK_STR(data_of("f"), "s\nt\n");
    run("exec 3>f; ( echo s >&3 ) 3>&- 2>/dev/null; echo t >&3");
    CHECK_INT(closes_of("f"), 0);
    CHECK_STR(data_of("f"), "t\n");
    /* background and pipeline subshells: the parent's table is as it was at once, the handle the
     * child uses is closed once, when the job is waited for */
    run("( echo a >&3 ) 3>f & wait; echo x >&3");
    CHECK_STR(slot(ERR)->data, "vsh: 3: bad file descriptor\n");
    CHECK_INT(closes_of("f"), 1);
    CHECK_STR(data_of("f"), "a\n");
    /* an external command: it gets 0-2 only, its table changes are undone when it ends; a handle
     * it still writes to in the background is closed when the job is waited for */
    run("args 3>f; echo y >&3");
    CHECK_STR(slot(ERR)->data, "vsh: 3: bad file descriptor\n");
    CHECK_INT(closes_of("f"), 1);
    run("args q 3>f >&3 &");
    CHECK_INT(closes_of("f"), 0);
    sh_run_text(&sh, "echo z >&3; wait", 0);
    CHECK_INT(closes_of("f"), 1);
    CHECK_STR(data_of("f"), "<q>\n");
    run("( echo b >&3 ) 3>f | cat; echo y >&3");
    CHECK_STR(slot(ERR)->data, "vsh: 3: bad file descriptor\n");
    CHECK_INT(closes_of("f"), 1);
    run("{ echo c >&3; } 3>f | cat; echo z >&3");
    CHECK_STR(slot(ERR)->data, "vsh: 3: bad file descriptor\n");
    CHECK_INT(closes_of("f"), 1);
}

static void subshells(void)
{
    int inc = 0;
    CHECK_STR(run("A=1; (A=2; cd Work:); echo $A; pwd"), "1\nRAM:\n");
    CHECK_STR(run("(exit 3); echo $? after"), "3 after\n");
    CHECK_STR(run("A=x; f() { echo f$1; }; (echo $A; f 1)"), "x\nf1\n");
    CHECK_STR(run("(g() { :; }); which g; echo $?"), "1\n");
    CHECK_STR(run("echo $(cd Work:; echo hi); pwd"), "hi\nRAM:\n");
    CHECK_STR(run("x=$(exit 3); echo after"), "after\n");
    CHECK_STR(run("echo [$(echo a; echo b)]"), "[a b]\n");
    CHECK_STR(run("{ echo a; echo b; } | while read x; do echo got$x; done"), "gota\ngotb\n");
    CHECK_INT(n_spawned, 2);   /* both stages (lastpipe is off, as in bash) */
    CHECK_STR(run("echo a b | read x y; echo $y$x"), "\n");
    run("{ echo bg; fail 2; } & wait; echo $?");
    CHECK_STR(slot(OUT)->data, "bg\n0\n");
    CHECK_STR(slot(ERR)->data, "");
    CHECK_STR(run("echo x | upper & wait"), "X\n");
    CHECK_STR(run("{ echo a; } & jobs"), "a\n[1]+  Done                       { echo a; }\n");
    /* Ctrl-C ends a loop that only runs builtins, and what follows it */
    fresh();
    sh.os.interrupted = f_interrupted;
    intr_after = 50;
    sh_run_text(&sh, "while true; do :; done; echo never", &inc);
    CHECK_STR(slot(OUT)->data, "");
    CHECK_INT(sh.ctx.status, 130);
    sh_run_text(&sh, "echo next line runs", &inc);
    CHECK_STR(slot(OUT)->data, "next line runs\n");
    intr_after = 0;
}

/* $? after assignments only is the last $( )'s status; NAME=v cmd sets
 * NAME for cmd alone. */
static void assignment_status_and_scope(void)
{
    CHECK_STR(run("x=$(exit 3); echo $?"), "3\n");
    CHECK_STR(run("fail 2; x=$(true); echo $?"), "0\n");
    CHECK_STR(run("fail 2; x=1; echo $?"), "0\n");
    CHECK_STR(run("B=1; B=2 true; echo $B"), "1\n");
    CHECK_STR(run("C=5 true; echo [$C]"), "[]\n");
    CHECK_STR(run("f() { echo $D; }; D=4 f; echo [$D]"), "4\n[]\n");
    CHECK_STR(run("A=1; A=2 args $A; echo $A"), "<1>\n1\n");
}

/* read: IFS decides the splitting (IFS= keeps the line whole), -r keeps
 * backslashes; without -r a backslash quotes the next character. */
/* CTRLC-RAW: a program that ended in raw mode (SetMode(1), no SetMode(0)) left the tab raw, and the prompt read
 * there: CR did not end the line and Ctrl-C was typed as data, so the Copy run next could not be broken (rig
 * 2026-10-30: 244 of 244 files copied). Before each prompt the shell puts its own line mode back. */
static int prompt_echo_calls, prompt_echo_on;
static sh_fh prompt_echo_fh;

static void f_prompt_echo(void *os, sh_fh fh, int on)
{
    (void)os;
    prompt_echo_calls++;
    prompt_echo_on = on;
    prompt_echo_fh = fh;
}

static void a_prompt_takes_the_line_mode_back_after_a_program_left_the_console_raw(void)
{
    fresh();
    sh.os.echo = f_prompt_echo;
    prompt_echo_calls = prompt_echo_on = 0;
    prompt_echo_fh = 0;
    sh_prompt_mode(&sh, IN);
    CHECK(prompt_echo_calls == 1);
    CHECK(prompt_echo_on == 1); /* echo on: the console's cooked mode (vsh os_echo: SetMode(fh, 0)) */
    CHECK(prompt_echo_fh == IN);
    sh.os.echo = 0;
    sh_prompt_mode(&sh, IN); /* an OS layer with no terminal modes: nothing to put back */
    CHECK(prompt_echo_calls == 1);
}

static void read_builtin(void)
{
    CHECK_STR(run("echo '  lead  tail  ' | { IFS= read -r l; echo \"[$l]\"; }"), "[  lead  tail  ]\n");
    CHECK_STR(run("echo 'a:b:c d' | { IFS=: read x y; echo \"$x|$y\"; }"), "a|b:c d\n");
    CHECK_STR(run("echo 'a\\b c' | { read -r x y; echo \"$x|$y\"; }"), "a\\b|c\n");
    CHECK_STR(run("echo 'a\\ b c' | { read x y; echo \"$x|$y\"; }"), "a b|c\n");
    CHECK_STR(run("echo '  one  two  ' | { read x; echo \"[$x]\"; }"), "[one  two]\n");
    CHECK_STR(run("IFS=:; echo 'p:q' | { read x y; echo \"$x $y\"; }"), "p q\n");
}

/* dist/vshrc: the Unix names reach coreutils' commands as typed (the fake
 * commands print what they got). */

static const char *vshrc_pre; /* run before the vshrc (a user's setting) */

/* the switch file UP-Term Prefs writes (UP_HLCAT_FILE points the vshrc at
 * one in the fake file system): "on" or "off" in it, or 0: none saved */
static void hlcat_file(const char *text)
{
    static char pre[96];
    strcpy(pre, "UP_HLCAT_FILE=hlcat_sw\n");
    if (text) {
        strcat(pre, "echo ");
        strcat(pre, text);
        strcat(pre, " > hlcat_sw\n");
    }
    vshrc_pre = pre;
}

static const char *with_vshrc(const char *text)
{
    static char rc[8192];
    FILE *f = fopen("dist/vshrc", "r");
    size_t n = f ? fread(rc, 1, sizeof(rc) - 1, f) : 0;
    int inc = 0;
    if (f)
        fclose(f);
    rc[n] = 0;
    fresh();
    sh_run_text(&sh, "shopt -s expand_aliases\n", &inc);   /* the interactive shell has aliases on */
    if (vshrc_pre)
        sh_run_text(&sh, vshrc_pre, &inc);
    sh_run_text(&sh, rc, &inc);
    CHECK_STR(slot(ERR)->data, "");      /* it parses and runs clean */
    sh_run_text(&sh, text, &inc);
    return slot(OUT)->data;
}

/* $PATH in Unix form, as ixemul programs read it, walked as AmigaDOS names */
static const char *path_dirs(const char *path)
{
    static char out[256];
    char d[64];
    const char *p = path;
    out[0] = 0;
    while (sh_path_next(&p, d, sizeof(d))) {
        strcat(out, "<");
        strcat(out, d);
        strcat(out, ">");
    }
    return out;
}

static void path_entries_are_amigados_dirs(void)
{
    CHECK_STR(path_dirs("/UP-Term/bin:/gg/bin:/c"), "<UP-Term:bin><gg:bin><c:>");
    CHECK_STR(path_dirs("bin::.:/"), "<bin><><>");      /* relative, current twice, no volume list */
    CHECK_STR(path_dirs("/c:"), "<c:><>");              /* a trailing : is the current directory */
    CHECK_STR(path_dirs(""), "<>");
    CHECK_STR(path_dirs("/a/b/c/d"), "<a:b/c/d>");
    CHECK_STR(path_dirs(0), "");
}

static void vshrc_unix_names(void)
{
    /* ls is no longer a Dir/List wrapper: the command is reached (a function
     * would have printed <Dir>/<List>), and the alias is what adds colour.
     * The ../ names stay as written -- translating them was the shim's job,
     * and ixemul resolves them itself (ls .. lists the parent on the rig). */
    CHECK_STR(with_vshrc("ls"), "<--color=auto>\n");
    CHECK_STR(with_vshrc("ls -la ../x ./y"), "<--color=auto><-la><../x><./y>\n");
    CHECK_STR(with_vshrc("ll ../../z"), "<--color=auto><-l><../../z>\n");
    /* cp, mv, rm, mkdir, touch and cat are coreutils' commands, not
     * functions over Copy/Rename/Delete/MakeDir/SetDate/Type: flags and
     * names reach them as typed (../b stays ../b, ixemul resolves it) */
    CHECK_STR(with_vshrc("mkdir -p RAM:a/b"), "<mkdir><-p><RAM:a/b>\n");
    CHECK_STR(with_vshrc("rm -rf old"), "<rm><-rf><old>\n");
    CHECK_STR(with_vshrc("cp -R a ../b"), "<cp><-R><a><../b>\n");
    CHECK_STR(with_vshrc("mv a 'two words'"), "<mv><a><two words>\n");
    CHECK_STR(with_vshrc("touch new"), "<touch><new>\n");
    hlcat_file(0);
    /* no switch file saved: on, cat is hl -p; the AmigaDOS Type is not aliased */
    CHECK_STR(with_vshrc("cat a.md"), "<hl><-p><a.md>\n");
    CHECK_STR(with_vshrc("Type a.md"), "<Type><a.md>\n");
    vshrc_pre = 0;
    hlcat_file("off");               /* Prefs saved the switch off: the plain command */
    CHECK_STR(with_vshrc("echo '  x y' | cat"), "  x y\n");  /* the command, not hl -p */
    hlcat_file("on");
    CHECK_STR(with_vshrc("cat a.md"), "<hl><-p><a.md>\n");
    CHECK_STR(with_vshrc("echo $hlcat"), "\n");   /* nothing left behind */
    vshrc_pre = 0;
    /* the Unix $PATH: UP-Term's bin first, kept when the user set one */
    CHECK_STR(with_vshrc("echo $PATH"), "/UP-Term/bin:/UP-Term/Python3/bin:/SYS/Python3/bin:/UP-Term/nvim/bin:/gg/bin:/c\n");
    vshrc_pre = "PATH=/mine";
    CHECK_STR(with_vshrc("echo $PATH"), "/mine\n");
    vshrc_pre = 0;
    /* hlp and mdp: hl / mdv in colour into less -R, or into $PAGER */
    CHECK_STR(with_vshrc("hlp x.c"), "<less><-R>\n");
    CHECK_STR(with_vshrc("PAGER='command cat'; hlp 'a b.c' y.s"), "<hl><--color=always><-n><a b.c><y.s>\n");
    CHECK_STR(with_vshrc("PAGER='command cat'; mdp README.md"), "<mdv><--color=always><README.md>\n");
}

/* G3-04: a remote host has no vtcon entry, so ssh, telnet and rlogin give
 * it xterm-256color (what the window is to a Unix machine) -- unless the
 * user named another (UP_REMOTE_TERM), or the TERM is not vtcon (screen's
 * windows are "screen"). vsh's own TERM stays vtcon. */
static void remote_logins_send_xterm_256color(void)
{
    vshrc_pre = "TERM=vtcon";
    CHECK_STR(with_vshrc("ssh -l me host"), "<bebbossh><TERM=xterm-256color><-l><me><host>\n");
    CHECK_STR(with_vshrc("telnet bbs.example 23"), "<uptelnet><TERM=vtcon><bbs.example><23><TERM><xterm-256color>\n");
    CHECK_STR(with_vshrc("rlogin box"), "<rlogin><TERM=xterm-256color><box>\n");
    CHECK_STR(with_vshrc("ssh h; echo $TERM"), "<bebbossh><TERM=xterm-256color><h>\nvtcon\n");
    vshrc_pre = "TERM=vtcon-amiga"; /* an AMIGA window: still no vtcon-amiga entry on the host */
    CHECK_STR(with_vshrc("ssh -l me host"), "<bebbossh><TERM=xterm-256color><-l><me><host>\n");
    vshrc_pre = "TERM=vtcon; UP_REMOTE_TERM=xterm-amiga";
    CHECK_STR(with_vshrc("ssh h"), "<bebbossh><TERM=xterm-amiga><h>\n");
    vshrc_pre = "TERM=screen";
    CHECK_STR(with_vshrc("telnet h"), "<uptelnet><TERM=screen><h><TERM><screen>\n");
    vshrc_pre = 0;
}

/* command NAME: the builtin or program, never a function of that name
 * (how the vshrc's telnet() reaches the real telnet) */
static void command_skips_functions(void)
{
    CHECK_STR(run("args() { echo function; }; command args x y"), "<x><y>\n");
    CHECK_STR(run("echo() { :; }; command echo hi"), "hi\n");
    CHECK_STR(run("command"), "");
}

static void deep_recursion(void)
{
    int inc = 0;
    char here;
    CHECK_STR(run("f() { if [ $1 -gt 0 ]; then f $(( $1 - 1 )); fi; }; f 40; echo deep ok"), "deep ok\n");
    /* endless recursion stops with an error when the stack runs low, and
     * the next line runs */
    fresh();
    sh.stack_limit = (unsigned long)&here - 200000;
    sh_run_text(&sh, "g() { g; }; g; echo never", &inc);
    CHECK_STR(slot(OUT)->data, "");
    CHECK_INT(strncmp(slot(ERR)->data, "vsh: nested too deeply (", 24), 0);
    CHECK_INT(sh.ctx.status, 2);   /* an error, not a Ctrl-C (130) */
    sh_run_text(&sh, "echo next", &inc);
    CHECK_STR(slot(OUT)->data, "next\n");
}

/* The words vsh tells the console about (S9). */
static int has_word(const char *list, long n, const char *w)
{
    long k = 0;
    while (k < n) {
        if (!strcmp(list + k, w))
            return 1;
        k += (long)strlen(list + k) + 1;
    }
    return 0;
}

static void the_console_env_is_exported_and_unset(void)
{
    static const char list[] = "TERM=xterm-256color\0COLORTERM=truecolor\0\0";
    static const char gone[] = "COLORTERM=\0\0";
    run("COLORTERM=old; TERM=vtcon");
    sh_apply_env(&sh, list, (long)sizeof(list) - 1);
    CHECK_STR(sh_get(&sh.ctx, "TERM"), "xterm-256color");
    CHECK_STR(sh_get(&sh.ctx, "COLORTERM"), "truecolor");
    sh_apply_env(&sh, gone, (long)sizeof(gone) - 1);
    CHECK(sh_get(&sh.ctx, "COLORTERM") == 0);
    CHECK_STR(sh_get(&sh.ctx, "TERM"), "xterm-256color"); /* the rest is left alone */
    sh_apply_env(&sh, "junk\0=x\0\0", 8);              /* no NAME=VALUE: ignored */
    CHECK_STR(sh_get(&sh.ctx, "TERM"), "xterm-256color");
}

static void word_lists(void)
{
    char buf[4096];
    long n;
    run("myfn() { :; }; alias ll='ls -l'; MYVAR=1");
    n = sh_word_list(&sh, SH_WORDS_COMMANDS, buf, sizeof(buf));
    CHECK_INT(has_word(buf, n, "myfn"), 1);
    CHECK_INT(has_word(buf, n, "ll"), 1);
    CHECK_INT(has_word(buf, n, "fg"), 1);
    CHECK_INT(has_word(buf, n, "printf"), 1);
    CHECK_INT(has_word(buf, n, "["), 0);
    CHECK_INT(has_word(buf, n, "MYVAR"), 0);
    n = sh_word_list(&sh, SH_WORDS_VARIABLES, buf, sizeof(buf));
    CHECK_INT(has_word(buf, n, "MYVAR"), 1);
    CHECK_INT(has_word(buf, n, "myfn"), 0);
    /* whole names only when it does not all fit */
    n = sh_word_list(&sh, SH_WORDS_COMMANDS, buf, 7);
    CHECK_INT(n > 0 && n <= 7 && buf[n - 1] == 0, 1);
}

static void incomplete_input(void)
{
    int inc = 0;
    fresh();
    sh_run_text(&sh, "if true; then", &inc);
    CHECK_INT(inc, 1);
    CHECK_STR(slot(ERR)->data, ""); /* not an error: the shell reads on */
    sh_run_text(&sh, "if true; then\n echo in\nfi", &inc);
    CHECK_INT(inc, 0);
    CHECK_STR(slot(OUT)->data, "in\n");
}

/* The prompt of the shell after text ran. */
static char *prompt_after(const char *text, const char *ps)
{
    static char *last;
    free(last);
    run(text);
    last = sh_prompt(&sh, ps);
    return last;
}

static void prompts(void)
{
    CHECK_STR(prompt_after("HOME=RAM:", "%~> "), "~> ");
    CHECK_STR(prompt_after("HOME=Work:; cd work:src/vtcon", "\\w \\W"), "~/src/vtcon vtcon");
    /* only at a name boundary */
    CHECK_STR(prompt_after("HOME=Work:x; cd Work:xy", "%~"), "Work:xy");
    CHECK_STR(prompt_after("HOME=Work:x; cd Work:x/y", "%~ %c"), "~/y y");
    /* the default prompt names the volume even inside HOME */
    CHECK_STR(prompt_after("HOME=Work:; cd Work:src", SH_PS1_DEFAULT), "\033[36mWork:src\033[39m % ");
    CHECK_STR(prompt_after("", "%F{red}a%f%K{blue}b%k"), "\033[31ma\033[39m\033[44mb\033[49m");
    CHECK_STR(prompt_after("", "%F{#ff8000}x%F{208}y%B%bz"),
              "\033[38;2;255;128;0mx\033[38;5;208my\033[1m\033[22mz");
    CHECK_STR(prompt_after("A=hi; fail 2", "$A %? $((1+2))"), "hi 2 3");
    /* a directory's name is text, not expanded */
    CHECK_STR(prompt_after("cd 'RAM:$A'; A=no", "\\w"), "RAM:$A");
    CHECK_STR(prompt_after("", "\\u@\\h %n"), "amiga@amiga amiga");
    CHECK_STR(prompt_after("USER=spot HOST=a1200; export USER", "%n@%m"), "spot@a1200");
    CHECK_STR(prompt_after("", "say \"hi\" 100%% \\$ a\\"), "say \"hi\" 100% $ a\\");
    CHECK_STR(prompt_after("", "\\[\\e[1m\\]x"), "\033[1mx");
}

static void printf_builtin(void)
{
    CHECK_STR(run("printf 'a %s b\\n' x"), "a x b\n");
    CHECK_STR(run("printf '%d-%5d|%-5d|%05d\\n' 1 2 3 4"), "1-    2|3    |00004\n");
    CHECK_STR(run("printf '%x %X %o %c %%\\n' 255 255 8 hello"), "ff FF 10 h %\n");
    CHECK_STR(run("printf '%s\\n' a b c"), "a\nb\nc\n");   /* the format again while arguments remain */
    CHECK_STR(run("printf '%.3s|%5.1s|\\n' abcdef xyz"), "abc|    x|\n");
    CHECK_STR(run("printf 'x\\ty\\n'"), "x\ty\n");
    CHECK_STR(run("printf '%b|\\n' 'a\\tb'"), "a\tb|\n");
    CHECK_STR(run("printf '%s %s|\\n' a"), "a |\n");
    CHECK_STR(run("printf '\\101\\x42\\n'"), "AB\n");
    CHECK_STR(run("printf '%+d % d %i\\n' 5 5 -7"), "+5  5 -7\n");
    CHECK_STR(run("printf '%d\\n' \"'A\""), "65\n");
    CHECK_STR(run("printf '%*d|%-*s|\\n' 4 7 3 a"), "   7|a  |\n");
    CHECK_STR(run("printf '%#x %#o\\n' 255 8"), "0xff 010\n");
    CHECK_STR(run("printf '%.3d|%5.2x|%-4c|\\n' 7 10 z"), "007|   0a|z   |\n");
    CHECK_STR(run("printf '%b%s\\n' 'x\\cy' never"), "x");  /* \c in %b stops everything */
    run("printf '%d\\n' abc; echo $?");
    CHECK_STR(slot(OUT)->data, "0\n1\n");
    CHECK_STR(slot(ERR)->data, "vsh: printf: abc: invalid number\n");
    CHECK_STR(run("printf"), "");
    CHECK_INT(sh.ctx.status, 2);
}

/* V74: less's configure ended "vsh: /bin/sh: not found". /bin/sh and /bin/bash (only those two) are the
 * shell itself, as a command word, after exec, and on a #! line; $BASH is the shell's own path. The
 * recording layer shows what the OS layer is asked to start. It does what vsh.c os_run does: a file
 * that loads (here: one starting with the hunk header's magic) starts as it is, and only one that does
 * not is given to sh_script_argv. Opens and reads of the started file are counted: an ordinary
 * command must cost no open or read for its #! line (ixemul's order, library/__load_seg.c). */
static char seen[8][64];
static int seen_n;
static char watched[64];
static int watched_io;

static int fake_loads(const char *name)
{
    int i;
    for (i = 0; i < NF; i++)
        if (fs[i].used && !fs[i].is_pipe && !strcmp(fs[i].name, name))
            return fs[i].len >= 4 && !memcmp(fs[i].data, "\0\0\3\363", 4);
    return 1; /* not a file here: a command elsewhere, as the recording layer has always had them */
}

static sh_fh f_open_counted(void *os, const char *path, int mode)
{
    sh_fh fh = f_open(os, path, mode);
    if (!strcmp(path, watched))
        watched_io++;
    return fh;
}

static long f_read_counted(void *os, sh_fh fh, char *buf, long max)
{
    if (slot(fh) && !strcmp(slot(fh)->name, watched))
        watched_io++;
    return f_read(os, fh, buf, max);
}

static char last_run_q[8]; /* the per-word quoted flags the last os.run call was given */

static void record(char **argv)
{
    int i;
    for (i = 0; argv[i] && i < 8; i++)
        strcpy(seen[i], argv[i]);
    seen_n = i;
}

static long f_run_record(void *os, char **argv, const char *quoted, const sh_io *io, int wait)
{
    char **sb;
    int qi;
    (void)os;
    memset(last_run_q, 0, sizeof(last_run_q));
    for (qi = 0; qi < 8 && argv[qi]; qi++)
        last_run_q[qi] = quoted ? quoted[qi] : 0; /* what the OS layer is told per word */
    (void)io;
    if (!fake_loads(argv[0]) && (sb = sh_script_argv(&sh, argv)) != 0) {
        record(sb);
        if (sb[1] != argv[0])
            free(sb[1]);
        free(sb);
        return 0;
    }
    /* as vsh.c os_start: a foreground start of an AmigaDOS script by name is the executor's (D3) */
    if (!fake_loads(argv[0]) && wait == SH_SPAWN_FG && sh_amiga_script_file(&sh, argv))
        return SH_RUN_AMIGA_SCRIPT;
    record(argv);
    return strcmp(argv[0], "/bin/foo") ? 0 : -1;
}

static void put_file(const char *name, const char *data, int len)
{
    sh_fh f = f_open(0, name, SH_OPEN_WRITE);
    f_write(0, f, data, len);
}

static const char *started(const char *text)
{
    static char line[512];
    int i;
    fresh();
    sh.os.run = f_run_record;
    sh.os.open = f_open_counted;
    sh.os.read = f_read_counted;
    sh_set(&sh.ctx, "BASH", "VTC:vsh");
    seen_n = 0;
    put_file("RAM:s1", "#!/bin/sh\necho ok\n", 18);
    put_file("RAM:s2", "#!/bin/bash -e\necho ok\n", 22);
    put_file("RAM:s3", "#!/bin/zsh\necho ok\n", 19);
    put_file("RAM:s4", ".KEY a/m\n#!/bin/sh\necho ok\n", 27);
    put_file("RAM:s5", ";! /bin/bash -x  more\r\necho ok\n", 31);
    put_file("RAM:s6", "echo ok\n", 8);
    put_file("RAM:s7", "echo ok\n", 8);
    put_file("RAM:s8", ".key a/m\necho ok\n", 17);
    put_file("RAM:s9", "ab\0cd\n", 6);
    put_file("RAM:prog", "\0\0\3\363#!/bin/sh\n", 14);
    put_file("RAM:sh1", "#!/bin/sh\nif true; then echo bash; fi\n", 38);
    put_file("RAM:sh2", "if true; then echo plain; fi\n", 29);
    put_file("RAM:abs2", "#!/bin/sh\nif true; then echo bash; fi\n", 38);
    put_file("/tmp/opkg-ab/preinst", "#!/bin/sh\necho ok\n", 18);
    watched_io = 0;
    {
        int inc = 0;
        sh_run_text(&sh, text, &inc);
    }
    line[0] = 0;
    for (i = 0; i < seen_n; i++) {
        if (i)
            strcat(line, "|");
        strcat(line, seen[i]);
    }
    return line;
}

/* S7b-1b: the expander tells the OS layer which words had a quoted part, so `Echo "rc=$RC"` keeps its `=` */
static void a_quoted_word_reaches_the_os_layer_flagged(void)
{
    char flags[16];
    int i;
    started("RC=0; foo TO=T:t1 \"rc=$RC\" 'x y' plain");
    for (i = 0; i < seen_n; i++)
        flags[i] = last_run_q[i] ? 'Q' : '-';
    flags[i] = 0;
    CHECK_STR(flags, "--QQ-"); /* foo, TO=T:t1 bare; "rc=$RC" and 'x y' quoted; plain bare */
    started("command foo \"x=1\" y=2");
    CHECK_INT(last_run_q[0], 0);
    CHECK_INT(last_run_q[1], 1);
    CHECK_INT(last_run_q[2], 0);
}

static void a_bin_sh_and_bin_bash_are_the_shell_and_no_other_path_is(void)
{
    CHECK_STR(started("/bin/sh -c 'echo ok'"), "VTC:vsh|-c|echo ok");
    CHECK_STR(started("/bin/bash -c 'echo ok'"), "VTC:vsh|-c|echo ok");
    CHECK_STR(started("exec /bin/sh -c 'echo ok'"), "VTC:vsh|-c|echo ok");
    CHECK_STR(started("exec /bin/bash script a"), "VTC:vsh|script|a");
    CHECK_STR(started("RAM:s1 x y"), "VTC:vsh|RAM:s1|x|y");
    CHECK_STR(started("RAM:s2 x"), "VTC:vsh|-e|RAM:s2|x");
    CHECK_STR(started("RAM:s3 x"), "RAM:s3|x"); /* another interpreter: not ours */
    CHECK_STR(started("RAM:s4 x"), "VTC:vsh|RAM:s4|x");   /* a .key line first: the second line counts */
    CHECK_STR(started("RAM:s5 x"), "VTC:vsh|-x|RAM:s5|x"); /* ;! as ixemul has it; one argument word */
    /* no #! line and no S bit: POSIX ENOEXEC, a script of this shell with its arguments (the tutorial
     * and upkg-ask in PATH were "file is not executable") */
    CHECK_STR(started("RAM:s6 x y"), "VTC:vsh|RAM:s6|x|y");
    CHECK_STR(started("RAM:s7 x"), "");                   /* the S bit: an AmigaDOS script, run in the shell (D3) */
    CHECK_STR(started("RAM:s8 x"), "");                   /* a .key line: an AmigaDOS script too */
    CHECK_STR(started("RAM:s9 x"), "RAM:s9|x");           /* a NUL byte: binary, not a script */
    /* opkg's maintainer script: an absolute Unix path, no E bit (the fake has none), a #!/bin/sh line */
    CHECK_STR(started("/tmp/opkg-ab/preinst install"), "VTC:vsh|/tmp/opkg-ab/preinst|install");
    /* an ordinary executable starts with no open or read of its file by the shell */
    strcpy(watched, "RAM:prog");
    CHECK_STR(started("RAM:prog x"), "RAM:prog|x");
    CHECK_INT(watched_io, 0);
    strcpy(watched, "RAM:s1");
    CHECK_STR(started("RAM:s1 x y"), "VTC:vsh|RAM:s1|x|y");
    CHECK(watched_io > 0); /* the counter sees a script's read */
    watched[0] = 0;
    CHECK_STR(started("/bin/zsh -c x"), "/bin/zsh|-c|x");
    started("/bin/foo -c x");
    CHECK_STR(slot(ERR)->data, "vsh: /bin/foo: not found\n");
}

/* V2: "/VTC/bin/nvim" is vol:rest when the Amiga meaning has nothing */
static void a_unix_absolute_name_maps_to_its_volume(void)
{
    char out[64];
    CHECK(sh_unix_root("/VTC/nvim-test/nvim", out, sizeof(out)));
    CHECK_STR(out, "VTC:nvim-test/nvim");
    CHECK(sh_unix_root("/RAM", out, sizeof(out)));
    CHECK_STR(out, "RAM:");
    CHECK(sh_unix_root("/RAM/", out, sizeof(out)));
    CHECK_STR(out, "RAM:");
    CHECK(!sh_unix_root("/", out, sizeof(out)));      /* the parent, as AmigaDOS has it */
    CHECK(!sh_unix_root("//", out, sizeof(out)));     /* slashes only: the grandparent */
    CHECK(!sh_unix_root("c/dir", out, sizeof(out)));  /* relative */
    CHECK(!sh_unix_root("/a/very/long/name/here", out, 8)); /* does not fit */
}

/* upkg ran its postinst as "//UP-Term/pkg/upkg/info/UP-Term-nvim.postinst" (dest root "/" joined
 * to info_dir "/UP-Term/...") and vsh said "not found" (status 127) although ixemul's ls found the
 * file: ixemul collapses a leading run of slashes (__plock.c unslashify), so the Unix reading does too.
 * Which reading comes first is sh_slash_name's. */
static void a_doubled_leading_slash_is_the_same_unix_name(void)
{
    char out[64];
    CHECK(sh_unix_root("//UP-Term/pkg/upkg/info/x.postinst", out, sizeof(out)));
    CHECK_STR(out, "UP-Term:pkg/upkg/info/x.postinst");
    CHECK(sh_unix_root("///RAM/x", out, sizeof(out)));
    CHECK_STR(out, "RAM:x");
    CHECK(sh_unix_root("//RAM", out, sizeof(out)));
    CHECK_STR(out, "RAM:");
    CHECK(sh_unix_root("/RAM//x", out, sizeof(out))); /* "$DIR//x": RAM:/x is an error to AmigaDOS */
    CHECK_STR(out, "RAM:x");
}

static int volume_asked;
static int only_t(const char *name)
{
    volume_asked++;
    return !strcmp(name, "T");
}

/* Rig 8, 2026-12-19, with T: and the parent's T both there: `echo a > /T/x; ls /T/x` wrote SYS:T/x and
 * looked for T:x. In a script "/T/x" is T:x, for a file that is not there yet too. */
static void a_script_writes_slash_t_where_ls_looks(void)
{
    char out[64];
    CHECK(sh_slash_name("/T/x", 1, only_t, out, sizeof(out)) == 1);
    CHECK_STR(out, "T:x");
    CHECK(sh_slash_name("/T", 1, only_t, out, sizeof(out)) == 1);
    CHECK_STR(out, "T:");
    CHECK(sh_slash_name("//T//d/x", 1, only_t, out, sizeof(out)) == 1);
    CHECK_STR(out, "T:d/x");
    /* no such volume or assign: the Amiga meaning, in a script too */
    CHECK(sh_slash_name("/src/x", 1, only_t, out, sizeof(out)) == 0);
    CHECK_STR(out, "/src/x");
    /* the prompt keeps the parent's T, and does not read the DOS list */
    volume_asked = 0;
    CHECK(sh_slash_name("/T/x", 0, only_t, out, sizeof(out)) == 0);
    CHECK_STR(out, "/T/x");
    /* "../T" is the parent's T by its spelling; these are no volume names either */
    CHECK(sh_slash_name("../T/x", 1, only_t, out, sizeof(out)) == 0);
    CHECK_STR(out, "/T/x");
    CHECK(sh_slash_name("./T/x", 1, only_t, out, sizeof(out)) == 0);
    CHECK_STR(out, "T/x");
    CHECK(sh_slash_name("T:x", 1, only_t, out, sizeof(out)) == 0);
    CHECK_STR(out, "T:x");
    CHECK(sh_slash_name("/", 1, only_t, out, sizeof(out)) == 0);
    CHECK_STR(out, "/");
    CHECK(sh_slash_name("/dev/null", 1, only_t, out, sizeof(out)) == 0);
    CHECK_STR(out, "NIL:");
    CHECK(volume_asked == 0);
}

/* HOME is a volume root ("System:"); POSIX code writes "$HOME/.tutorial", "System:/.tutorial", which
 * AmigaDOS reads as the parent of the root and refuses ("vsh: System:/.tutest: cannot create"). */
static void a_slash_after_the_volume_colon_is_counted(void)
{
    CHECK(sh_vol_slashes("System:/x") == 1);
    CHECK(sh_vol_slashes("System://x") == 2);
    CHECK(sh_vol_slashes("System:/") == 1);
    CHECK(sh_vol_slashes("System:x") == 0);
    CHECK(sh_vol_slashes("System:") == 0);
    CHECK(sh_vol_slashes("dir/a:/b") == 0); /* the colon is past a slash: no volume */
    CHECK(sh_vol_slashes("/x") == 0);
    CHECK(sh_vol_slashes(":/x") == 0);
}

/* The console's completion names a word's directory as vsh does: "./up" on
 * the A1200 (2026-10-21) completed nothing, AmigaDOS has no "." entry. */
static void a_unix_relative_name_is_the_amiga_one(void)
{
    char out[64];
    sh_amiga_name("./", out, sizeof(out));
    CHECK(!strcmp(out, ""));
    sh_amiga_name("../src/", out, sizeof(out));
    CHECK(!strcmp(out, "/src/"));
    sh_amiga_name("./../../", out, sizeof(out));
    CHECK(!strcmp(out, "//"));
    sh_amiga_name("..", out, sizeof(out));
    CHECK(!strcmp(out, "/"));
    sh_amiga_name("/c/", out, sizeof(out)); /* the Amiga meaning stays: the parent's c */
    CHECK(!strcmp(out, "/c/"));
    sh_amiga_name("System:/Prefs/", out, sizeof(out));
    CHECK(!strcmp(out, "System:Prefs/"));
    sh_amiga_name("Work:src/", out, sizeof(out));
    CHECK(!strcmp(out, "Work:src/"));
    sh_amiga_name("", out, sizeof(out));
    CHECK(!strcmp(out, ""));
}

/* Uninstall runs dist/unstartup.sh with vsh to take Install's blocks out of
 * S:User-Startup. The Replay kept ";BEGIN UP-Term python" after an
 * Uninstall: the script it ran (an older copy in ENVARC:up-term) listed the
 * block names it knew. Every ";BEGIN UP-Term <name>" block goes, a name no
 * kit has used yet included; the user's own lines stay byte for byte. */
static void uninstall_removes_every_up_term_block(void)
{
    FILE *f = fopen("dist/unstartup.sh", "rb");
    char script[4096];
    char text[8192];
    size_t n;
    CHECK(f != NULL);
    if (!f)
        return;
    n = fread(script, 1, sizeof(script) - 1, f);
    fclose(f);
    script[n] = 0;
    snprintf(text, sizeof(text),
             "printf '%%s\\n' 'Run >NIL: amiagent TOKEN=x' ';BEGIN UP-Term' 'Assign GG: UP-Term:' ';END UP-Term'"
             " ';BEGIN UP-Term python' 'Assign Python3: UP-Term:Python3' ';END UP-Term python'"
             " ';BEGIN UP-Term future' 'C:Future' ';END UP-Term future'"
             " ';BEGIN UP-Terminal' '  spaced \\\\ line  ' >S:User-Startup\n"
             "%s\ncat <T:User-Startup.up-term\n", script);
    CHECK_STR(run(text), "Run >NIL: amiagent TOKEN=x\n;BEGIN UP-Terminal\n  spaced \\\\ line  \n");
}

/* An add-on archive's Uninstall takes out only its own block: unstartup.sh with a block name
 * (kit-split D6, "unstartup.sh python"); the other blocks, the base's included, stay. */
static void unstartup_with_a_name_removes_only_that_block(void)
{
    FILE *f = fopen("dist/unstartup.sh", "rb");
    char script[4096];
    char text[8192];
    size_t n;
    CHECK(f != NULL);
    if (!f)
        return;
    n = fread(script, 1, sizeof(script) - 1, f);
    fclose(f);
    script[n] = 0;
    snprintf(text, sizeof(text),
             "printf '%%s\\n' ';BEGIN UP-Term assign' 'Assign UP-Term: SYS:UP-Term' ';END UP-Term assign'"
             " ';BEGIN UP-Term python' 'Assign Python3: UP-Term:Python3' ';END UP-Term python'"
             " ';BEGIN UP-Term pythonic' 'C:Other' ';END UP-Term pythonic' 'user line' >S:User-Startup\n"
             "set -- python\n%s\ncat <T:User-Startup.up-term\n", script);
    CHECK_STR(run(text), ";BEGIN UP-Term assign\nAssign UP-Term: SYS:UP-Term\n;END UP-Term assign\n"
                         ";BEGIN UP-Term pythonic\nC:Other\n;END UP-Term pythonic\nuser line\n");
}

/* Install's upkg Alias: a ";BEGIN UP-Term upkg" block in S:Shell-Startup (dist/install.dos, the unix
 * part, which a base Install and an Update both run). The block is written once (a second run finds it),
 * and Uninstall's unstartup.sh with a second argument strips it from S:Shell-Startup into its own output
 * file, user lines byte for byte. The install.dos lines are run here as sh with Search/Echo shimmed. */
static void the_upkg_alias_block_in_shell_startup_is_written_once_and_removed(void)
{
    FILE *f = fopen("dist/unstartup.sh", "rb");
    char script[4096];
    char text[8192];
    size_t n;
    CHECK(f != NULL);
    if (!f)
        return;
    n = fread(script, 1, sizeof(script) - 1, f);
    fclose(f);
    script[n] = 0;
    /* install: the same three Echo lines as install.dos, guarded by the same Search; run twice */
    snprintf(text, sizeof(text),
             "printf '%%s\\n' 'Alias ll list' >S:Shell-Startup\n"
             "w() { f=0; while read -r l; do case \"$l\" in ';BEGIN UP-Term upkg') f=1 ;; esac; done <S:Shell-Startup;"
             " if [ $f = 0 ]; then"
             " printf '%%s\\n' ';BEGIN UP-Term upkg' 'Alias upkg UP-Term:bin/upkg []' ';END UP-Term upkg' >>S:Shell-Startup; fi; }\n"
             "w; w; n=0; while read -r l; do case \"$l\" in ';BEGIN UP-Term upkg') n=$((n+1)) ;; esac; done <S:Shell-Startup; echo blocks=$n\n"
             "set -- '' S:Shell-Startup\n%s\ncat <T:Shell-Startup.up-term\n", script);
    CHECK_STR(run(text), "blocks=1\nAlias ll list\n");
}

/* A stand-alone archive (Python3.lha) writes ";BEGIN Python3" without UP-Term in the name: with its name
 * unstartup.sh takes out that block only (an older base copy without this rule leaves it, and the
 * archive's Uninstall notices); with no name the base's Uninstall leaves it alone. */
static void unstartup_takes_a_stand_alone_block_by_its_name_only(void)
{
    FILE *f = fopen("dist/unstartup.sh", "rb");
    char script[4096];
    char text[8192];
    size_t n;
    CHECK(f != NULL);
    if (!f)
        return;
    n = fread(script, 1, sizeof(script) - 1, f);
    fclose(f);
    script[n] = 0;
    snprintf(text, sizeof(text),
             "printf '%%s\\n' ';BEGIN UP-Term assign' 'Assign UP-Term: SYS:UP-Term' ';END UP-Term assign'"
             " ';BEGIN Python3' 'If EXISTS SYS:Python3' '  Assign Python3: SYS:Python3' 'EndIf' ';END Python3'"
             " ';BEGIN Python33' 'C:Other' ';END Python33' 'user line' >S:User-Startup\n"
             "set -- Python3\n%s\ncat <T:User-Startup.up-term\n", script);
    CHECK_STR(run(text), ";BEGIN UP-Term assign\nAssign UP-Term: SYS:UP-Term\n;END UP-Term assign\n"
                         ";BEGIN Python33\nC:Other\n;END Python33\nuser line\n");
    snprintf(text, sizeof(text),
             "printf '%%s\\n' ';BEGIN UP-Term assign' 'Assign UP-Term: SYS:UP-Term' ';END UP-Term assign'"
             " ';BEGIN Python3' 'Assign Python3: SYS:Python3' ';END Python3' 'user line' >S:User-Startup\n"
             "%s\ncat <T:User-Startup.up-term\n", script);
    CHECK_STR(run(text), ";BEGIN Python3\nAssign Python3: SYS:Python3\n;END Python3\nuser line\n");
}

/* UPConsole refuses CON ON while another console replacement serves CON: (DD21), so Install turns
 * that replacement's Mount lines in S:User-Startup off (dist/takecon.sh: ";UP-Term off: <line>",
 * listed in T:UPTCONOFF) and its boot block serves CON: from the next boot (the A1200: KingCON,
 * 2026-10-20). A second run keeps them off and lists them again; Uninstall (unstartup.sh, no
 * name) turns them back on byte for byte, a named run leaves them off. */
static void takecon_turns_another_console_off_and_unstartup_back_on(void)
{
    const char *names[2] = { "dist/takecon.sh", "dist/unstartup.sh" };
    const char *input =
        "printf '%s\\n' 'Mount CON: from DEVS:KingCON-mountlist' 'Mount RAW: from DEVS:KingCON-mountlist'"
        " 'mount >NIL: con: from x' 'Mount VNC: from y' '; Mount CON: noted' 'C:Mount CON: from z'"
        " '  spaced \\\\ line  ' 'Assign CON: DISMOUNT' 'c:assign raw: dismount' 'Assign CON: SYS:x'"
        " 'Assign FOO: DISMOUNT' >S:User-Startup\n";
    char script[2][4096];
    char text[12288];
    int i;
    for (i = 0; i < 2; i++) {
        FILE *f = fopen(names[i], "rb");
        size_t n;
        CHECK(f != NULL);
        if (!f)
            return;
        n = fread(script[i], 1, sizeof(script[i]) - 1, f);
        fclose(f);
        script[i][n] = 0;
    }
    snprintf(text, sizeof(text), "%s%s\ncat <T:User-Startup.up-term\n", input, script[0]);
    CHECK_STR(run(text), ";UP-Term off: Mount CON: from DEVS:KingCON-mountlist\n"
                         ";UP-Term off: Mount RAW: from DEVS:KingCON-mountlist\n"
                         ";UP-Term off: mount >NIL: con: from x\nMount VNC: from y\n; Mount CON: noted\n"
                         ";UP-Term off: C:Mount CON: from z\n  spaced \\\\ line  \n"
                         ";UP-Term off: Assign CON: DISMOUNT\n;UP-Term off: c:assign raw: dismount\n"
                         "Assign CON: SYS:x\nAssign FOO: DISMOUNT\n");
    snprintf(text, sizeof(text), "%s%s\ncat <T:UPTCONOFF\n", input, script[0]);
    CHECK_STR(run(text), "Mount CON: from DEVS:KingCON-mountlist\nMount RAW: from DEVS:KingCON-mountlist\n"
                         "mount >NIL: con: from x\nC:Mount CON: from z\nAssign CON: DISMOUNT\n"
                         "c:assign raw: dismount\n");
    snprintf(text, sizeof(text),
             "printf '%%s\\n' ';UP-Term off: Mount CON: from k' 'user line' ';BEGIN UP-Term console'"
             " 'C:UPConsole >NIL: CON ON' ';END UP-Term console' >S:User-Startup\n"
             ": >T:UPTCONOFF\n%s\ncat <T:UPTCONOFF\necho ==\n%s\ncat <T:User-Startup.up-term\necho ==\n"
             "set -- console\n%s\ncat <T:User-Startup.up-term\n", script[0], script[1], script[1]);
    CHECK_STR(run(text), "Mount CON: from k\n==\nMount CON: from k\nuser line\n==\n"
                         ";UP-Term off: Mount CON: from k\nuser line\n");
}

/* eval, exec, trap, local, getopts, umask (plan unix-tool-ports row 0.6) */
static const char *errs(void)
{
    return slot(ERR)->data;
}

static void eval_builtin(void)
{
    CHECK_STR(run("eval echo hi there"), "hi there\n");
    CHECK_STR(run("v=A; n=v; eval \"echo \\$$n\""), "A\n");
    CHECK_STR(run("eval 'x=5; echo $x'; echo $x"), "5\n5\n");
    CHECK_STR(run("eval; echo $?"), "0\n");
    CHECK_STR(run("eval fail 4; echo $?"), "4\n");
    CHECK_STR(run("eval 'if true; then' ; echo $?"), "2\n");
    CHECK_STR(errs(), "vsh: eval: unexpected end of input\n");
    CHECK_STR(run("eval 'echo ('; echo $?"), "2\n");
    CHECK_INT(strncmp(errs(), "vsh: eval: ", 11), 0);
    CHECK_STR(run("f() { eval 'return 3'; echo not; }; f; echo $?"), "3\n");
}

static void exec_builtin(void)
{
    int inc_unused = 0;
    CHECK_STR(run("exec echo bye; echo never"), "bye\n");
    CHECK_INT(sh.exiting, 1);
    CHECK_INT(sh.exit_status, 0);
    run("exec fail 6; echo never");
    CHECK_INT(sh.exiting, 1);
    CHECK_INT(sh.exit_status, 6);
    CHECK_STR(run("exec cat <<x\nfrom exec\nx\necho never"), "from exec\n");
    /* bash: exec of a missing command ends a shell that is not interactive with 127 (posix mode or not) */
    CHECK_STR(run("exec nosuchcmd; echo never"), "");
    CHECK_STR(errs(), "vsh: nosuchcmd: not found\n");
    CHECK_INT(sh.exiting, 1);
    CHECK_INT(sh.exit_status, 127);
    /* shopt execfail, an interactive shell and a subshell go on */
    CHECK_STR(run("shopt -s execfail; exec nosuchcmd; echo still $?"), "still 127\n");
    CHECK_INT(sh.exiting, 0);
    CHECK_STR(run("(exec nosuchcmd); echo sub $?"), "sub 127\n");
    CHECK_INT(sh.exiting, 0);
    run("");
    sh.opts |= SO_INTERACTIVE;
    sh_run_text(&sh, "exec nosuchcmd; echo still $?", &inc_unused);
    CHECK_STR(slot(OUT)->data, "still 127\n");
    CHECK_INT(sh.exiting, 0);
    CHECK_STR(run("exec; echo plain $?"), "plain 0\n");
    CHECK_STR(run("(exec echo sub); echo after"), "sub\nafter\n");
}

static void trap_builtin(void)
{
    int inc = 0;
    CHECK_STR(run("trap 'echo bye' EXIT; echo body"), "body\n"); /* the shell runs it where it ends */
    fresh();
    sh_run_text(&sh, "trap 'echo bye' EXIT; echo body", &inc);
    sh_exit_trap(&sh);
    CHECK_STR(slot(OUT)->data, "body\nbye\n");
    sh_exit_trap(&sh);       /* once */
    CHECK_STR(slot(OUT)->data, "body\nbye\n");
    /* after exit the status is the exit's, the trap does not change it */
    fresh();
    sh_run_text(&sh, "trap 'echo t; fail 9' EXIT; exit 3", &inc);
    sh_exit_trap(&sh);
    CHECK_STR(slot(OUT)->data, "t\n");
    CHECK_INT(sh.exiting, 1);
    CHECK_INT(sh.exit_status, 3);
    /* ... unless the trap calls exit itself */
    fresh();
    sh_run_text(&sh, "trap 'exit 7' 0; exit 3", &inc);
    sh_exit_trap(&sh);
    CHECK_INT(sh.exit_status, 7);
    /* a subshell runs its own EXIT trap and does not inherit the parent's */
    CHECK_STR(run("trap 'echo parent' EXIT; (echo in); (trap 'echo child' EXIT; echo c)"), "in\nc\nchild\n");
    /* listing, resetting, ignoring */
    CHECK_STR(run("trap 'echo a b' INT; trap '' TERM; trap"), "trap -- 'echo a b' SIGINT\ntrap -- '' SIGTERM\n");
    CHECK_STR(run("trap 'echo x' INT; trap - INT; trap"), "");
    CHECK_STR(run("trap 'echo x' SIGINT 2; trap 2; trap"), "");
    /* Ctrl-C runs the INT trap and the script goes on; without a trap it unwinds */
    fresh();
    sh.os.interrupted = f_interrupted;
    intr_after = 20;
    sh_run_text(&sh, "trap 'echo caught' INT; i=0; while [ $i -lt 40 ]; do i=$((i+1)); done; echo done $i", &inc);
    CHECK_STR(slot(OUT)->data, "caught\ndone 40\n");
    fresh();
    sh.os.interrupted = f_interrupted;
    intr_after = 20;
    sh_run_text(&sh, "trap '' INT; i=0; while [ $i -lt 40 ]; do i=$((i+1)); done; echo done $i", &inc);
    CHECK_STR(slot(OUT)->data, "done 40\n");
    fresh();
    sh.os.interrupted = f_interrupted;
    intr_after = 20;
    sh_run_text(&sh, "trap - INT; i=0; while [ $i -lt 40 ]; do i=$((i+1)); done; echo done $i", &inc);
    CHECK_STR(slot(OUT)->data, "");
    CHECK_INT(sh.ctx.status, 130);
    /* QUIT (the Amiga's break bit E, which kill -s QUIT sends) runs its trap; without one a script ends
     * with 131. It never arrived: vsh polled Ctrl-C only (rig 2, tools/rig/trapsig_rig.py) */
    fresh();
    sh.os.interrupted = f_interrupted;
    intr_sig = 3;
    intr_after = 20;
    sh_run_text(&sh, "trap 'echo quit' QUIT; i=0; while [ $i -lt 40 ]; do i=$((i+1)); done; echo done $i", &inc);
    CHECK_STR(slot(OUT)->data, "quit\ndone 40\n");
    fresh();
    sh.os.interrupted = f_interrupted;
    intr_after = 20;
    sh.exiting = 0;
    sh_run_text(&sh, "trap - QUIT; i=0; while [ $i -lt 40 ]; do i=$((i+1)); done; echo done $i", &inc);
    CHECK_STR(slot(OUT)->data, "");
    CHECK_INT(sh.exiting, 1);
    CHECK_INT((int)sh.exit_status, 131);
    sh.exiting = 0;
    sh.exit_status = 0;
    /* TERM (the Amiga's Ctrl-D break, owner 2026-10-29) runs its trap; without one a script ends with
     * 143. Before, vsh never polled break bit D: no sender reached a native vsh's TERM trap */
    fresh();
    sh.os.interrupted = f_interrupted;
    intr_sig = 15;
    intr_after = 20;
    sh_run_text(&sh, "trap 'echo term' TERM; i=0; while [ $i -lt 40 ]; do i=$((i+1)); done; echo done $i", &inc);
    CHECK_STR(slot(OUT)->data, "term\ndone 40\n");
    fresh();
    sh.os.interrupted = f_interrupted;
    intr_after = 20;
    sh.exiting = 0;
    sh_run_text(&sh, "i=0; while [ $i -lt 40 ]; do i=$((i+1)); done; echo done $i", &inc);
    CHECK_STR(slot(OUT)->data, "");
    CHECK_INT(sh.exiting, 1);
    CHECK_INT((int)sh.exit_status, 143);
    sh.exiting = 0;
    sh.exit_status = 0;
    intr_sig = 2;
    intr_after = 0;
    /* TERM arrives from the OS layer */
    fresh();
    CHECK_INT(sh_trap_signal(&sh, 15), 0);
    sh_run_text(&sh, "trap 'echo term' TERM", &inc);
    CHECK_INT(sh_trap_signal(&sh, 15), 1);
    CHECK_STR(slot(OUT)->data, "term\n");
    CHECK_INT(sh_trap_signal(&sh, 2), 0);
    /* errors */
    run("trap 'echo x' NOSUCH; echo $?");
    CHECK_STR(slot(OUT)->data, "1\n");
    CHECK_STR(errs(), "vsh: NOSUCH: invalid signal specification\n");
    run("trap 'echo x'; echo $?");
    CHECK_STR(slot(OUT)->data, "2\n");
    CHECK_STR(errs(), "vsh: trap: usage: trap [action] signal ...\n");
}

static void local_builtin(void)
{
    CHECK_STR(run("x=out; f() { local x=in; echo $x; }; f; echo $x"), "in\nout\n");
    CHECK_STR(run("f() { local x; echo [$x]; x=set; }; x=out; f; echo $x"), "[]\nout\n");
    CHECK_STR(run("f() { local y=1; }; f; echo [$y]"), "[]\n");
    CHECK_STR(run("f() { local x=f; g; echo $x; }; g() { local x=g; echo $x; }; x=top; f; echo $x"), "g\nf\ntop\n");
    CHECK_STR(run("f() { local a=1 b=2; echo $a$b; }; f"), "12\n");
    CHECK_STR(run("f() { local x=1; return 4; }; x=o; f; echo $? $x"), "4 o\n");
    CHECK_STR(run("f() { local x=1; x=2; }; x=o; f; f; echo $x"), "o\n");
    CHECK_STR(run("f() { local x=1; (echo $x); }; f"), "1\n");
    run("local x=1; echo $?");
    CHECK_STR(slot(OUT)->data, "1\n");
    CHECK_STR(errs(), "vsh: local: can only be used in a function\n");
    run("f() { local =1; echo $?; }; f");
    CHECK_STR(errs(), "vsh: =1: not a valid identifier\n");
}

static void getopts_builtin(void)
{
    const char *loop = "while getopts ab:c o; do echo \"o=$o arg=$OPTARG ind=$OPTIND\"; done; shift $((OPTIND-1)); echo \"rest=$*\"";
    char text[512];
    snprintf(text, sizeof(text), "set -- -a -b val file; %s", loop);
    CHECK_STR(run(text), "o=a arg= ind=2\no=b arg=val ind=4\nrest=file\n");
    snprintf(text, sizeof(text), "set -- -abval -c x y; %s", loop);
    CHECK_STR(run(text), "o=a arg= ind=1\no=b arg=val ind=2\no=c arg= ind=3\nrest=x y\n");
    snprintf(text, sizeof(text), "set -- -ac -- -a; %s", loop);
    CHECK_STR(run(text), "o=a arg= ind=1\no=c arg= ind=2\nrest=-a\n");
    CHECK_STR(run("getopts a o -a x; echo $o $OPTIND $?; getopts a o -a x; echo $o $OPTIND $?"), "a 2 0\n? 2 1\n");
    /* explicit arguments, the positional ones left alone */
    CHECK_STR(run("set -- keep; getopts a o -a; echo $o $1"), "a keep\n");
    /* a script resets OPTIND to scan again */
    CHECK_STR(run("getopts a o -a; getopts a o -a; OPTIND=1; getopts a o -a; echo $o $OPTIND"), "a 2\n");
    /* errors: illegal option, missing argument -- loud and silent */
    CHECK_STR(run("getopts a o -z; echo $o [$OPTARG] $?"), "? [] 0\n");
    CHECK_STR(errs(), "vsh: getopts: illegal option -- z\n");
    CHECK_STR(run("getopts :a o -z; echo $o [$OPTARG]"), "? [z]\n");
    CHECK_STR(errs(), "");
    CHECK_STR(run("getopts b: o -b; echo $o [$OPTARG] $OPTIND"), "? [] 2\n");
    CHECK_STR(errs(), "vsh: getopts: option requires an argument -- b\n");
    CHECK_STR(run("getopts :b: o -b; echo $o [$OPTARG] $OPTIND"), ": [b] 2\n");
    CHECK_STR(run("getopts a; echo $?"), "2\n");
    CHECK_STR(errs(), "vsh: getopts: usage: getopts optstring name [arg ...]\n");
    CHECK_STR(run("getopts a o plain; echo $o $OPTIND $?"), "? 1 1\n");
}

/* type is an alias of which; a command prints the file $PATH resolves it to */
static void which_type(void)
{
    /* every run() starts a fresh shell and file system: the files and $PATH come first */
#define WT "echo x > gg:bin/tool; echo x > c:other; PATH=/c:/gg/bin:/nowhere; "
    CHECK_STR(run("type echo; type nosuch; echo $?"), "echo is a shell builtin\n1\n");
    CHECK_STR(errs(), "vsh: nosuch: not found\n");
    CHECK_STR(run("f() { :; }; type f"), "f is a function\nf () \n{ \n    :\n}\n");
    CHECK_STR(run(WT "which tool; type tool; echo $?"), "gg:bin/tool\ntool is gg:bin/tool\n0\n");
    CHECK_STR(run(WT "which nosuch tool; echo $?"), "gg:bin/tool\n1\n");   /* quiet, status 1 */
    CHECK_STR(errs(), "");
    CHECK_STR(run(WT "which other"), "c:other\n");      /* /c in $PATH */
    CHECK_STR(run(WT "echo x > C:more; PATH=/gg/bin; which more"), "C:more\n");   /* C: when $PATH has none */
    CHECK_STR(run(WT "which gg:bin/tool"), "gg:bin/tool\n");   /* a path as given */
    CHECK_STR(run(WT "which gg:bin/nosuch; echo $?"), "1\n");
    CHECK_STR(run(WT "echo x > tool; which tool"), "tool\n");  /* the current directory comes first */
#undef WT
}

static void umask_builtin(void)
{
    CHECK_STR(run("umask"), "0022\n");
    CHECK_STR(run("umask 077; umask; umask -S"), "0077\nu=rwx,g=,o=\n");
    CHECK_STR(run("umask 7; umask"), "0007\n");
    CHECK_STR(run("umask -S"), "u=rwx,g=rx,o=rx\n");
    CHECK_STR(run("umask 077; (umask 0; umask); umask"), "0000\n0077\n");
    CHECK_STR(run("umask 077; (umask)"), "0077\n");   /* a subshell starts with the shell's mask */
    run("umask 089; echo $?");
    CHECK_STR(slot(OUT)->data, "1\n");
    CHECK_STR(errs(), "vsh: umask: not an octal mask\n");
    run("umask 1000; echo $?");
    CHECK_STR(errs(), "vsh: umask: mask out of range (000 to 777)\n");
    run("umask 0777; umask 1 2");
    CHECK_STR(errs(), "vsh: umask: too many arguments\n");
    run("umask -S 022");
    CHECK_STR(errs(), "vsh: umask: -S only prints the mask\n");
    /* the OS layer is told, so the commands it starts get the mask */
    fresh();
    sh.os.umask = f_umask;
    last_umask = -1;
    sh_run_text(&sh, "umask 027", 0);
    CHECK_INT(last_umask, 027);
    sh.os.umask = 0;
}

/* rig posix/function_name and 35 other probes: "$BASH -c ..." said "vsh: bash: not found" on the Amiga,
 * where no command bash exists outside the interactive vshrc alias. $BASH is the shell's own path. */
static char *f_realpath(void *os, const char *path)
{
    char *r = (char *)malloc(strlen(path) + 8);
    (void)os;
    if (r) {
        strcpy(r, "Work:x/");
        strcat(r, strchr(path, ':') ? strchr(path, ':') + 1 : path);
    }
    return r;
}

static void dollar_BASH_names_the_running_shell_so_BASH_dash_c_runs_vsh(void)
{
    char a0[] = "VTC:vsh", a1[] = "-c", a2[] = "true", n0[] = "nosuchvsh";
    char *argv[4], *argn[4];
    sh_invoke_info inf;
    argv[0] = a0, argv[1] = a1, argv[2] = a2, argv[3] = 0;
    argn[0] = n0, argn[1] = a1, argn[2] = a2, argn[3] = 0;
    fresh();
    sh.os.realpath = f_realpath;
    sh_invoke(&sh, 3, argv, 0, &inf);
    CHECK_STR(sh_get(&sh.ctx, "BASH"), "Work:x/vsh");
    /* a bare name PATH does not find stays as it was given (not "bash", which names no program) */
    fresh();
    sh.os.realpath = f_realpath;
    sh_invoke(&sh, 3, argn, 0, &inf);
    CHECK_STR(sh_get(&sh.ctx, "BASH"), "nosuchvsh");
}

/* V94 (pty probes): bash -i on a terminal has job control on, so $- shows m; on a pipe it does not */
static void an_interactive_shell_on_a_terminal_shows_monitor_in_dollar_dash(void)
{
    char a0[] = "vsh", a1[] = "-i";
    char *argv[3];
    sh_invoke_info inf;
    argv[0] = a0, argv[1] = a1, argv[2] = 0;
    fresh();
    sh_invoke(&sh, 2, argv, 1, &inf);
    CHECK_INT(strchr(sh.flagbuf, 'm') != 0, 1);
    sh_run_text(&sh, "set +m", 0);
    CHECK_INT(strchr(sh.flagbuf, 'm') == 0, 1);
    sh_run_text(&sh, "set -o monitor", 0);
    CHECK_INT(strchr(sh.flagbuf, 'm') != 0, 1);
    sh_run_text(&sh, "set +m", 0);
    fresh();
    sh_invoke(&sh, 2, argv, 0, &inf); /* -i reading a pipe */
    CHECK_INT(strchr(sh.flagbuf, 'm') == 0, 1);
}

/* EndCLI and EndShell are AmigaDOS Shell internals with no file in C:, so they are builtins that end the shell like
 * exit; AmigaDOS names ignore case, so those two (and only those) match in any case. */
static void endcli_and_endshell_end_the_shell_like_exit(void)
{
    int inc = 0;
    sh_run_text(&sh, "endcli", &inc);
    CHECK_INT(sh.exiting, 1);
    fresh();
    sh_run_text(&sh, "EndCLI", &inc);
    CHECK_INT(sh.exiting, 1);
    fresh();
    sh_run_text(&sh, "endshell", &inc);
    CHECK_INT(sh.exiting, 1);
    fresh();
    sh_run_text(&sh, "ENDSHELL 3", &inc);
    CHECK_INT(sh.exiting, 1);
    CHECK_INT(sh.exit_status, 3);
    fresh();
    run("Echo x");
    CHECK_INT(sh.exiting, 0);
    CHECK_STR(slot(ERR)->data, "vsh: Echo: not found\n");
    CHECK_INT(sh.ctx.status, 127);
}

/* Why explains THIS shell's last failure from the secondary result kept beside $?: a failing command then why
 * prints the system's text for it (the sentinel: f_fault ran); after a success, or a failure that left none, it says
 * no return code was set; the name matches in any case. */
static void why_explains_the_last_failure_of_this_shell(void)
{
    run("fail");
    CHECK_INT(sh.ctx.fault, 205);
    CHECK_STR(run("fail; why"), "Last command failed because object not found\n");
    CHECK_INT(fault_calls, 1);
    CHECK_INT(sh.ctx.status, 0);
    CHECK_STR(run("echo hi; why"), "hi\nThe last command did not set a return code\n");
    CHECK_INT(fault_calls, 0);
    CHECK_STR(run("fail; echo hi; WHY"), "hi\nThe last command did not set a return code\n");
    CHECK_STR(run("fail; false; Why"), "The last command did not set a return code\n");
}

/* AMIGA-IN-VSH small built-ins: SetEnv, UnsetEnv, GetEnv (the ENV: store behind $name), Fault (the os.fault text),
 * Prompt (PS1), Ask (5 on yes), Amiga-form alias and the Echo keywords. Every name matches in any case; the bash
 * forms (alias n=v, echo -n/-e, a plain echo of the same words) are unchanged. */
static int f_setenv(void *os, const char *name, const char *value)
{
    (void)os;
    if (strlen(name) >= sizeof(sysenv_name) || (value && strlen(value) >= sizeof(sysenv_val)))
        return 0;
    if (value) {
        strcpy(sysenv_name, name);
        strcpy(sysenv_val, value);
    } else if (!strcmp(name, sysenv_name)) {
        sysenv_name[0] = 0;
        sysenv_val[0] = 0;
    }
    return 1;
}

static void setenv_unsetenv_getenv_use_the_system_store(void)
{
    int inc = 0;
    sysenv_name[0] = sysenv_val[0] = 0;
    run("");
    sh.os.getenv = f_getenv;
    sh.os.setenv = f_setenv;
    sh_run_text(&sh, "setenv MYVAR two words; echo \"[$MYVAR]\"; getenv MYVAR; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "[two words]\ntwo words\nrc0\n");
    CHECK_STR(sysenv_val, "two words");
    sh_run_text(&sh, "SETENV MYVAR x; GetEnv MYVAR", &inc);
    CHECK_STR(sysenv_val, "x");
    sh_run_text(&sh, "unset MYVAR; echo \"a[$MYVAR]\"; setenv MYVAR back; echo \"b[$MYVAR]\"", &inc);
    CHECK_INT(strstr(slot(OUT)->data, "a[]\nb[back]\n") != 0, 1);
    sh_run_text(&sh, "echo \"c[$MYVAR]\"; UnsetEnv MYVAR; echo \"d[$MYVAR]\"; getenv MYVAR; echo rc$?", &inc);
    CHECK_INT(sysenv_name[0], 0);
    CHECK_INT(strstr(slot(OUT)->data, "c[back]\nd[]\nrc5\n") != 0, 1);
    /* no store: refused with 20 */
    sh.os.setenv = 0;
    sh_run_text(&sh, "setenv Q 1; echo rc$?", &inc);
    CHECK_INT(strstr(slot(OUT)->data, "rc20\n") != 0, 1);
    sh.os.getenv = 0;
    sh.os.setenv = 0;
    sysenv_asked = 0;
    sysenv_name[0] = sysenv_val[0] = 0;
}

static void fault_prompt_ask_alias_and_echo_keywords(void)
{
    CHECK_STR(run("fault 205; Fault 9999"), "Fault 205: object not found\nFault 9999: Unknown error\n");
    CHECK_INT(fault_calls, 2);
    CHECK_STR(run("prompt \"%N.%S> \"; echo \"$PS1\""), "1.\\w> \n");
    CHECK_STR(run("PROMPT 'x %R %% y'; echo \"$PS1\""), "x $? % y\n");
    CHECK_STR(run("prompt; echo \"$PS1\""), "1.\\w> \n");
    CHECK_STR(run("echo y | ask 'go? '; echo \" rc$?\""), "go?  rc5\n");
    CHECK_STR(run("echo n | Ask 'go? '; echo \" rc$?\""), "go?  rc0\n");
    /* alias: the Amiga form defines, the bash forms are unchanged */
    CHECK_STR(run("alias ll ls -l; alias ll"), "ll=ls -l\n");
    CHECK_STR(run("alias ll=\"ls -l\"; alias ll"), "ll=ls -l\n");
    CHECK_STR(run("alias a=b; alias c=d; alias a c"), "a=b\nc=d\n");
    /* echo: the keywords only as trailing words after text */
    CHECK_STR(run("echo hello NOLINE; echo !"), "hello!\n");
    CHECK_STR(run("echo abcdef FIRST 1 LEN 3"), "bcd\n");
    CHECK_STR(run("echo abcdef len 2 first 4 noline; echo"), "ef\n");
    CHECK_STR(run("echo noline"), "noline\n");
    CHECK_STR(run("echo first 1"), "first 1\n");
    CHECK_STR(run("echo -n a; echo b"), "ab\n");
    CHECK_STR(run("echo -e 'a\\tb' len 1"), "a\tb len 1\n");
}

/* AMIGA-IN-VSH Path and Run. `path` is a built-in on vsh's own $PATH (no C:Path call): show, add, remove, reset, the
 * keyword first or last (AmigaDOS puts ADD after the dirs), any case. `run cmd` is `cmd &`. A bash PATH=... and a
 * plain `cmd &` are unchanged. */
static long cli_asked;
static long f_cli_num(void *os, long job)
{
    (void)os;
    cli_asked++;
    return 3 + job * 0;
}

/* R27: AmigaDOS 3.2 Run prints `[CLI n]` (the new process's CLI number) on the shell's own output; the command's
 * >file does not get it, `cmd &` prints none, and an OS layer with no number prints none. */
static const char *run_cli(const char *text, int with_num)
{
    int inc = 0;
    fresh();
    sh.os.cli_num = with_num ? f_cli_num : 0;
    sh_run_text(&sh, text, &inc);
    return slot(OUT)->data;
}

static void run_prints_the_cli_banner(void)
{
    cli_asked = 0;
    CHECK_STR(run_cli("Run args a", 1), "[CLI 3]\n");
    CHECK_INT(cli_asked, 1);                 /* the banner came from the OS layer's number */
    CHECK_STR(run_cli("args a &", 1), "");
    CHECK_INT(cli_asked, 1);
    CHECK_STR(run_cli("run args a >RAM:r27out", 1), "[CLI 3]\n");
    CHECK_STR(run_cli("Run args a", 0), "");
}

/* S7c-6 VSH-TYPE-CLASH: `type` with an argument that names a file runs the external Type with every
 * argument unchanged; bare names and bash flags stay bash type. */
static void type_with_a_file_runs_external_type(void)
{
    CHECK_STR(run("type RAM:s.txt"), "<Type><RAM:s.txt>\n");
    CHECK_STR(run("echo x > loc.txt; type loc.txt"), "<Type><loc.txt>\n");
    CHECK_STR(run("type -t echo RAM:s.txt"), "<Type><-t><echo><RAM:s.txt>\n");
    CHECK_STR(run("type -t echo"), "builtin\n");
    CHECK_STR(run("type -t : eval"), "builtin\nbuiltin\n");
    CHECK_STR(run("which echo"), "echo is a shell builtin\n");
    CHECK_STR(run("which RAM:s.txt; echo rc$?"), "rc1\n");
}

static void path_and_run_are_amiga_forms_of_path_and_background(void)
{
    CHECK_STR(run("PATH=/a:/b; path"), "/a\n/b\n");
    CHECK_STR(run("PATH=/a:/b; PATH show"), "/a\n/b\n");
    CHECK_STR(run("PATH=/a:/b; path /c add; echo $PATH"), "/a:/b:/c\n");
    CHECK_STR(run("PATH=/a; path ADD /c /a /d; echo $PATH"), "/a:/c:/d\n");   /* duplicates skipped */
    CHECK_STR(run("PATH=/a:/b:/c; path /b remove; echo $PATH"), "/a:/c\n");
    CHECK_STR(run("PATH=/a:/b:/c; Path Remove /a /c; echo $PATH"), "/b\n");
    CHECK_STR(run("PATH=/a; path reset; echo $PATH"), "/UP-Term/bin:/UP-Term/Python3/bin:/SYS/Python3/bin:/UP-Term/nvim/bin:/gg/bin:/c\n");
    CHECK_STR(run("PATH=/a; path reset /x; echo $PATH"), "/UP-Term/bin:/UP-Term/Python3/bin:/SYS/Python3/bin:/UP-Term/nvim/bin:/gg/bin:/c:/x\n");
    CHECK_STR(run("PATH=/p:/q; echo $PATH"), "/p:/q\n");   /* the bash assignment stands */
    /* run cmd args is cmd args & : a background job, notified like one */
    run("run args a b");
    CHECK_INT(last_wait[0], SH_SPAWN_BG);
    sh_notify(&sh);
    CHECK_STR(slot(ERR)->data, "[1]+  Done                       args a b\n");
    run("RUN fail 3");
    sh_notify(&sh);
    CHECK_STR(slot(ERR)->data, "[1]+  Exit 3                     fail 3\n");
    run("ls &");   /* the bash form is the same job */
    CHECK_INT(last_wait[0], SH_SPAWN_BG);
    CHECK_STR(run("run() { echo mine; }; run x"), "mine\n");   /* a function of that name wins */
}

/* VSH-AMIGA-SCRIPT-MODE S1: execute FILE runs an AmigaDOS script line by line in the shell. */
static void amiscr_put(const char *name, const char *text)
{
    sh_fh fh = f_open(0, name, SH_OPEN_WRITE);
    f_write(0, fh, text, (long)strlen(text));
    f_close(0, fh);
}

static void execute_runs_lines_literally(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:s",
             "; a comment line\n"
             "\n"
             "args #?.info \"a*\"b\" tail\n"
             "args hi >RAM:o\n"
             "cat <RAM:o\n"
             "args $x *$x \"v=$x\" ; trailing comment\n"
             "args \"\" 'q'\n"
             "f\n");
    sh_run_text(&sh, "x=5; f() { echo fn; }; execute RAM:s; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "<#?.info><a\"b><tail>\n<hi>\n<5><$x><v=5>\n<><'q'>\nfn\nrc0\n");
    /* the keyword is case-insensitive, like AmigaDOS names */
    sh_run_text(&sh, "EXECUTE RAM:s", &inc);
    CHECK_INT(strstr(slot(OUT)->data, "fn\nrc0\n<#?.info>") != 0, 1);
    /* a function named execute wins; C:Execute spelled with its path is not the builtin word */
    sh_run_text(&sh, "execute() { echo func; }; execute RAM:s", &inc);
    CHECK_INT(strstr(slot(OUT)->data, "func\n") != 0, 1);
    CHECK_STR(run("c:execute RAM:s; echo rc$?"), "rc127\n");
    /* the last command's status is the script's; a missing file is an error */
    run("");
    amiscr_put("RAM:t", "fail 3\n");
    sh_run_text(&sh, "execute RAM:t; echo rc$?; execute RAM:nope; echo rc$?", &inc);
    CHECK_INT(strstr(slot(OUT)->data, "rc3\nrc20\n") != 0, 1);
    /* the file-read loop is shared: source still works */
    run("");
    amiscr_put("RAM:u", "echo sourced\n");
    sh_run_text(&sh, "source RAM:u; . RAM:u", &inc);
    CHECK_STR(slot(OUT)->data, "sourced\nsourced\n");
    /* rig 7, 2026-12-19: ". file > out" left out empty and wrote to the terminal. The redirection, its own or
     * the one around it, holds for every line of the file */
    run("");
    amiscr_put("RAM:r", "echo one\necho two\n");
    sh_run_text(&sh, ". RAM:r > RAM:r1; { . RAM:r; } > RAM:r2; echo end; cat < RAM:r1; cat < RAM:r2", &inc);
    CHECK_STR(slot(OUT)->data, "end\none\ntwo\none\ntwo\n");
    /* with no redirection an exec in the file holds for its next lines and for the shell after it */
    run("");
    amiscr_put("RAM:r", "exec > RAM:r3\necho in\n");
    sh_run_text(&sh, "echo top; . RAM:r; echo after", &inc);
    CHECK_STR(slot(OUT)->data, "top\n");
    CHECK_STR(slot(f_open(0, "RAM:r3", SH_OPEN_READ))->data, "in\nafter\n");
    run("");
}

/* S2: Quit [rc] ends the script with rc; only the inner script of a nested Execute. */
static void execute_quit_sets_rc(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:q1", "echo before\nQUIT 7\necho after\n");
    sh_run_text(&sh, "execute RAM:q1; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "before\nrc7\n");
    run("");
    amiscr_put("RAM:q2", "echo a\nquit\necho b\n");
    sh_run_text(&sh, "false; execute RAM:q2; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "a\nrc0\n");
    /* Quit in a nested script ends only the inner one */
    run("");
    amiscr_put("RAM:q3", "echo in\nquit 4\necho never\n");
    amiscr_put("RAM:q4", "execute RAM:q3\necho out\n");
    sh_run_text(&sh, "execute RAM:q4", &inc);
    CHECK_STR(slot(OUT)->data, "in\nout\n");
}

/* S2: FailAt sets the limit, a command at or above it ends the script with a message, per call. */
static void execute_failat_aborts(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:f1", "echo one\nfail 10\necho two\n");
    sh_run_text(&sh, "execute RAM:f1; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "one\nrc10\n");
    CHECK_STR(slot(ERR)->data, "fail failed returncode 10\n");
    run("");
    amiscr_put("RAM:f2", "failat 21\nfail 20\necho two\nfailat\nfailat 5\nfail 5\necho three\n");
    sh_run_text(&sh, "execute RAM:f2; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "two\nFail limit: 21\nrc5\n");
    CHECK_STR(slot(ERR)->data, "fail failed returncode 5\n");
    /* S7c-3 R17: the limit is the CLI's, so the inner script starts at the caller's 21 (3.2 rig run) */
    run("");
    amiscr_put("RAM:f3", "fail 12\necho inner-not-reached\n");
    amiscr_put("RAM:f4", "failat 21\nexecute RAM:f3\necho outer\nfail 15\necho outer2\n");
    sh_run_text(&sh, "execute RAM:f4", &inc);
    CHECK_STR(slot(OUT)->data, "inner-not-reached\nouter\nouter2\n");
}

/* S2 (D1): inside a script Set, Unset and Get are AmigaDOS local variables; aliases still expand. */
static void execute_set_unset_get_are_amiga_locals(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:v1", "Set greeting hello big world\nget greeting\necho $greeting\nUNSET greeting\nget greeting\necho [$greeting]\nsay_hi\n");
    sh_run_text(&sh, "shopt -s expand_aliases; alias say_hi='echo aliased'; execute RAM:v1; shopt -u expand_aliases", &inc);
    CHECK_STR(slot(OUT)->data, "hello big world\nhello big world\n[$greeting]\naliased\n");
    /* outside a script set is still the bash builtin */
    CHECK_STR(run("set -- a b; echo $#"), "2\n");
}

/* An unset variable keeps its text, as in the AmigaDOS Shell (A1200, OS 3.2, 2026-12-19); a set empty one is empty.
 * UHC's S/pkg-envcheck depends on it: with "" the drawer it should make "exists" (the current directory). */
static void execute_unset_variable_keeps_its_text(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:u1",
               "echo \"[$nosuch] [${nosuch}] [$nosuch/x]\"\n"
               "echo $nosuch ${no/such}\n"
               "If \"$nosuch\" EQ \"*$nosuch\"\necho unset-form\nEndIf\n"
               "If \"$nosuch\" EQ \"\"\necho no\nEndIf\n"
               "Set empty \"\"\necho \"[$empty]\"\nIf \"$empty\" EQ \"\"\necho empty-form\nEndIf\n");
    sh_run_text(&sh, "execute RAM:u1", &inc);
    CHECK_STR(slot(OUT)->data, "[$nosuch] [${nosuch}] [$nosuch/x]\n$nosuch ${no/such}\nunset-form\n[]\nempty-form\n");
}

/* S7b-1: Set v hi / Set v=hi make $v visible to Echo; Echo "rc=$RC" keeps its '=' */
static void execute_set_forms_and_equals_kept(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:e1", "Set v hi\necho $v\nSet w=yo\necho \"q:$w\"\necho u:$w\necho \"rc=$RC\"\necho a=b\nSet z=a b\necho $z\n");
    sh_run_text(&sh, "execute RAM:e1", &inc);
    CHECK_STR(slot(OUT)->data, "hi\nq:yo\nu:yo\nrc=0\na=b\na b\n");
}

/* S3: If / Else / EndIf: textual skipping with a depth count, no If stack. */
static void execute_if_else_endif(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:i1",
               "If \"a\" EQ \"A\"\n"
               "echo eq-true\n"
               "Else\n"
               "echo eq-else\n"
               "EndIf\n"
               "If a EQ b\n"
               "echo no1\n"
               "Else\n"
               "echo else1\n"
               "EndIf\n"
               "If NOT a EQ b\n"
               "echo not-true\n"
               "EndIf\n"
               "If 10 GT 9 VAL\n"
               "echo gt-val\n"
               "EndIf\n"
               "If 10 GT 9\n"
               "echo str-gt-no\n"
               "EndIf\n"
               "If 9 GE 9 VAL\n"
               "echo ge-val\n"
               "EndIf\n"
               "If NOT 3 GE 4 VAL\n"
               "echo ge-not\n"
               "EndIf\n");
    amiscr_put("RAM:i1b",
               "If a EQ b\n"
               "If a EQ a\n"
               "echo nested-no\n"
               "Else\n"
               "echo nested-else-no\n"
               "EndIf\n"
               "echo outer-no\n"
               "Else\n"
               "echo outer-else\n"
               "EndIf\n");
    amiscr_put("RAM:i1c",
               "If a EQ a\n"
               "If a EQ b\n"
               "echo x\n"
               "Else\n"
               "echo inner-else\n"
               "EndIf\n"
               "Else\n"
               "If a EQ a\n"
               "echo skipped\n"
               "EndIf\n"
               "echo skipped2\n"
               "EndIf\n"
               "If a EQ b\n"
               "echo If\n"
               "echo EndIf ; EndIf\n"
               "EndIf\n"
               "echo done\n");
    sh_run_text(&sh, "execute RAM:i1; execute RAM:i1b; execute RAM:i1c; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data,
              "eq-true\nelse1\nnot-true\ngt-val\nge-val\nge-not\nouter-else\ninner-else\ndone\nrc0\n");
    /* an If with no EndIf: a false one runs to the end of the file and ends the script */
    run("");
    amiscr_put("RAM:i2", "echo a\nIf a EQ b\necho b\n");
    sh_run_text(&sh, "execute RAM:i2; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "a\nrc0\n");
}

/* S3: WARN / ERROR / FAIL test the last return code; EXISTS tests a name. */
static void execute_if_condition_flags(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:c1",
               "failat 21\n"
               "fail 4\n"
               "If WARN\necho w4\nEndIf\n"
               "fail 5\n"
               "If WARN\necho w5\nEndIf\n"
               "If ERROR\necho e5\nEndIf\n"
               "fail 10\n"
               "If ERROR\necho e10\nEndIf\n"
               "If FAIL\necho f10\nEndIf\n"
               "fail 20\n"
               "If FAIL\necho f20\nEndIf\n"
               "If NOT FAIL\necho nf20\nEndIf\n"
               "echo ok\n"
               "If NOT WARN\necho nw0\nEndIf\n"
               "If EXISTS RAM:c1\necho ex\nEndIf\n"
               "If EXISTS RAM:nope\necho exno\nEndIf\n"
               "If NOT EXISTS RAM:nope\necho nex\nEndIf\n"
               "If EXISTS RAM:c1 NOT EXISTS RAM:nope\necho both\nEndIf\n");
    sh_run_text(&sh, "execute RAM:c1", &inc);
    CHECK_STR(slot(OUT)->data, "w5\ne10\nf20\nnf20\nok\nnw0\nex\nnex\nboth\n");
}

/* S3: $RC and $? in script lines are the last return code, and If sees the same value. */
static void execute_rc_expands_in_scripts(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:r1", "failat 21\nfail 7\nargs $RC $? ${rc} \"rc=$RC\"\nfail 7\nIf $RC EQ 7 VAL\necho seven\nEndIf\n");
    sh_run_text(&sh, "execute RAM:r1", &inc);
    CHECK_STR(slot(OUT)->data, "<7><7><7><rc=7>\nseven\n");
}

/* S4: Skip [label] [BACK], Lab and EndSkip. */
static void execute_skip_and_lab(void)
{
    int inc = 0;
    run("");
    /* forward over lines, label match is case-insensitive, Lab is a no-op, a found Skip sets rc 0 (S7c-3 R15) */
    amiscr_put("RAM:k1",
               "failat 21\nfail 7\nSkip done\necho skipped\nLab other\necho skipped2\nlab DONE\n"
               "echo after $RC\nSkip\necho skipped3\nLab any\necho anyok\n");
    sh_run_text(&sh, "execute RAM:k1", &inc);
    CHECK_STR(slot(OUT)->data, "after 0\nanyok\n");
    /* Skip BACK loop: the counter function runs 3 times, the If ends the loop */
    run("");
    amiscr_put("RAM:k2", "Lab top\ninc\necho n=$n\nIf $n EQ 3 VAL\nSkip end\nEndIf\nSkip top BACK\nLab end\necho out\n");
    sh_run_text(&sh, "n=0; inc() { n=$((n+1)); }; execute RAM:k2", &inc);
    CHECK_STR(slot(OUT)->data, "n=1\nn=2\nn=3\nout\n");
    /* a missing label: message, rc 10, the script ends */
    run("");
    amiscr_put("RAM:k3", "echo a\nSkip nolab\necho b\n");
    sh_run_text(&sh, "execute RAM:k3; echo rc$?", &inc);
    CHECK_INT(strstr(slot(OUT)->data, "a\nrc10\n") != 0, 1);
    CHECK_INT(strstr(slot(ERR)->data, "object not found\nSkip failed returncode 10\n") != 0, 1);
    /* EndSkip reached by a skip sets rc 5; reached in normal flow it is a no-op */
    run("");
    amiscr_put("RAM:k4", "Skip\necho no\nEndSkip\necho rc$RC\nfail 0\nEndSkip\necho rc$RC\n");
    sh_run_text(&sh, "execute RAM:k4", &inc);
    CHECK_STR(slot(OUT)->data, "rc5\nrc0\n");
}

/* S5: .key/.k binds the Execute arguments (mini ReadArgs) and <key>, <key$def>, <$$> are replaced. */
static void execute_key_template_args(void)
{
    int inc = 0;
    run("");
    /* positional, keyword (KEY value, KEY=value, alias, any case), /S, /N, /M, /F, defaults */
    amiscr_put("RAM:y1", ".key from/a,to/k,all/s,n/n,rest/m\nargs \"<from>\" \"<to>\" \"<all>\" \"<n>\" \"<rest>\" \"<to$dd>\" \"<zz$dd>\"\n");
    sh_run_text(&sh, "execute RAM:y1 a.txt TO b.txt ALL 5 x y z; execute RAM:y1 to=t from=f", &inc);
    CHECK_STR(slot(OUT)->data, "<a.txt><b.txt><all><5><x y z><b.txt><dd>\n<f><t><><><><t><dd>\n");
    run("");
    amiscr_put("RAM:y2", ".k name=nm/a,txt/f\nargs \"<nm>\" \"<txt>\"\n");
    sh_run_text(&sh, "execute RAM:y2 NM=joe hello big world", &inc);
    CHECK_STR(slot(OUT)->data, "<joe><hello big world>\n");
    /* a missing /A, a /N that is no number, too many arguments, a keyword without its value: message, rc 20, nothing ran */
    run("");
    amiscr_put("RAM:y3", ".key a/a,n/n\necho ran\n");
    sh_run_text(&sh, "execute RAM:y3; echo rc$?; execute RAM:y3 x y; echo rc$?; execute RAM:y3 x 1 z; echo rc$?; execute RAM:y3 x n; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "rc10\nrc20\nrc20\nrc20\n");
    CHECK_INT(strstr(slot(ERR)->data, "Parameters unsuitable for key \"a/a\"\nrequired argument missing\nExecute failed returncode 10") != 0, 1);
    CHECK_INT(strstr(slot(ERR)->data, "Bad arguments") != 0, 1);
    /* <$$> is the CLI number: the same digits as $$ */
    run("");
    amiscr_put("RAM:y4", ".key x\necho <$$>\n");
    sh_run_text(&sh, "execute RAM:y4; echo $$", &inc);
    {
        const char *o = slot(OUT)->data;
        size_t n = strlen(o);
        CHECK_INT(n >= 4 && n % 2 == 0 && !strncmp(o, o + n / 2, n / 2), 1);
    }
    /* without a .key line nothing is replaced: < stays a redirection */
    run("");
    amiscr_put("RAM:y5", "echo hi >RAM:y5o\ncat <RAM:y5o\n");
    sh_run_text(&sh, "execute RAM:y5 a b", &inc);
    CHECK_STR(slot(OUT)->data, "hi\n");
}

/* S5b: `cmd` in a script line is replaced by the command's output. */
static void execute_backticks(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:b1", "args `echo one` x\nargs \"a `echo b c` d\"\nargs `printf 'p\\nq\\n\\n'` z\nargs `echo` e\nargs `echo hi\n");
    sh_run_text(&sh, "execute RAM:b1", &inc);
    CHECK_STR(slot(OUT)->data, "<one><x>\n<a b c d>\n<p><q><z>\n<e>\n<`echo><hi>\n");
    /* S7c-2 (R23): a file of three lines captured by `cat f` inside a script line, inside [ ] */
    run("");
    amiscr_put("RAM:b2data", "l1\nl2\nl3\n");
    amiscr_put("RAM:b2", "echo [`cat <RAM:b2data`]\nargs `cat <RAM:b2data` z\n");
    sh_run_text(&sh, "execute RAM:b2", &inc);
    CHECK_STR(slot(OUT)->data, "[l1 l2 l3]\n<l1><l2><l3><z>\n");
    run("");
    amiscr_put("RAM:b3", "echo [a b c]\nargs [x y]\n");
    sh_run_text(&sh, "execute RAM:b3", &inc);
    CHECK_STR(slot(OUT)->data, "[a b c]\n<[x><y]>\n");
}

/* S5: .bra .ket .dot .dollar .default/.def, comments and directives are dropped, a lone < stays. */
static void execute_key_dot_directives(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:z1",
               ".key a,b\n. a comment\n.\n.bra {\n.ket }\n.dollar #\n.def a fallback\n.default b second one\n"
               "args \"{a}\" \"{b}\" \"{a#x}\" \"{b#y}\" \"{zz}\"\n");
    sh_run_text(&sh, "execute RAM:z1; execute RAM:z1 given", &inc);
    /* a unset: .def; {a#x} the inline default; then a given */
    CHECK_STR(slot(OUT)->data, "<fallback><second one><x><y><>\n<given><second one><given><y><>\n");
    /* .dot moves the directive character */
    run("");
    amiscr_put("RAM:z2", ".key v\n.dot ~\n~def v dv\n~ a comment\nargs \"<v>\"\n");
    sh_run_text(&sh, "execute RAM:z2", &inc);
    CHECK_STR(slot(OUT)->data, "<dv>\n");
    /* directives in any case; a < with no closing > is left alone */
    run("");
    amiscr_put("RAM:z3", ".KEY q\n.BRA [\n.KET ]\nargs \"[q]\" \"a[b\"\n");
    sh_run_text(&sh, "execute RAM:z3 Q=7", &inc);
    CHECK_STR(slot(OUT)->data, "<7><a[b>\n");
}

/* S7b-6 (real 3.2): R2 .KEY only on line 1; R17 a nested FailAt leaks to the outer script; R6 `?` with an empty reply. */
/* S7b-2 X2: an upper-case CD (AmigaDOS names ignore case) inside a script is kept by the calling shell,
 * by `execute` and by name. */
static void execute_cd_kept_by_caller(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:cdx", "CD RAM:sub\n");
    sh_run_text(&sh, "cd RAM:; execute RAM:cdx; pwd", &inc);
    CHECK_STR(slot(OUT)->data, "RAM:sub\n");
    /* by name: the same executor, the same word */
    fresh();
    sh.os.run = f_run_record;
    put_file("RAM:abscd", "CD tmpdir\n", 10);
    sh_run_text(&sh, "RAM:abscd; pwd", &inc);
    CHECK_STR(slot(OUT)->data, "tmpdir\n");
}

/* S7c-5 X2 (3.2 rig): a bare CD in a script prints the current directory (it does not go home), after an
 * executed script's CD was kept by the caller. */
static void execute_bare_cd_prints_cwd(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:cdx5", "CD RAM:sub\n");
    amiscr_put("RAM:cdd5", "CD RAM:\nExecute RAM:cdx5\nCD\n");
    sh_run_text(&sh, "execute RAM:cdd5; pwd", &inc);
    CHECK_STR(slot(OUT)->data, "RAM:sub\nRAM:sub\n");
}

static int list_one_char(sh_ctx *c, const char *dir, sh_list *out)
{
    (void)c;
    (void)dir;
    sh_list_add(out, "C");
    sh_list_add(out, "L");
    return 0;
}

static void execute_3_2_quirks(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:q2", "echo a\n.KEY x\necho \"<x>\"\n");
    sh_run_text(&sh, "execute RAM:q2 val; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "a\n<x>\nrc0\n");
    run("");
    amiscr_put("RAM:q17b", "failat 30\nfail 10\necho inner\n");
    amiscr_put("RAM:q17", "failat 3\nexecute RAM:q17b\nfail 5\necho back\n");
    sh_run_text(&sh, "execute RAM:q17; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "inner\nback\nrc0\n");
    run("");
    /* S7c-3 R17 (rig): the nested script's Quit 10 runs under the caller's limit 30, so no "Quit failed" line */
    amiscr_put("RAM:q10", "quit 10\n");
    amiscr_put("RAM:q5", "quit 5\n");
    amiscr_put("RAM:r17b", "failat 30\nexecute RAM:q10\necho inner\n");
    amiscr_put("RAM:r17", "failat 3\nexecute RAM:r17b\nexecute RAM:q5\necho back\n");
    sh_run_text(&sh, "execute RAM:r17; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "inner\nback\nrc0\n");
    CHECK_STR(slot(ERR)->data, "");
    run("");
    /* S7c-3 R15 (rig): a Skip that finds its label leaves rc 0 */
    amiscr_put("RAM:q1", "quit 1\n");
    amiscr_put("RAM:r15", "execute RAM:q1\nskip end\necho skipped\nlab end\nendskip\necho \"rc=$RC\"\n");
    sh_run_text(&sh, "execute RAM:r15", &inc);
    CHECK_STR(slot(OUT)->data, "rc=0\n");
    /* S7c-7 (c): Lab, EndIf, Else and EndSkip are commands that succeed, so each resets $RC after a failed one */
    run("");
    amiscr_put("RAM:q5c", "quit 5\n");
    amiscr_put("RAM:r7c", "failat 21\nexecute RAM:q5c\nlab e\necho a$RC\nexecute RAM:q5c\nIf 1 EQ 1\nEndIf\necho b$RC\n"
               "execute RAM:q5c\nIf 1 EQ 2\nElse\necho c$RC\nEndIf\nexecute RAM:q5c\nIf 1 EQ 1\nElse\nEndIf\necho d$RC\n"
               "execute RAM:q5c\nEndSkip\necho e$RC\n");
    sh_run_text(&sh, "execute RAM:r7c", &inc);
    CHECK_STR(slot(OUT)->data, "a0\nb0\nc0\nd0\ne0\n");
    run("");
    /* S7b-6 R6: `execute file ?` prints the template, reads one reply line and binds it like arguments */
    amiscr_put("RAM:q6", ".KEY name/A,count/N\necho \"got <name> <count>\"\n");
    f_write(0, IN, "bob 3\n", 6);
    sh_run_text(&sh, "execute RAM:q6 ?; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "name/A,count/N: got bob 3\nrc0\n");
    CHECK_STR(slot(ERR)->data, "");
    run("");
    amiscr_put("RAM:q6", ".KEY name/A,count/N\necho \"got <name> <count>\"\n");
    f_write(0, IN, "\n", 1);
    sh_run_text(&sh, "execute RAM:q6 ?; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "name/A,count/N: rc10\n");
    CHECK(strstr(slot(ERR)->data, "required argument missing") != 0);
    /* S7c-3 R6: in a directory holding one-character names the lone ? is still the question, not a glob */
    run("");
    amiscr_put("RAM:q6", ".KEY name/A\necho \"got <name>\"\n");
    sh.ctx.listdir = list_one_char;
    f_write(0, IN, "bob\n", 4);
    sh_run_text(&sh, "cd RAM:; execute RAM:q6 ?; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "name/A: got bob\nrc0\n");
    CHECK_STR(slot(ERR)->data, "");
    /* S7c-7 a (rig): the reply input ends at once (NIL:) - Execute runs with nothing bound and does not fail /A */
    run("");
    amiscr_put("RAM:q7a", ".KEY w/A\necho \"got <w>\"\n");
    sh_run_text(&sh, "execute RAM:q7a ?; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "w/A: rc0\n");   /* S7c-7 d (rig 98): 3.2 runs no line of the script */
    CHECK_STR(slot(ERR)->data, "");
    /* S7c-7 b (rig): a double-quoted "?" is a plain argument bound to the template; only a bare ? asks */
    run("");
    amiscr_put("RAM:q7b", ".KEY w/A\necho \"got <w>\"\n");
    sh_run_text(&sh, "execute RAM:q7b \"?\"; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "got ?\nrc0\n");
    CHECK_STR(slot(ERR)->data, "");
    /* any command, not only execute: a lone trailing ? stays literal, a ? mid-line still globs */
    run("");
    sh.ctx.listdir = list_one_char;
    sh_run_text(&sh, "cd RAM:; echo ?; echo a ? b", &inc);
    CHECK_STR(slot(OUT)->data, "?\na C L b\n");
}

/* S7b-5 (real 3.2 text): R3 missing /A, R9 failing command named once, R13 Skip, R16 FailAt, R19 Quit abc, R11 EXISTS x VAL 1. */
static void execute_3_2_messages(void)
{
    int inc = 0;
    run("");
    amiscr_put("RAM:m3", ".KEY w/A\necho x\n");
    sh_run_text(&sh, "execute RAM:m3; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "rc10\n");
    CHECK_STR(slot(ERR)->data, "EXECUTE: Parameters unsuitable for key \"w/A\"\nrequired argument missing\nExecute failed returncode 10\n");
    run("");
    amiscr_put("RAM:m9b", "quit 10\n");
    amiscr_put("RAM:m9", "failat 5\nexecute RAM:m9b\necho no\n");
    sh_run_text(&sh, "execute RAM:m9; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "rc10\n");
    CHECK_STR(slot(ERR)->data, "Quit failed returncode 10\n");
    run("");
    amiscr_put("RAM:m13", "skip\necho no\n");
    sh_run_text(&sh, "execute RAM:m13; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "rc10\n");
    CHECK_STR(slot(ERR)->data, "object not found\nSkip failed returncode 10\n");
    run("");
    amiscr_put("RAM:m16", "failat\necho x\n");
    sh_run_text(&sh, "execute RAM:m16", &inc);
    CHECK_STR(slot(OUT)->data, "Fail limit: 10\nx\n");
    run("");
    amiscr_put("RAM:m19", "quit abc\necho no\n");
    sh_run_text(&sh, "execute RAM:m19; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "rc10\n");
    CHECK_STR(slot(ERR)->data, "bad number\nQuit failed returncode 10\n");
    run("");
    amiscr_put("RAM:m11", "if exists RAM:m11 val 1\necho c5\nendif\n");
    sh_run_text(&sh, "execute RAM:m11", &inc);
    CHECK_STR(slot(OUT)->data, "c5\n");
}

/* S7b-6 R24: a .key file without the S bit started by name is refused as on 3.2; `execute` runs it. */
static void keyed_file_without_s_bit_is_refused_by_name(void)
{
    int inc = 0;
    fresh();
    sh.os.run = f_run_record;
    put_file("RAM:k24", ".key a\necho \"k24 <a>\"\n", 22);
    sh_run_text(&sh, "RAM:k24 foo; echo rc$?", &inc);
    CHECK_STR(slot(OUT)->data, "rc10\n");
    CHECK_INT(strstr(slot(ERR)->data, "RAM:k24: file is not executable") != 0, 1);
    run("");
    amiscr_put("RAM:k24", ".key a\necho \"k24 <a>\"\n");
    sh_run_text(&sh, "execute RAM:k24 foo", &inc);
    CHECK_STR(slot(OUT)->data, "k24 foo\n");
}

/* S6: an AmigaDOS script (S bit, no #! line) run by name runs in this shell, through the OS layer's answer
 * SH_RUN_AMIGA_SCRIPT (the recording layer answers as vsh.c os_start). cd in it stays with the shell. */
static void amiga_script_by_name_runs_in_shell(void)
{
    int inc = 0;
    fresh();
    sh.os.run = f_run_record;
    put_file("RAM:abs1", "echo one two\ncd tmpdir\n", 22);
    seen_n = 0;
    sh_run_text(&sh, "RAM:abs1 x y; echo rc$?; pwd", &inc);
    CHECK_STR(slot(OUT)->data, "one two\nrc0\ntmpdir\n");
    CHECK_INT(seen_n, 0); /* the OS layer started nothing */
}

/* S6: a file with a #!/bin/sh line, or none and no S bit, is bash even when it has an `if` line; the S bit
 * does not make it an AmigaDOS script when the #! line is there. */
static void sh_files_keep_bash_if(void)
{
    CHECK_STR(started("RAM:sh1"), "VTC:vsh|RAM:sh1");
    CHECK_STR(started("RAM:sh2"), "VTC:vsh|RAM:sh2");
    CHECK_STR(started("RAM:abs2"), "VTC:vsh|RAM:abs2");
}

void suite_sh_exec(void)
{
    keyed_file_without_s_bit_is_refused_by_name();
    amiga_script_by_name_runs_in_shell();
    sh_files_keep_bash_if();
    path_and_run_are_amiga_forms_of_path_and_background();
    type_with_a_file_runs_external_type();
    run_prints_the_cli_banner();
    execute_runs_lines_literally();
    execute_quit_sets_rc();
    execute_failat_aborts();
    execute_set_unset_get_are_amiga_locals();
    execute_unset_variable_keeps_its_text();
    execute_set_forms_and_equals_kept();
    execute_if_else_endif();
    execute_if_condition_flags();
    execute_rc_expands_in_scripts();
    execute_skip_and_lab();
    execute_key_template_args();
    execute_key_dot_directives();
    execute_3_2_quirks();
    execute_bare_cd_prints_cwd();
    execute_3_2_messages();
    execute_cd_kept_by_caller();
    execute_backticks();
    setenv_unsetenv_getenv_use_the_system_store();
    fault_prompt_ask_alias_and_echo_keywords();
    bind_and_inputrc_reach_the_console_line_editor();
    a_subshell_s_set_o_and_shopt_leave_the_shell_s_alone();
    a_shared_subshell_reads_the_shell_s_variables_and_changes_none();
    a_shared_subshell_reads_the_shell_s_functions_and_aliases_and_changes_none();
    an_interactive_shell_on_a_terminal_shows_monitor_in_dollar_dash();
    tab_on_a_command_with_a_spec_answers_with_its_words();
    dollar_BASH_names_the_running_shell_so_BASH_dash_c_runs_vsh();
    eval_builtin();
    exec_builtin();
    trap_builtin();
    local_builtin();
    getopts_builtin();
    which_type();
    umask_builtin();
    a_unix_absolute_name_maps_to_its_volume();
    a_doubled_leading_slash_is_the_same_unix_name();
    a_script_writes_slash_t_where_ls_looks();
    a_slash_after_the_volume_colon_is_counted();
    a_unix_relative_name_is_the_amiga_one();
    a_quoted_word_reaches_the_os_layer_flagged();
    a_bin_sh_and_bin_bash_are_the_shell_and_no_other_path_is();
    printf_builtin();
    prompts();
    basics();
    autocd();
    kill_names_a_missing_signal_sender();
    bang_is_the_process_pid();
    a_shell_made_on_dirty_memory_is_a_fresh_shell();
    a_login_shell_reads_its_profiles_and_a_posix_shell_reads_ENV();
    a_shell_with_no_PATH_after_startup_gets_the_default_and_a_set_PATH_stays();
    dollar_name_reads_the_system_variables();
    unset_hides_the_system_variable();
    history_has_one_owner_the_console_list_or_the_shell();
    histfile_is_told_to_the_console_that_keeps_the_list();
    control_flow();
    pipes_and_redirection();
    jobs_aliases_and_dirs();
    incomplete_input();
    job_notices();
    suspend();
    functions_outlive_their_lines();
    subshells();
    fd_handles_are_counted();
    assignment_status_and_scope();
    read_builtin();
    a_prompt_takes_the_line_mode_back_after_a_program_left_the_console_raw();
    path_entries_are_amigados_dirs();
    vshrc_unix_names();
    remote_logins_send_xterm_256color();
    command_skips_functions();
    deep_recursion();
    endcli_and_endshell_end_the_shell_like_exit();
    why_explains_the_last_failure_of_this_shell();
    word_lists();
    the_console_env_is_exported_and_unset();
    uninstall_removes_every_up_term_block();
    unstartup_with_a_name_removes_only_that_block();
    unstartup_takes_a_stand_alone_block_by_its_name_only();
    the_upkg_alias_block_in_shell_startup_is_written_once_and_removed();
    takecon_turns_another_console_off_and_unstartup_back_on();
    sh_shell_free(&sh);
}
