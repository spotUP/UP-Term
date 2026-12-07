#!/usr/bin/env python3
"""The rig idle watchdog counts the owner's input to the rig window as activity (RIG-IDLE-OWNER-INPUT, 2026-11-27).

An eye-check rig was stopped twice while the owner typed and clicked in its FS-UAE window: only commands to the rig
touched the idle clock. rig.owner_input decides from HIDIdleTime and the frontmost app's pid; the watchdog touches
the command stamp when it says yes."""
import pathlib, sys, unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/rig"))
import rig


class OwnerInput(unittest.TestCase):
    def test_recent_input_with_the_rig_window_in_front_is_activity(self):
        self.assertTrue(rig.owner_input(3.0, 4242, {4242}))

    def test_input_in_another_app_is_not_activity(self):
        self.assertFalse(rig.owner_input(3.0, 778, {4242}))

    def test_rig_in_front_but_no_input_for_a_check_period_is_not_activity(self):
        self.assertFalse(rig.owner_input(rig.WATCHDOG_EVERY + 1.0, 4242, {4242}))

    def test_unknown_idle_time_or_no_emulator_is_not_activity(self):
        self.assertFalse(rig.owner_input(None, 4242, {4242}))
        self.assertFalse(rig.owner_input(3.0, None, set()))


if __name__ == "__main__":
    unittest.main()
