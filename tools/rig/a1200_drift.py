#!/usr/bin/env python3
"""a1200_drift.py -- does a real Amiga hold what the kits in build/dist would install: the base and every add-on.

   AMI_HOST=<ip> AMI_PORT=<port> AMI_TOKEN=<key> python3 -I tools/rig/a1200_drift.py [--dist DIR] [--nofpu] [--only ARCHIVE]...

--only compares just the named packages (build/dist names, e.g. upkg-perl), to finish a run the network ended.

Read only. For every package of dist/packages.txt with a record on the machine (packages.txt column `record`) it compares
  - the version in the installed VERSIONS with the kit's,
  - the md5 (UP-Term:bin/md5sum over ami.py) of every file the Copy lines of the kit's own install.dos lay down, at the
    place they lay it. A file that is the user's once it is there (USER_OWNED, icons) is checked for existence only. A
    Copy inside an If is a choice of the install: its file may be absent, but not different.
A package recorded under an old name (dist/package-renames.txt) or as the development package up-winner is drift.
The kit's ixemul.library (the soft-float one with --nofpu) and ixnet.library are checked in LIBS:.

A kit that is missing or older than its sources proves nothing, so that package is REFUSED, not compared: stale_kit().

Prints a line per drift or refusal, the packages that are not installed, and a summary. Exit status: 0 current, 1 drift,
2 refused (also when the machine does not answer or has no UP-Term).

Not seen: what install.dos writes or edits itself (Startup-Sequence blocks, $variables in Copy lines such as the patched
icon.library), what a package downloads (uhc, AmiSSL), and what the user wrote into a USER_OWNED file."""
import hashlib, os, pathlib, re, subprocess, sys
HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
import paths, pkgs

AMI = HERE / "ami.py"
CHUNK = 12           # files per md5sum call, and
CHUNK_CHARS = 400    # their length (command line length)
MD5 = "UP-Term:bin/md5sum"
# Files the base kit copies from dist/ rather than build/amiga, for the rigs' kit set (kitset.derive, RIG-SOLIDWIN).
# solidwin/SolidWin is Thomas Rapp's binary the kit ships unchanged (Copy solidwin/SolidWin C:SolidWin).
DIST_SOURCES = ("keymap", "solidwin/SolidWin")
# Settings the user edits after the install, by file name in the kit. The keymap is not one: the user's own rows live in
# ENVARC:up-term/keymap.user, so the installed keymap must equal the kit's.
USER_OWNED = ("bar.conf", "screenrc", "tmux.conf", "vshrc", "banner", "up-term.conf", "upkg.conf")
RECORD_FILES = ("VERSIONS", "MANIFEST")   # they name the build's date and commit; the version is compared on its own
DEV_PACKAGES = ("up-winner",)             # Winner's development package: no row, no rename
# Parts of this repository and its siblings that go into no kit: a change there does not make a kit stale.
NOT_IN_KITS = ("thoughts", "tests", "tools/test_*", "tools/rig", "CLAUDE.md", "RULES.md", "CONTRIBUTING.md", ".claude", ".github")
# Media the kit lays in the UP-Term: drawer (install.dos `Copy share/updemo/earth.anim UP-Term:share/updemo`), by path in the
# drawer -> file in dist/. A rig whose UP-Term: tree predates one of these shows UPDemo's coded fallback, not the media
# (RIG-DRIFT-MEDIA, rig 91, 2026-11-03: no earth.anim, the kitty scene judged on the wrong picture).
KIT_MEDIA = {"share/updemo/earth.anim": "updemo/earth.anim",
             "share/updemo/fjord.png": "updemo/fjord.png",
             "share/updemo/kanim-stream.bin": "updemo/kanim-stream.bin",
             "share/updemo/photo.png": "updemo/photo.png"}


def copy_lines(install_dos_text):
    """[(inside an If, [source], destination, ALL given)] for every Copy line of an install.dos."""
    out, depth = [], 0
    for line in install_dos_text.splitlines():
        words = [q or w for q, w in re.findall(r'"([^"]*)"|(\S+)', line)]
        first = words[0].lower() if words else ""
        if first in ("if", "endif"):
            depth += 1 if first == "if" else -1
        if first != "copy":
            continue
        args = [w for w in words[1:] if w.upper() not in ("CLONE", "QUIET", "ALL", ">NIL:")]
        if len(args) > 1:
            out.append((depth > 0, args[:-1], args[-1], any(w.upper() == "ALL" for w in words)))
    return out


def join(drawer, name):
    return drawer + ("" if drawer.endswith((":", "/")) else "/") + name


def program_copies(install_dos_text, names):
    """[(name, Amiga path, inside an If)] for the Copy lines, ALL ones aside, whose sources are in `names`. `Copy a b DIR`
    puts every source in DIR; a single source goes to the named file, unless the destination ends in ':' or '/' or the
    script makes it with MakeDir (a drawer)."""
    drawers = {w.strip('"').lower() for line in install_dos_text.splitlines()
               if line.split()[:1] and line.split()[0].lower() == "makedir" for w in line.split()[1:]}
    out = []
    for optional, srcs, dest, whole in copy_lines(install_dos_text):
        drawer = len(srcs) > 1 or dest.endswith((":", "/")) or dest.lower() in drawers
        out += [(s, join(dest, s.rsplit("/", 1)[-1]) if drawer else dest, optional) for s in srcs if s in names and not whole]
    return out


