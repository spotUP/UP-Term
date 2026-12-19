/* updiff -- the installed kit's manifest against the new kit's (updiff.h). */
#include <stdlib.h>
#include <string.h>
#include "updiff.h"

typedef struct {
    char *part, *path;
    unsigned long size, crc;
} ud_line;

typedef struct {
    ud_line *l;
    int n;
} ud_list;

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* split text into lines and fields in place; -1 for a bad line or one out of order */
static int parse(char *text, ud_list *out)
{
    char *p;
    int n = 0, i = 0;
    for (p = text; *p; p++)
        if (*p == '\n') n++;
    out->l = (ud_line *)malloc(sizeof(ud_line) * (n + 1));
    out->n = 0;
    if (!out->l) return -1;
    p = text;
    while (*p) {
        char *e = strchr(p, '\n'), *f;
        ud_line *l = &out->l[i];
        int d;
        if (e) *e = 0;
        if (*p) {
            l->part = p;
            if (!(f = strchr(p, ' '))) return -1;
            *f++ = 0;
            l->size = 0;
            if (*f < '0' || *f > '9') return -1;
            while (*f >= '0' && *f <= '9') l->size = l->size * 10 + (unsigned long)(*f++ - '0');
            if (*f++ != ' ') return -1;
            l->crc = 0;
            for (d = 0; d < 8; d++) {
                int h = hexval((unsigned char)*f++);
                if (h < 0) return -1;
                l->crc = (l->crc << 4) | (unsigned long)h;
            }
            if (*f++ != ' ' || !*f) return -1;
            l->path = f;
            if (i > 0 && strcmp(out->l[i - 1].path, l->path) >= 0) return -1;
            i++;
        }
        if (!e) break;
        p = e + 1;
    }
    out->n = i;
    return 0;
}

static ud_part *part_of(ud_result *r, const char *name)
{
    int i;
    for (i = 0; i < r->nparts; i++)
        if (!strcmp(r->part[i].name, name)) return &r->part[i];
    if (r->nparts >= UD_MAXPARTS || strlen(name) >= UD_NAME) return 0;
    memset(&r->part[r->nparts], 0, sizeof(ud_part));
    strcpy(r->part[r->nparts].name, name);
    return &r->part[r->nparts++];
}

/* "copy#<from>#<drawer>" into the part; 0 when it is not such a line */
static int copy_line(const char *path, char *from, char *drawer)
{
    const char *h;
    if (strncmp(path, "copy#", 5)) return 0;
    h = strchr(path + 5, '#');
    if (!h || h - (path + 5) >= UD_DRAWER || strlen(h + 1) >= UD_DRAWER) return -1;
    memcpy(from, path + 5, h - (path + 5));
    from[h - (path + 5)] = 0;
    strcpy(drawer, h + 1);
    return 1;
}

/* the path below a copy part's kit drawer, 0 when it is not below it */
static const char *below(const char *path, const char *from)
{
    size_t n = strlen(from);
    return (!strncmp(path, from, n) && path[n] == '/') ? path + n + 1 : 0;
}

/* Everything ud_compare and its helpers need that is bigger than a few
 * bytes lives here, on the heap: the Installer runs upupdate on a child
 * stack that is probably the 4096-byte DOS default (inferred; the rig showed
 * the old binary crashing at 4096), and these tables as locals (7 KB for the
 * old kit's copy drawers alone) ran the stack into the memory below it. The
 * jump into that garbage ended in an illegal-instruction alert (80000004).
 * tests/updiff_stack_drv.c holds the stack use to a budget. */
typedef struct {
    ud_emit emit;
    void *ctx;
    char madedir[UD_MAXPARTS][256];
    char oldfrom[UD_MAXPARTS][UD_DRAWER], olddrawer[UD_MAXPARTS][UD_DRAWER], oldname[UD_MAXPARTS][UD_NAME];
    char line[600], dir[256];       /* emit_copy, emit_delete */
    char hpath[UD_MAXHANDED][UD_DRAWER];   /* the new manifest's handed# paths */
    int nh;
} ud_out;

#define UD_PATTERN "#?()[]|~%'"   /* what Copy and Delete read as a pattern in a name */

