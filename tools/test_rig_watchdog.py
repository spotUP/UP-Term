"""The rig watchdog (S94-STALE-GUARD, session lifetime 2026-12-20): rig.py watchdog_step stops a rig only when its
owner session is gone; session_pid takes CLAUDE_PID. Also the stamp/flag helpers in paths.py that ami.py writes."""
import os
import pathlib
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "rig"))
import rig  # noqa: E402

fails = 0


def check(cond, what):
    global fails
    if not cond:
        fails += 1
        print("FAIL:", what)


# No idle timer (owner 2026-12-20): only a dead owner session stops a rig; rig 1 never; a live or unrecorded owner never.
def run(rig_n, dead):
    calls = []
    return rig.watchdog_step(rig_n, dead, lambda: calls.append(1)), len(calls)

check(run(7, True) == (True, 1), "dead owner stops the rig once")
check(run(7, False) == (False, 0), "live owner: the rig stays, however long idle")
check(run(1, True) == (False, 0), "rig 1 is never stopped")
check(not hasattr(rig, "idle_minutes"), "the idle timer is gone")

with tempfile.TemporaryDirectory() as d:
    p = pathlib.Path(d)
    check(rig.paths.last_command(p) is None, "no stamp before a command")
    rig.paths.touch_command(p)
    check(rig.paths.last_command(p) is not None, "touch_command writes the stamp")
    check(not rig.paths.long_run_active(p), "no flag, no long run")
    with rig.paths.long_run(p):
        check(rig.paths.long_run_active(p), "long_run holds the flag inside the block")
    check(not rig.paths.long_run_active(p), "long_run clears the flag after the block")
    (p / "long-run").write_text("999999999\n")
    check(not rig.paths.long_run_active(p), "a dead holder's flag is stale")

check(not rig.owner_gone(None) and not rig.owner_gone(os.getpid()), "no pid or a live pid is not gone")
import subprocess  # noqa: E402
dead = subprocess.Popen(["true"]); dead.wait()
check(rig.owner_gone(dead.pid), "an exited pid is gone")

import unittest.mock as _m  # noqa: E402
with _m.patch.dict(os.environ, {"CLAUDE_PID": str(os.getpid())}):
    check(rig.session_pid() == os.getpid(), "session_pid takes a live CLAUDE_PID")
with _m.patch.dict(os.environ, {"CLAUDE_PID": str(dead.pid)}):
    check(rig.session_pid() != dead.pid, "a dead CLAUDE_PID is not taken")

print("FAILED %d" % fails if fails else "ok")
sys.exit(1 if fails else 0)
