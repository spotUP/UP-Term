#!/usr/bin/env python3
"""RIG-A500-DEFAULT-TIMEOUT (2026-12-07): installer_rig's `rig.py start` on rig 43 hit assign_rig's 700 s timeout while
an ensure_current reboot ran a nested `rig.py start --keep-sys`. subprocess.run killed only its direct child, so the
nested start lived on as an orphan (ppid 1) and kept booting the rig after the caller's stop."""
import os, pathlib, subprocess, sys, tempfile, time, unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/rig"))
import assign_rig, rig


def alive(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    # a zombie (killed, not yet reaped by launchd) counts as gone
    st = subprocess.run(["ps", "-o", "stat=", "-p", str(pid)], capture_output=True, text=True).stdout.strip()
    return bool(st) and not st.startswith("Z")


class TimeoutKillsTheWholeStart(unittest.TestCase):
    def test_a_timed_out_start_leaves_no_orphaned_nested_start(self):
        d = tempfile.mkdtemp()
        pidfile = pathlib.Path(d) / "grandchild.pid"
        # the child spawns a grandchild the way rig.reboot does (subprocess, same group), then outlives the timeout
        code = ("import subprocess, sys, time\n"
                "g = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'])\n"
                "open(%r, 'w').write(str(g.pid))\n"
                "time.sleep(60)\n" % str(pidfile))
        with self.assertRaises(subprocess.TimeoutExpired):
            assign_rig.run_group([sys.executable, "-c", code], timeout=3)
        gpid = int(pidfile.read_text())
        deadline = time.time() + 5
        while alive(gpid) and time.time() < deadline:
            time.sleep(0.1)
        self.assertFalse(alive(gpid), "the nested start survived the timeout as an orphan")

    def test_a_failing_start_still_raises_called_process_error(self):
        with self.assertRaises(subprocess.CalledProcessError):
            assign_rig.run_group([sys.executable, "-c", "raise SystemExit(3)"], timeout=10)
        assign_rig.run_group([sys.executable, "-c", "pass"], timeout=10)


class StallAfterEarlyWasabid(unittest.TestCase):
    def test_a_boot_stuck_after_the_early_wasabid_start_is_frozen_before_the_cap(self):
        text = "go started\nwasabid started\nearly wasabid start (before the kit blocks)\nkit shadows done\n"
        self.assertTrue(rig.boot_frozen(text, since_change=rig.BOOT_STALL, elapsed=300))
        self.assertFalse(rig.boot_frozen(text, since_change=rig.BOOT_STALL - 1, elapsed=300))

    def test_the_last_line_wasabid_started_still_waits_for_the_answer(self):
        self.assertFalse(rig.boot_frozen("go started\nwasabid started\n", since_change=rig.BOOT_STALL * 2, elapsed=300))


if __name__ == "__main__":
    unittest.main()