/* buf = a b c ... joined (0 for the ones not used); 0 when they do not fit */
static int join(char *buf, size_t n, const char *a, const char *b, const char *c, const char *d,
                const char *e, const char *f, const char *g, const char *h)
{
    const char *s[8];
    size_t k = 0;
    int i;
    s[0] = a, s[1] = b, s[2] = c, s[3] = d, s[4] = e, s[5] = f, s[6] = g, s[7] = h;
    for (i = 0; i < 8; i++) {
        size_t m = s[i] ? strlen(s[i]) : 0;
        if (k + m >= n) return 0;
        if (m) memcpy(buf + k, s[i], m);
        k += m;
    }
    buf[k] = 0;
    return 1;
}

/* s onto o->line, AmigaDOS pattern characters escaped with '; 0 when it does not fit */
static int add_escaped(ud_out *o, const char *s)
{
    size_t k = strlen(o->line);
    for (; *s; s++) {
        if (k + 3 > sizeof(o->line)) return 0;
        if (strchr(UD_PATTERN, *s)) o->line[k++] = '\'';
        o->line[k++] = *s;
    }
    o->line[k] = 0;
    return 1;
}

static void say(ud_out *o, const ud_part *p, const char *line)
{
    if (o->emit) o->emit(o->ctx, p->name, line);
}

/* the drawers a file needs (each once in a row), then the copy */
static void emit_copy(ud_out *o, ud_result *r, ud_part *p, const char *kit, const char *path, const char *rest)
{
    char *line = o->line, *dir = o->dir;
    const char *s;
    size_t k = strlen(kit);
    int pi = (int)(p - r->part);
    for (s = strchr(rest, '/'); s; s = strchr(s + 1, '/')) {
        size_t n = (size_t)(s - rest);
        if (n >= sizeof(o->dir)) return;
        memcpy(dir, rest, n);
        dir[n] = 0;
        if (!strncmp(o->madedir[pi], dir, n) && (o->madedir[pi][n] == 0 || o->madedir[pi][n] == '/'))
            continue;   /* made for an earlier file of this drawer */
        if (!join(line, sizeof(o->line), "If NOT EXISTS \"UP-Term:", p->drawer, "/", dir, "\"", 0, 0, 0)) return;
        say(o, p, line);
        join(line, sizeof(o->line), "  MakeDir \"UP-Term:", p->drawer, "/", dir, "\"", 0, 0, 0);
        say(o, p, line);
        say(o, p, "EndIf");
    }
    s = strrchr(rest, '/');
    if (s && (size_t)(s - rest) < sizeof(o->madedir[pi])) {
        memcpy(o->madedir[pi], rest, (size_t)(s - rest));
        o->madedir[pi][s - rest] = 0;
    }
    if (strpbrk(rest, UD_PATTERN)) {
        /* Copy refuses a destination name with a pattern in it ("Wildcard destination invalid",
         * A1200 2026-12-19: bin/[): escape the source and copy into the drawer */
        if (!join(line, sizeof(o->line), "Copy \"", kit, (k && kit[k - 1] != ':' && kit[k - 1] != '/') ? "/" : "",
                  0, 0, 0, 0, 0) ||
            !add_escaped(o, path) || strlen(line) + strlen(p->drawer) + strlen(rest) + 32 > sizeof(o->line))
            return;
        strcat(line, "\" \"UP-Term:");
        strcat(line, p->drawer);
        if (s) {
            strcat(line, "/");
            strncat(line, rest, (size_t)(s - rest));
        }
        strcat(line, "\" CLONE QUIET");
    } else if (join(line, sizeof(o->line), "Copy \"", kit, (k && kit[k - 1] != ':' && kit[k - 1] != '/') ? "/" : "",
             path, "\" \"UP-Term:", p->drawer, "/", 0) &&
        strlen(line) + strlen(rest) + 16 < sizeof(o->line)) {
        strcat(line, rest);
        strcat(line, "\" CLONE QUIET");
    } else
        return;
        say(o, p, line);
}

static void emit_delete(ud_out *o, ud_part *p, const char *rest)
{
    char *line = o->line;
    if (!join(line, sizeof(o->line), "If EXISTS \"UP-Term:", p->drawer, "/", rest, "\"", 0, 0, 0)) return;
    say(o, p, line);
    /* the name is escaped for Delete only: If EXISTS takes it as it is */
    if (join(line, sizeof(o->line), "  Delete \"UP-Term:", p->drawer, "/", 0, 0, 0, 0, 0) && add_escaped(o, rest) &&
        strlen(line) + 8 < sizeof(o->line)) {
        strcat(line, "\" QUIET");
        say(o, p, line);
    }
    say(o, p, "EndIf");
}