def install_map(install_dos_text, built_names):
    """[(build file name, Amiga path)] from the Copy lines of install.dos whose sources are built programs. Copies of
    drawers (ALL) and sources not built are skipped; a line's other, built sources are still checked."""
    return list(dict.fromkeys((s, p) for s, p, _ in program_copies(install_dos_text, set(built_names))))


def kit_files(files_dir, flat=None, ixemul=None):
    """{Amiga path: (optional, [kit file])} for what the install.dos of the kit drawer `files_dir` lays down. Several kit
    files for one path (the 68000 and 68020 handler) are alternatives. `flat` is the drawer behind Flat:. `ixemul` (the
    base) is the kit library that belongs in LIBS:, where install.dos puts it through a $variable; LIBS: may be several
    drawers, and md5sum reads the first one, the copy in use."""
    text = (files_dir / "install.dos").read_text(encoding="latin-1")
    names = {f.relative_to(files_dir).as_posix() for f in files_dir.rglob("*") if f.is_file()}
    copies = program_copies(text, names)
    for optional, srcs, dest, whole in copy_lines(text):
        for s in (s.rstrip("/") + "/" for s in srcs if whole):
            copies += [(n, join(dest, n[len(s):]), optional) for n in sorted(names) if n.startswith(s)]
    if ixemul:
        copies += [(ixemul, "LIBS:ixemul.library", False), ("libs/ixnet.library", "LIBS:ixnet.library", False)]
    out = {}
    for name, path, optional in copies:
        if path.startswith("$") or name in RECORD_FILES:
            continue
        path = path.replace("UPTREAL:", "UP-Term:")
        if flat and path.startswith("Flat:"):
            path = join(flat, path[len("Flat:"):])
        was, files = out.get(path, (True, []))
        out[path] = (was and optional, files + [files_dir / name])
    return out


def repo(name):
    return ROOT if name == "vtcon" else paths.ports() if name == "upterm-ports" else paths.repo(name)


def changed_since(kit_time, top, commit, only=()):
    """The first file of checkout `top` that the kit (written at `kit_time`) does not hold yet, or None: it differs from
    `commit` and was written, or deleted, after the kit. Raises LookupError when `top` does not have the commit."""
    r = subprocess.run(["git", "-C", str(top), "diff", "--name-only", "--no-renames", "--relative", commit, "--",
                        *(only or ["."]), *(":(exclude)" + n for n in NOT_IN_KITS)], capture_output=True, text=True)
    if r.returncode:
        raise LookupError("%s has no commit %s" % (top, commit))
    for name in r.stdout.splitlines():
        f = top / name
        if not f.exists() or f.stat().st_mtime > kit_time:
            return name
    return None


def stale_kit(row, kit):
    """Why the kit drawer `kit` of a packages.txt row cannot stand for the current sources, or None. Its Files/VERSIONS
    names the commit of every repository it was built from; Patina and Winner come from the commits in tools/<name>.rev.
    shortcut: any later change in upterm-ports makes every kit built from it stale, narrow it per port if that gets in the way."""
    versions = kit / "Files/VERSIONS"
    if not versions.is_file() or not (kit / "Files/install.dos").is_file():
        return "no kit in %s: run make dist" % kit
    when = versions.stat().st_mtime
    head, *parts = [line.split() for line in versions.read_text().splitlines() if line.strip()]
    if head[1] != row["version"]:
        return "the kit is version %s, dist/packages.txt has %s: run make dist" % (head[1], row["version"])
    parts = {p[0]: p[2].replace("+dirty", "") for p in parts}
    if "vtcon" not in parts and "patina" not in parts and "winner" not in parts:
        parts["vtcon"] = head[2].replace("+dirty", "")     # the scripts around a port come from here
    for name in row["consumes"].split(","):
        if parts.get(name, "unknown") == "unknown":
            return "the kit does not say which %s it was built from: run make dist" % name
    for name, commit in parts.items():
        if name in ("patina", "winner"):
            pin = re.search(r"^commit\s+(\S+)", (ROOT / "tools" / (name + ".rev")).read_text(), re.M).group(1)
            if not pin.startswith(commit):
                return "the kit is built from %s %s, tools/%s.rev pins %s: run make dist" % (name, commit, name, pin[:7])
            continue
        only = () if name != "vtcon" or "vtcon" in row["consumes"].split(",") else ("dist/addons/" + row["id"], "dist/common")
        try:
            newer = changed_since(when, repo(name), commit, only)
        except LookupError as e:
            return "cannot date the kit: %s" % e
        if newer:
            return "the kit is older than %s/%s: run make dist" % (name, newer)
    return None


def md5_file(path):
    return hashlib.md5(pathlib.Path(path).read_bytes()).hexdigest()


