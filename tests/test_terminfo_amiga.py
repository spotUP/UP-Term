#!/usr/bin/env python3
"""B4: TERM describes the window. vtcon declares bce; the AMIGA personality does
not erase to the program's background, so its entry vtcon-amiga is vtcon
without bce. The kit's terminfo (Makefile KIT_TERMINFO) compiles both."""
import os, pathlib, subprocess, sys, tempfile, unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]


class TerminfoAmiga(unittest.TestCase):
    def test_vtcon_amiga_compiles_and_has_no_bce(self):
        with tempfile.TemporaryDirectory() as d:
            env = dict(os.environ, TERMINFO=d)
            for f in ("vtcon", "vtcon-amiga"):
                subprocess.run(["tic", "-x", "-o", d, str(ROOT / "terminfo" / (f + ".terminfo"))],
                               check=True, env=env)
            def caps(n):
                return subprocess.run(["infocmp", "-x", "-1", n], check=True, env=env,
                                      capture_output=True, text=True).stdout
            self.assertIn("\tbce,", caps("vtcon"))
            amiga = caps("vtcon-amiga")
            self.assertNotIn("bce", amiga)
            self.assertIn("pairs#0x7fff", amiga)  # the rest is vtcon's

    def test_vtcon_amiga_has_no_xenl_because_an_amiga_window_wraps_at_once(self):
        # W-N1: nvim in an AMIGA window drew every second row in the window's
        # background. The window wraps at once (console.device): a full row
        # followed by CR LF moves two rows. Measured on the engine, then the entry.
        out = subprocess.run([str(ROOT / "build" / "vtdump"), "4", "3", "amiga"],
                             input=b"abcd\r\nX", check=True, capture_output=True).stdout.decode()
        self.assertEqual(out.splitlines()[:3], ["abcd", "    ", "X   "])
        with tempfile.TemporaryDirectory() as d:
            env = dict(os.environ, TERMINFO=d)
            for f in ("vtcon", "vtcon-amiga"):
                subprocess.run(["tic", "-x", "-o", d, str(ROOT / "terminfo" / (f + ".terminfo"))],
                               check=True, env=env)
            def caps(n):
                return subprocess.run(["infocmp", "-x", "-1", n], check=True, env=env,
                                      capture_output=True, text=True).stdout.split()
            self.assertIn("xenl,", caps("vtcon"))
            amiga = caps("vtcon-amiga")
            self.assertNotIn("xenl,", amiga)
            self.assertIn("am,", amiga)

    def test_an_amiga_window_does_what_its_entry_says(self):
        # upkg browse in an AMIGA window: columns ran together, old text stayed and Down
        # did nothing. The entry had vtcon's hpa, csr, sc and rc, which the window ignores
        # as console.device does, and vtcon's key strings.
        fill = b"".join(b"\x1b[%d;1H%s" % (r + 1, bytes(range(65 + r * 8, 73 + r * 8))) for r in range(5))
        fill += b"\x1b[3;5H"

        def screen(personality, seq):
            return subprocess.run([str(ROOT / "build" / "vtdump"), "10", "5", personality], input=fill + seq + b"*",
                                  check=True, capture_output=True).stdout.splitlines()[:5]
        args = {"cup": [2, 3], "hpa": [6], "vpa": [3], "ech": [3], "ich": [2], "dch": [2], "cub": [2], "cuf": [2],
                "cuu": [1], "cud": [1], "indn": [1], "rin": [1], "rep": [122, 4], "csr": [1, 2]}
        with tempfile.TemporaryDirectory() as d:
            env = dict(os.environ, TERMINFO=d)
            for f in ("vtcon", "vtcon-amiga"):
                subprocess.run(["tic", "-x", "-o", d, str(ROOT / "terminfo" / (f + ".terminfo"))], check=True, env=env)
            gen = pathlib.Path(d) / "16.terminfo"
            subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "gen_16color_terminfo.py"), d, str(gen)],
                           check=True)
            subprocess.run(["tic", "-x", "-o", d, str(gen)], check=True, env=env)
            for term in ("vtcon-amiga", "vtcon-amiga-16color"):
                def tput(cap):  # b"" when the entry does not have it
                    return subprocess.run(["tput", "-T", term, cap] + [str(a) for a in args.get(cap, [])],
                                          env=env, capture_output=True).stdout
                after = {"csr": b"\x1b[3;1H\n", "sc": b"\x1b[1;1H" + tput("rc")}
                for cap in ("cup hpa vpa ech ich dch cub cuf cuu cud indn rin rep csr sc cub1 cuf1 cuu1 "
                            "ed el el1 home clear cr ht cbt ri").split():
                    with self.subTest(term=term, cap=cap):
                        if tput(cap):
                            seq = tput(cap) + after.get(cap, b"")
                            self.assertEqual(screen("amiga", seq), screen("xterm", seq))
                        else:
                            self.assertIn(cap, ("hpa", "csr", "sc"))
                # engine/vtengine.c amiga_key
                for cap, key in (("kcbt", "Z"), ("kcuu1", "A"), ("kcud1", "B"), ("kcuf1", "C"), ("kcub1", "D"), ("kri", "T"),
                                 ("kind", "S"), ("kRIT", " @"), ("kLFT", " A"), ("khlp", "?~"), ("kf1", "0~"),
                                 ("kf10", "9~"), ("kf11", "20~"), ("kf12", "21~"), ("kich1", "40~"), ("kpp", "41~"),
                                 ("knp", "42~"), ("khome", "44~"), ("kend", "45~")):
                    with self.subTest(term=term, cap=cap):
                        self.assertEqual(tput(cap), b"\x9b" + key.encode())
                self.assertEqual((tput("kbs"), tput("kdch1")), (b"\x08", b"\x7f"), term)

    def test_kit_builds_both(self):
        mk = (ROOT / "Makefile").read_text()
        self.assertIn("terminfo/vtcon-amiga.terminfo", mk.split("KIT_TERMINFO :=")[1].splitlines()[0])

    def test_kit_has_16color_entries_made_from_vtcon(self):
        # W46 /colors 16 tells TERM=xterm-16color (vtcon-amiga-16color in an AMIGA
        # window). The kit's entries are vtcon's capabilities with 16 colours and
        # no direct colour; built by the kit rule that make dist runs.
        subprocess.run(["make", "-s", "build/kit-terminfo/stamp"], cwd=ROOT, check=True)
        kit = str(ROOT / "build" / "kit-terminfo")
        for name in ("xterm-16color", "vtcon-amiga-16color"):
            self.assertTrue((ROOT / "build" / "kit-terminfo" / name[0] / name).is_file(), name)
        env = dict(os.environ, TERMINFO=kit)
        def run(*a):
            return subprocess.run(list(a), check=True, env=env, capture_output=True, text=True).stdout
        diff = {l.strip().split(":")[0] for l in run("infocmp", "-x", "-d", "vtcon", "xterm-16color").splitlines()
                if l.startswith("\t")}
        self.assertEqual(diff, {"RGB", "Tc", "colors", "pairs", "setaf", "setab", "Setulc", "setrgbf", "setrgbb"})
        self.assertIn("colors#16,", run("infocmp", "-x", "-1", "xterm-16color").split())
        self.assertEqual(run("tput", "-T", "xterm-16color", "setaf", "12"), "\x1b[94m")
        self.assertEqual(run("tput", "-T", "xterm-16color", "setab", "3"), "\x1b[43m")
        def differs(a, b):
            return {l.strip().split(":")[0] for l in run("infocmp", "-x", "-d", a, b).splitlines() if l.startswith("\t")}
        self.assertEqual(differs("xterm-16color", "vtcon-amiga-16color"), differs("vtcon", "vtcon-amiga"))

    def test_kit_has_xterm_256color_entry(self):
        # Owner decision 2026-10-15: TERM=xterm-256color must resolve on the Amiga
        # (programs that ask for it); the entry ships in the kit like screen's.
        subprocess.run(["make", "-s", "build/kit-terminfo/stamp"], cwd=ROOT, check=True)
        kit = ROOT / "build" / "kit-terminfo"
        self.assertTrue((kit / "x" / "xterm-256color").is_file())
        self.assertTrue((kit / "78" / "xterm-256color").is_file())
        out = subprocess.run(["infocmp", "-x", "-1", "xterm-256color"], check=True, capture_output=True,
                             text=True, env=dict(os.environ, TERMINFO=str(kit))).stdout
        self.assertIn("colors#0x100,", out.split())


if __name__ == "__main__":
    unittest.main()