/* does a copy part of the new kit still put rest into this UP-Term: drawer? Two parts may
 * deliver the same file (coreutils and userland both did): when one stops, the file stays.
 * shortcut: the installed copy may be the dropped part's version, recopy it if two parts ever
 * carry different builds of one file. */
static int still_delivered(ud_out *o, const ud_result *r, const ud_list *b, const char *drawer, const char *rest)
{
    int i, k;
    for (k = 0; k < r->nparts; k++) {
        const ud_part *p = &r->part[k];
        if (!p->copy || strcmp(p->drawer, drawer)) continue;
        if (!join(o->line, sizeof(o->line), p->from, "/", rest, 0, 0, 0, 0, 0)) continue;
        for (i = 0; i < b->n; i++)
            if (!strcmp(b->l[i].path, o->line)) return 1;
    }
    return 0;
}

/* the handed path (index) that path is or is below, -1 for none */
static int handed_of(const ud_out *o, const char *path)
{
    int k;
    for (k = 0; k < o->nh; k++) {
        size_t n = strlen(o->hpath[k]);
        if (!strncmp(path, o->hpath[k], n) && (path[n] == 0 || path[n] == '/')) return k;
    }
    return -1;
}

/* a gone line under a handed path is left alone; its path is named once in the result */
static void saw_handed(const ud_out *o, ud_result *r, int k)
{
    int i;
    for (i = 0; i < r->nhanded; i++)
        if (!strcmp(r->handed[i], o->hpath[k])) return;
    if (r->nhanded < UD_MAXHANDED) strcpy(r->handed[r->nhanded++], o->hpath[k]);
}

static int is_section(const char *path, const char **name)
{
    if (strncmp(path, "install.dos#", 12)) return 0;
    *name = path + 12;
    return 1;
}

int ud_compare(char *oldtext, char *newtext, const char *kit, ud_result *r, ud_emit emit, void *ctx)
{
    ud_list a, b;
    ud_out *o;
    int nold = 0, i = 0, j = 0, all = 0, rc = -1;
    char from[UD_DRAWER], drawer[UD_DRAWER];
    const char *sec;

    memset(r, 0, sizeof(*r));
    a.l = b.l = 0;
    o = (ud_out *)calloc(1, sizeof(ud_out));
    if (!o || parse(oldtext, &a) || parse(newtext, &b)) goto out;
    o->emit = emit;
    o->ctx = ctx;
    /* the copy parts: the new kit's drawers; the old ones to tell a moved drawer */
    for (i = 0; i < b.n; i++) {
        int c = copy_line(b.l[i].path, from, drawer);
        ud_part *p;
        if (c < 0) goto out;
        if (!c) continue;
        if (!(p = part_of(r, b.l[i].part))) goto out;
        p->copy = 1;
        strcpy(p->from, from);
        strcpy(p->drawer, drawer);
    }
    for (i = 0; i < b.n; i++)
        if (!strncmp(b.l[i].path, "handed#", 7)) {
            if (o->nh >= UD_MAXHANDED || strlen(b.l[i].path + 7) >= UD_DRAWER) goto out;
            strcpy(o->hpath[o->nh++], b.l[i].path + 7);
        }
    for (i = 0; i < a.n && nold < UD_MAXPARTS; i++) {
        if (copy_line(a.l[i].path, o->oldfrom[nold], o->olddrawer[nold]) == 1 && strlen(a.l[i].part) < UD_NAME)
            strcpy(o->oldname[nold++], a.l[i].part);
    }
    i = j = 0;
    while (i < a.n || j < b.n) {
        int c = (i >= a.n) ? 1 : (j >= b.n) ? -1 : strcmp(a.l[i].path, b.l[j].path);
        /* the same file, size and CRC: unchanged, whichever part installed it (a part renamed by
         * the kit split, tools to claude, does not copy the file again) */
        if (c == 0 && a.l[i].size == b.l[j].size && a.l[i].crc == b.l[j].crc) {
            ud_part *p = part_of(r, b.l[j].part);
            int moved = 0, k;
            /* a copy part whose drawers moved copies every file again */
            if (p && p->copy && !strncmp(b.l[j].path, "Files/", 6)) {
                for (k = 0; k < nold && strcmp(o->oldname[k], p->name); k++)
                    ;
                moved = k == nold || strcmp(o->oldfrom[k], p->from) || strcmp(o->olddrawer[k], p->drawer);
            }
            if (!moved) {
                i++, j++;
                continue;
            }
            c = 1;   /* as a new file */
            i++;
        }
        if (c > 0 || c == 0) {   /* new, or changed: the new kit's line */
            ud_line *l = &b.l[j];
            ud_part *p;
            if (c == 0) i++;
            j++;
            if (!strcmp(l->part, "-") || !strncmp(l->path, "copy#", 5) || !strncmp(l->path, "handed#", 7)) continue;
            if (is_section(l->path, &sec)) {
                if (!strcmp(sec, "all")) all = 1;
                else if (strncmp(sec, "copy-", 5)) {   /* the Installer copies those itself */
                    if (!(p = part_of(r, l->part))) goto out;
                    p->run = 1;
                }
                continue;
            }
            if (!(p = part_of(r, l->part))) goto out;
            p->run = 1;
            p->bytes += l->size;
            r->bytes += l->size;
            r->files++;
            if (p->copy) {
                const char *rest = below(l->path, p->from);
                if (rest) emit_copy(o, r, p, kit, l->path, rest);
            }
        } else {                 /* gone: the old kit's line */
            ud_line *l = &a.l[i++];
            ud_part *p;
            int k;
            if (!strcmp(l->part, "-") || !strncmp(l->path, "copy#", 5) || !strncmp(l->path, "handed#", 7) ||
                is_section(l->path, &sec)) continue;
            if ((k = handed_of(o, l->path)) >= 0) {   /* an add-on archive's file now: stays as it is */
                saw_handed(o, r, k);
                continue;
            }
            r->gone++;
            if (!(p = part_of(r, l->part))) goto out;
            for (k = 0; k < nold && strcmp(o->oldname[k], l->part); k++)
                ;
            if (k < nold) {      /* from an old copy part's drawer */
                const char *rest = below(l->path, o->oldfrom[k]);
                ud_part q = *p;
                strcpy(q.drawer, o->olddrawer[k]);
                if (rest && !still_delivered(o, r, &b, q.drawer, rest)) emit_delete(o, &q, rest);
                p->run = 1;
            } else
                p->run = 1;      /* a step part: its input set changed */
        }
    }
    if (all)   /* the script's head changed: every step part of the new kit runs */
        for (i = 0; i < b.n; i++)
            if (is_section(b.l[i].path, &sec) && strcmp(sec, "all") && strncmp(sec, "copy-", 5)) {
                ud_part *p = part_of(r, sec);
                if (!p) goto out;
                p->run = 1;
            }
    rc = 0;
out:
    free(a.l);
    free(b.l);
    free(o);
    return rc;
}