def parse_md5sum(output):
    """{amiga path: md5} from md5sum's lines; a file md5sum could not open is absent."""
    got = {}
    for line in output.splitlines():
        m = re.match(r"([0-9a-f]{32})\s+(\S.*)$", line)
        if m:
            got[m.group(2).strip()] = m.group(1)
    return got


def amiga_exec(command):
    """The output of an AmigaDOS command on the machine; no answer ends the run, it must not read as "nothing there"."""
    for _ in range(3):    # every command here only reads, so one that a dropped connection ended can run again
        r = subprocess.run([sys.executable, "-I", str(AMI), "exec", command, "120"], capture_output=True)
        out = r.stdout.decode("utf-8", "replace")
        if not r.returncode and out.startswith("rc "):
            break
    else:
        sys.stderr.write("a1200_drift: REFUSED: the Amiga did not answer: %s\n" % r.stderr.decode("utf-8", "replace").strip()[-300:])
        raise SystemExit(2)
    return out.partition("\n")[2]


def amiga_md5s(wanted):
    """{path in lower case: md5} of the files that are there (AmigaDOS ignores case)."""
    got, chunk = {}, []
    def flush():
        if chunk:
            got.update({p.lower(): m for p, m in parse_md5sum(amiga_exec(MD5 + " " + " ".join(chunk))).items()})
            chunk.clear()
    for p in wanted:
        p = '"%s"' % p if re.search(r"[^\w:/.+-]", p) else p    # `[` bare is a pattern character
        if len(chunk) == CHUNK or sum(map(len, chunk)) + len(p) > CHUNK_CHARS:
            flush()
        chunk.append(p)
    flush()
    return got


def verdicts(files, amiga):
    """[(state, Amiga path)] for kit_files(); state same / DIFF / missing / absent (an option that was not installed)."""
    out = []
    for path, (optional, sources) in files.items():
        there = amiga.get(path.lower())
        name = sources[0].name.lower()
        if there is None:
            out.append(("absent" if optional else "missing", path))
        elif name in USER_OWNED or name.endswith(".info") or there in map(md5_file, sources):
            out.append(("same", path))
        else:
            out.append(("DIFF", path))
    return out


def main(argv):
    dist = pathlib.Path(argv[argv.index("--dist") + 1]) if "--dist" in argv else ROOT / "build/dist"
    rows = pkgs.rows()
    only = [argv[i + 1] for i, a in enumerate(argv[:-1]) if a == "--only"]
    unknown = set(only) - {r["archive"] for r in rows}
    if unknown:
        print("REFUSED  no such package: %s" % " ".join(sorted(unknown)))
        return 2
    record = lambda r: r["record"] if r["record"].endswith(":") else r["record"] + "/"
    old = [(o + "/", r["archive"]) for r in rows for o, _ in pkgs.old_record(r)]
    old += [(place + n + "/", None) for n in DEV_PACKAGES for place in ("UP-Term:pkg/", "ENVARC:upkg/")]
    there = amiga_md5s([d + "VERSIONS" for d in [record(r) for r in rows] + [o for o, _ in old]])
    if "up-term:versions" not in there:
        print("REFUSED  no UP-Term:VERSIONS or no %s on the machine: nothing to compare" % MD5)
        return 2
    drift = refused = compared = 0
    for rec, now in old:
        if (rec + "VERSIONS").lower() in there:
            drift += 1
            print("old name %s is still recorded%s" % (rec.rstrip("/"), ", now " + now if now else ": a development package"))
    absent = []
    for r in rows:
        if only and r["archive"] not in only:
            continue
        if (record(r) + "VERSIONS").lower() not in there:
            absent.append(r["archive"])
            continue
        kit = dist / r["archive"]
        why = stale_kit(r, kit)
        if why:
            refused += 1
            print("REFUSED  %s: %s" % (r["archive"], why))
            continue
        compared += 1
        installed = (amiga_exec("Type %sVERSIONS" % record(r)).split() + ["?", "?"])[1]
        if installed != r["version"]:
            drift += 1
            print("version  %s: %s installed, the kit is %s" % (r["archive"], installed, r["version"]))
        flat = None
        if r["id"] == "flat":    # the drawer the user chose: read it, a Flat: that is not assigned would raise a requester
            flat = amiga_exec("Type %sopts/UPTOPTDEST" % record(r)).strip().strip('"')
            flat = flat if re.fullmatch(r"[^:\n]+:[^:\n]*", flat) else "SYS:Flat"    # the install's own default
        ixemul = "libs/ixemul.library" + (".nofpu" if "--nofpu" in argv else "") if r["id"] == "base" else None
        files = kit_files(kit / "Files", flat, ixemul)
        for state, path in verdicts(files, amiga_md5s(files)):
            if state in ("DIFF", "missing"):
                drift += 1
                print("%-8s %s: %s" % (state, r["archive"], path))
        print("done     %s: %d files" % (r["archive"], len(files)), flush=True)
    print("not installed: %s" % (" ".join(absent) or "none"))
    print("%d package(s) compared, %d drift, %d refused: %s"
          % (compared, drift, refused, "REFUSED" if refused else "DRIFT" if drift else "current"))
    return 2 if refused else 1 if drift else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
