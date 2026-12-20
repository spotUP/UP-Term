# upkg checks on the current full kit (2026-12-20, rig 7)

Kit: `build/up-term-full.lha` of 20 Dec 02:42, md5 b9995b0e05add5402a8810c00667c93d, UP-Term main dacbe777.
Rig 7, FS-UAE, KS 3.1, 060 `--max`, fresh boot. Nothing was built.

Same md5 in the archive and in `build/dist/up-term`: upkg 8ea3ba753946933347d76e6b566336fb,
upkg-ui 0e01495de33c6f4c2eef99f82fa9ae39, upkg-ask 2d823d56136718531fe973565c9ca37b,
vtcon-handler ae0d5c11b94d3800ca78da0a5fa7f9cb. After check 1 the rig's UP-Term:VERSIONS read
`UP-Term 1.3 5ef94bcf+dirty 2026-12-20`; check 2 compared the three upkg programs on the rig by md5 (equal).
The feed `build/ipk` matches the archive's package list by name and size, not by md5.

In checks 1 and 2 the scripts ended without their final rig stop, so that the state after the cleanup could be
read. Everything else in their teardown ran.

## 1. Blank rows after a resize (UPKG-RESIZE): PASS, not proof that it is gone

`upkg_browse_extra_rig.py --only RL --rounds 4`: 14 of 14 in the script's own count: 20 drags in an XTERM
window, 20 in an AMIGA window, and five program-set sizes in each. No EVIDENCE block was written.

The miss of 19 December came once in 10 runs. At that rate one more clean run is expected about 9 times in 10 even
when the fault is still there. Cause still unknown.

## 2. Daemon silent after upkg_install_all_rig.py (RIG9-FREEZE-AFTER-UPKG): not reproduced, one run

`--force --only 1 --only 2 --only 4`: PASS 15 of 15. Cleanup ended 12:32:45. `wasabi ps`, asked within the next
10 s, answered with rc 0 by 12:32:55, and again at about 12:33:30 and 12:33:46.

Task list: the only task in `run` is wasabid itself (it is serving the request). All others are in `wait`; no upkg,
upkg-ui or curl is left.

fs-uae used 58-87% CPU right after the cleanup and 71-86% half a minute later, with every other guest task waiting.
So high fs-uae CPU is what this idle `--max` rig shows. The 108% noted on rig 9 does not by itself mean that a guest
task was spinning. The missing answer for 15 s remains unexplained.

Differences from the first time: rig 7, not 9; the kit's base was already installed by check 1; no rig stop at the
end.

## 3. upkg-winner on an old UP-Term (WINNER-SILENT-RC20): PASS

State: a fresh rig boot, whose image carries UP-Term 1.0 (VERSIONS `UP-Term 1.0 5a2b63a3 2026-10-27`,
UP-Term.version `$VER: UP-Term 1.0 (27.10.2026)`). The kit's base was not installed. The upkg programs were the
kit's; the upkg that shipped with 1.0 was not tested. Feed: `build/ipk` over http.

a) `upkg install upkg-winner` in a vsh window, and Install in `upkg browse` (its result box), both show:

    upkg-winner 1.7 needs UP-Term 1.2; this is UP-Term 1.0: install the new UP-Term first
    error: pkg_run_script: package "upkg-winner" preinst script returned status 1.
    error: preinst_configure: Aborting installation of upkg-winner.
    upkg-winner was not installed.

Shell rc 14; the browse box ends with `[ERROR] upkg install upkg-winner (exit 14)`. This text comes from the
package's preinst. ENV:UPTCHECK did not exist afterwards, so the text does not depend on it.

b) UP-Term:VERSIONS deleted: `upkg-winner needs UP-Term 1.2, and UP-Term: has no install record`, rc 14.

c) The path of the original finding, install.dos's own check. VERSIONS was replaced by the kit's (1.3) while
UP-Term.version stayed 1.0, so the preinst passed:

    Configuring upkg-winner.
    upkg-winner needs UP-Term 1.2 or newer. Update UP-Term first.
    error: pkg_run_script: package "upkg-winner" postinst script returned status 20.
    upkg-winner is not completely installed. To try again: upkg install upkg-winner

In all cases UP-Term:bin/Winner was absent afterwards.

Undone: upkg-patina removed after each case, VERSIONS restored (compared equal), upkg.conf put back, rig stopped.
Not tested: the UP-Term: assign missing altogether (upkg itself lives in UP-Term:bin), and the Installer route.

### Side finding

upkg-patina has no needs-base in `dist/packages.txt` (row `flat`), so it has no preinst. On UP-Term 1.0 it is
installed although upkg-winner is refused, and it stays: list-installed shows upkg-patina, and the user reads "Flat
is installed in SYS:Flat: reboot to start the flat look" below the refusal. Whether Patina is meant to work on 1.0
is not known here. If it is not, the fix is needs-base 1.2 in that row.

## Harness findings (not fixed)

- Booting a rig sweeps the folders of other rigs that were idle for over 2 h. My first boot (12:20:26) removed
  build/rig5, build/rig6 and the old build/rig8. Their rig-written files were saved to
  `build/rig-saved/{5,6,8}/20261220-122026`. All three folders exist again, made by others since.
- Two boots at the same moment can sweep each other: rig 8's boot removed build/rig7 during my first one, which
  failed in xdftool. The second try worked.
- The upkg scripts copy upkg from the shared upterm-ports sysroot, which still holds an older build (md5 687d30ae).
  Run as they are, they would have tested the old upkg. These runs pointed UPTERM_PORTS at the kit's programs.