/* the line's path: after the third space (a path may hold spaces) */
static const char *line_path(const char *l)
{
    int k;
    for (k = 0; k < 3 && l; k++) {
        l = strchr(l, ' ');
        if (l) l++;
    }
    return l;
}

/* is path (or a copy# line's kit drawer) the paths-entry or below it; entries are
 * comma separated, each [e, e + n) */
static int under_paths(const char *path, size_t plen, const char *paths)
{
    const char *e = paths;
    while (*e) {
        const char *c = strchr(e, ',');
        size_t n = c ? (size_t)(c - e) : strlen(e);
        if (n && plen >= n && !strncmp(path, e, n) && (plen == n || path[n] == '/')) return 1;
        e += n;
        if (*e == ',') e++;
    }
    return 0;
}

int ud_only(char *text, const char *paths)
{
    char *in = text, *out = text;
    int kept = 0;
    while (*in) {
        char *e = strchr(in, '\n');
        size_t len = e ? (size_t)(e - in) + 1 : strlen(in);
        const char *path = line_path(in);
        size_t plen = 0;
        int keep = 0;
        if (path && (size_t)(path - in) < len) {
            const char *end = in + len - (e ? 1 : 0);
            if (!strncmp(path, "copy#", 5)) {
                const char *h = memchr(path + 5, '#', (size_t)(end - path) - 5);
                path += 5;
                plen = h ? (size_t)(h - path) : 0;
            } else if (strncmp(path, "install.dos#", 12) && strncmp(path, "handed#", 7))
                plen = (size_t)(end - path);
            keep = plen && under_paths(path, plen, paths);
        }
        if (keep) {
            if (out != in) memmove(out, in, len);
            out += len;
            kept++;
        }
        in += len;
    }
    *out = 0;
    return kept;
}

unsigned long ud_kb(const ud_part *p)
{
    unsigned long kb = (p->bytes + 1023) / 1024;
    return (p->run && kb == 0) ? 1 : kb;
}
