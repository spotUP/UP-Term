"""a1200_drift: a machine is "current" only when every installed package, add-ons included, holds the files of the kit it
came from, and that kit is no older than its sources. The machine here is a dict; the kits are small ones made on the spot."""
import contextlib, hashlib, io, os, pathlib, re, shlex, shutil, subprocess, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools/rig"))
import a1200_drift as d

DOS = """Copy vtcon-handler L: CLONE
Copy upprefs C:UP-Term-Prefs CLONE
  Copy tool tool-menu UP-Term:bin CLONE
Copy vsh UP-Term:bin/vsh CLONE
Copy vsh C:vsh CLONE
Copy userland/bin UP-Term:bin ALL CLONE QUIET
Copy keymap ENVARC:up-term/keymap CLONE QUIET
Copy up-console.device DEVS:up-console.device CLONE
"""
NAMES = ["vtcon-handler", "upprefs", "tool", "tool-menu", "vsh", "up-console.device"]
ROWS = {r["id"]: r for r in d.pkgs.rows()}
KITS = {    # id: (install.dos, kit files next to it)
    "base": ("Copy vsh UP-Term:bin/vsh CLONE\nMakeDir >NIL: UP-Term:share/updemo\n"
             "Copy share/updemo/earth.anim UP-Term:share/updemo CLONE QUIET\n"
             "If NOT EXISTS ENVARC:up-term/vshrc\n  Copy vshrc ENVARC:up-term/vshrc CLONE\nEndIf\n"
             "If EXISTS DOpus5:\n  Copy dopus-filetype DOpus5:Filetypes/UP-Term CLONE\nEndIf\n",
             ["vsh", "share/updemo/earth.anim", "vshrc", "dopus-filetype", "libs/ixemul.library",
              "libs/ixemul.library.nofpu", "libs/ixnet.library"]),
    "winner": ("Copy Winner patina-menu UP-Term:bin CLONE\n", ["Winner", "patina-menu"]),
    "flat": ('MakeDir >NIL: "$UPTOPTDEST"\nCopy patina-themes Flat:Themes ALL CLONE QUIET\nCopy patina-flat Flat: CLONE\n',
             ["patina-themes/nord.theme", "patina-flat"]),
}


def pin(name):
    return re.search(r"^commit\s+(\S+)", (ROOT / "tools" / (name + ".rev")).read_text(), re.M).group(1)


class InstallDos(unittest.TestCase):
    def setUp(self):
        self.text = (ROOT / "dist/install.dos").read_text(errors="replace")

    def test_map(self):
        self.assertEqual(d.install_map(DOS, NAMES), [
            ("vtcon-handler", "L:vtcon-handler"), ("upprefs", "C:UP-Term-Prefs"),
            ("tool", "UP-Term:bin/tool"), ("tool-menu", "UP-Term:bin/tool-menu"),
            ("vsh", "UP-Term:bin/vsh"), ("vsh", "C:vsh"), ("up-console.device", "DEVS:up-console.device")])

    def test_real_install_dos_checks_the_keymap_in_envarc_and_env(self):
        got = d.install_map(self.text, list(d.DIST_SOURCES))
        self.assertIn(("keymap", "ENVARC:up-term/keymap"), got)
        self.assertIn(("keymap", "ENV:up-term/keymap"), got)
        self.assertTrue((ROOT / "dist/keymap").is_file())

    def test_every_kit_media_file_exists_and_install_dos_copies_it(self):
        self.assertLessEqual({"share/updemo/kanim-stream.bin", "share/updemo/photo.png"}, set(d.KIT_MEDIA))
        for rel, src in d.KIT_MEDIA.items():
            self.assertGreater((ROOT / "dist" / src).stat().st_size, 0, src)
            self.assertIn("Copy share/%s UP-Term:%s " % (src, rel.rsplit("/", 1)[0]), self.text)

    def test_loads_under_python_isolated_mode(self):
        # The documented run is `python3 -I tools/rig/a1200_drift.py`; -I leaves the script's drawer off sys.path.
        script = pathlib.Path(d.__file__).resolve()
        r = subprocess.run([sys.executable, "-I", "-c", "import runpy, sys; runpy.run_path(sys.argv[1])", str(script)],
                           cwd=script.anchor, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_parse_md5sum(self):
        self.assertEqual(d.parse_md5sum("a" * 32 + "  UP-Term:bin/x y\nmd5sum: nope\n"), {"UP-Term:bin/x y": "a" * 32})


class Machine(unittest.TestCase):
    """base, Winner and the flat look (in Work:Look, the user's choice) installed from kits built from the pinned commits."""

    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.repo, self.dist = self.tmp / "repo", self.tmp / "dist"
        self.repo.mkdir()
        self.git("init", "-q")
        self.source = self.repo / "engine.c"
        self.source.write_text("1")
        self.git("add", "engine.c")
        self.git("-c", "user.name=t", "-c", "user.email=t@t", "commit", "-q", "-m", "x")
        head = self.git("rev-parse", "--short", "HEAD").strip()
        self.files = {}
        for name in KITS:
            self.make_kit(name, head)
            row = ROWS[name]
            record = row["record"] + ("" if row["record"].endswith(":") else "/")
            self.files[record + "VERSIONS"] = (self.dist / row["archive"] / "Files/VERSIONS").read_bytes()
        self.files[ROWS["flat"]["record"] + "/opts/UPTOPTDEST"] = b"Work:Look"
        self.files["UP-Term:bin/vsh"] = b"vsh"
        self.files["UP-Term:share/updemo/earth.anim"] = b"share/updemo/earth.anim"
        self.files["ENVARC:up-term/vshrc"] = b"the user's own"
        self.files["LIBS:ixemul.library"] = b"libs/ixemul.library"
        self.files["LIBS:ixnet.library"] = b"libs/ixnet.library"
        self.files["UP-Term:bin/Winner"] = b"Winner"
        self.files["UP-Term:bin/patina-menu"] = b"patina-menu"
        self.files["Work:Look/patina-flat"] = b"patina-flat"
        self.files["Work:Look/Themes/nord.theme"] = b"patina-themes/nord.theme"
        self.asked = []
        for name, new in (("amiga_exec", self.amiga_exec), ("repo", lambda name: self.repo)):
            self.addCleanup(setattr, d, name, getattr(d, name))
            setattr(d, name, new)

    def git(self, *args):
        return subprocess.run(["git", "-C", str(self.repo), *args], check=True, capture_output=True, text=True).stdout

    def make_kit(self, name, head):
        row, (script, files) = ROWS[name], KITS[name]
        top = self.dist / row["archive"] / "Files"
        for f in files:
            (top / f).parent.mkdir(parents=True, exist_ok=True)
            (top / f).write_text(f)
        (top / "install.dos").write_text(script)
        parts = [(n, pin(n)[:7] if n in ("patina", "winner") else head) for n in row["consumes"].split(",")]
        (top / "VERSIONS").write_text("%s %s %s 2026-12-20 (upterm %s)\n" % (row["archive"], row["version"], head, head)
                                      + "".join("%s main %s\n" % p for p in parts))

    def amiga_exec(self, command):
        there = {p.lower(): data for p, data in self.files.items()}
        program, *args = shlex.split(command)
        self.asked += args
        if program == d.MD5:
            return "".join("%s  %s\n" % (hashlib.md5(there[a.lower()]).hexdigest(), a) if a.lower() in there
                           else "md5sum: %s: No such file\n" % a for a in args)
        self.assertEqual(program, "Type")
        return there.get(args[0].lower(), b"").decode()

    def run_tool(self, *args):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            status = d.main(["--dist", str(self.dist), *args])
        return status, out.getvalue()

    def drift(self, *lines):
        status, out = self.run_tool()
        for line in lines:
            self.assertIn(line + "\n", out)
        self.assertIn("3 package(s) compared, %d drift, 0 refused: DRIFT\n" % len(lines), out)
        self.assertEqual(status, 1)

    def test_current(self):
        """The user's own settings file, an option not installed and add-ons not installed are no drift."""
        status, out = self.run_tool()
        self.assertEqual(status, 0, out)
        self.assertIn("3 package(s) compared, 0 drift, 0 refused: current\n", out)
        self.assertRegex(out, r"(?m)^not installed: .*\bupkg-nvim\b")
        self.assertEqual([a for a in self.asked if a.startswith("Flat:")], [], "an unassigned Flat: raises a requester")

    def test_stale_winner(self):
        self.files["UP-Term:bin/Winner"] = b"old"
        self.drift("DIFF     upkg-winner: UP-Term:bin/Winner")

    def test_stale_flat_in_the_drawer_the_user_chose(self):
        self.files["Work:Look/patina-flat"] = b"old"
        del self.files["Work:Look/Themes/nord.theme"]
        self.drift("DIFF     upkg-patina: Work:Look/patina-flat", "missing  upkg-patina: Work:Look/Themes/nord.theme")

    def test_base_file_and_library(self):
        self.files["UP-Term:share/updemo/earth.anim"] = b"old"
        self.files["LIBS:ixemul.library"] = b"libs/ixemul.library.nofpu"
        self.drift("DIFF     up-term: UP-Term:share/updemo/earth.anim", "DIFF     up-term: LIBS:ixemul.library")
        self.files["UP-Term:share/updemo/earth.anim"] = b"share/updemo/earth.anim"
        self.assertEqual(self.run_tool("--nofpu")[0], 0)

    def test_an_installed_option_is_compared(self):
        self.files["DOpus5:Filetypes/UP-Term"] = b"old"
        self.drift("DIFF     up-term: DOpus5:Filetypes/UP-Term")

    def test_version(self):
        self.files["UP-Term:pkg/upkg-winner/VERSIONS"] = b"upkg-winner 0.9 abc 2026-01-01\n"
        self.drift("version  upkg-winner: 0.9 installed, the kit is " + ROWS["winner"]["version"])

    def test_old_name_and_development_package(self):
        old = d.pkgs.old_record(ROWS["nvim"])[0][0]
        self.files[old + "/VERSIONS"] = self.files["UP-Term:pkg/up-winner/VERSIONS"] = b"x 1.0\n"
        self.drift("old name %s is still recorded, now upkg-nvim" % old,
                   "old name UP-Term:pkg/up-winner is still recorded: a development package")

    def refused(self, line):
        status, out = self.run_tool()
        self.assertRegex(out, line)
        self.assertNotIn("current", out)
        self.assertEqual(status, 2)

    def test_kit_missing(self):
        shutil.rmtree(self.dist / "upkg-winner")
        self.refused(r"(?m)^REFUSED  upkg-winner: no kit in .*: run make dist$")

    def test_kit_older_than_its_sources(self):
        later = (self.dist / "up-term/Files/VERSIONS").stat().st_mtime + 10
        self.source.write_text("2")
        os.utime(self.source, (later, later))
        self.refused(r"(?m)^REFUSED  up-term: the kit is older than \S+/engine\.c: run make dist$")

    def test_a_later_change_to_a_tool_test_leaves_the_kit_current(self):
        test = self.repo / "tools/test_x.py"
        test.parent.mkdir()
        test.write_text("1")
        self.git("add", "tools/test_x.py")
        later = (self.dist / "up-term/Files/VERSIONS").stat().st_mtime + 10
        os.utime(test, (later, later))
        self.assertEqual(self.run_tool()[0], 0)

    def test_kit_from_another_commit_than_the_pin(self):
        f = self.dist / "upkg-winner/Files/VERSIONS"
        f.write_text(f.read_text().replace(pin("winner")[:7], "0000000"))
        self.refused(r"(?m)^REFUSED  upkg-winner: the kit is built from winner 0000000, tools/winner\.rev pins ")

    def test_only_the_named_package_is_compared(self):
        self.files["UP-Term:bin/vsh"] = b"old"
        rc, out = self.run_tool("--only", "upkg-winner")[:2]
        self.assertEqual(rc, 0, out)
        self.assertIn("1 package(s) compared", out)
        self.assertEqual(self.run_tool("--only", "upkg-nosuch")[0], 2)

    def test_no_upterm_on_the_machine(self):
        self.files.clear()
        self.refused("^REFUSED  no UP-Term:VERSIONS")


class NoAnswer(unittest.TestCase):
    def test_no_answer_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            ami = pathlib.Path(tmp) / "ami.py"
            ami.write_text("import sys; sys.exit('no connection')")
            self.addCleanup(setattr, d, "AMI", d.AMI)
            d.AMI = ami
            err = io.StringIO()
            with contextlib.redirect_stderr(err), self.assertRaises(SystemExit) as stop:
                d.main([])
        self.assertEqual(stop.exception.code, 2)
        self.assertIn("did not answer", err.getvalue())

    def test_a_dropped_connection_is_tried_again(self):
        with tempfile.TemporaryDirectory() as tmp:
            ami, mark = pathlib.Path(tmp) / "ami.py", pathlib.Path(tmp) / "mark"
            ami.write_text("import os, sys\nif not os.path.exists(%r):\n    open(%r, 'w').close()\n    sys.exit('timed out')\n"
                           "print('rc 0\\nhello')\n" % (str(mark), str(mark)))
            self.addCleanup(setattr, d, "AMI", d.AMI)
            d.AMI = ami
            self.assertEqual(d.amiga_exec("Echo hello").strip(), "hello")

    def test_a_pattern_character_is_quoted(self):
        self.addCleanup(setattr, d, "amiga_exec", d.amiga_exec)
        asked = []
        d.amiga_exec = lambda command: asked.append(command) or ""
        d.amiga_md5s(["UP-Term:bin/[", "C:vsh"])
        self.assertEqual(asked, [d.MD5 + ' "UP-Term:bin/[" C:vsh'])


if __name__ == "__main__":
    unittest.main()
