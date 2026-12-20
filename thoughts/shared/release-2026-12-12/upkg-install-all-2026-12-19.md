# upkg install --all / Shift+I / Shift+U on a clean rig (2026-12-19)

Row: UPKG-INSTALL-ALL-RIG8. Script: `tools/rig/upkg_install_all_rig.py`. Rig 9, `--max`, no add-ons installed before
the runs. `upkg version 0.9.0, based on opkg 0.9.0`; the md5 of upkg (687d30ae99ba7b7412f22c8dd99f50a2), upkg-ui
(0e01495de33c6f4c2eef99f82fa9ae39) and upkg-ask (2d823d56136718531fe973565c9ca37b) on the rig equals the host files.

## Verdicts

| Check | Verdict | Proving line |
|---|---|---|
| A. Shift+U count | FAIL | `[FAIL] 4 Shift+U asks "Update all 2 add-ons?" Update all 4 add-on`; `list-upgradable` gives 2 |
| B. Shift+I order and count | PASS | `[PASS] 4 Shift+I asks "Install all 3 add-ons? Total download: 4.2 KB."`, then `Yes installs all 3` |
| B. question during Shift+I | FAIL | `4 browse recorded answer`: `up-iaask 1.3 ans=`, asked=False |
| Question during `install --all` | FAIL (runs 3 and 6) | `up-iaask 1.0 ans=` |
| Item 1. `upgrade` takes a `<PATH` default unasked | PASS (12 of 12, run 5) | `up-iaask 1.1 ans=Green42`, `up-iaask 1.2 ans=Green42`, nothing asked |

With the recorded answer deleted, the 1.3 upgrade asks once and Return takes the `<PATH` value. Update All itself
upgrades the right 2 packages; only the dialog, the total size (5.3 KB, doubled) and the list are wrong.

## Cause A: one row per version, not per package

The suspicion that add-ons left on rig 8 were counted is wrong: the fault shows on a clean rig.
The browse `all` text comes from `upkg_browse_list(0)` (`libopkg/opkg_cmd.c:1172`), which prints one line per package
version: the installed 1.0 and the feed's 1.1. `upkg_rows_parse` (`libopkg/upkg_rows.c:82-143`) makes a row of every line
and marks each one UPGRADE by name, so `upkg_rows_bulk_names` (`upkg_rows.c:302`) counts it twice. The screen showed
up-iaplain1 and up-iaplain2 listed twice each, one of them without a description.

Proposed patch (not built): in `upkg_rows_parse`, when the name equals the previous row's name, update that row instead
of adding one. The later line wins; keep the description that is not empty. The text is sorted by name, so comparing
with the previous row is enough. Check: a `rows_test.c` case with `NAME - 1.0` and `NAME - 1.1 - desc`, expecting one
row, its description and a bulk count of 1.

## Cause B: the question's child process loses its stdin

`static int lock_fd;` (`libopkg/opkg_conf.c:46`) starts at 0, but "no lock" is tested as -1.
`opkg_lock_close_in_child()` (`opkg_conf.c:699`), called in every vfork child (`xsystem.c:175`), therefore does `close(0)`
when no lock has been taken. `upkg_all_install_cli` (`upkg_all.c:356`) and browse `act_bulk` (`upkg_browse.c:272`) ask
before the lock, so `upkg-ask:58` (`[ ! -t 0 ]`) sees no terminal and takes the defaults silently. A plain
`upkg install` asks from its postinst while locked, so its question does appear. Introduced by patch 0053.

Confidence: from reading the source plus three reproductions. Not proved with a patched build, and the attempt to
measure the child's descriptors on the rig (run 6) did not take effect.

Proposed patch (not built): `static int lock_fd = -1;`. Also set `lock_fd = -1` right after the `close` in
`opkg_unlock()`: today that happens only when the lock file exists and is unlinked. Check: in `install_all.sh`, let the
ask stub record whether descriptor 0 is a terminal, run under a pty.

## Next

Patches 0065 and 0066, build, then `upkg_install_all_rig.py --only 2` and `--only 4`.

## Limits

- The kit guard refused the base install because `build/dist/up-term` is older than `dist/` (`make dist-base` needed).
  The runs used `--rig-base`: the rig's own older UP-Term base (VERSIONS 1.0 5a2b63a3) with the current upkg programs.
- The host checks of upkg were not run; there is no built host binary.

## Rerun with patches 0065 and 0066 (2026-12-19, rig 9, --max, --rig-base)

upkg md5 8ea3ba753946933347d76e6b566336fb (upterm-ports 036b2a2b7), upkg-ui and upkg-ask unchanged. Check 1 PASS,
check 2 PASS (the question is shown once, the typed answer is recorded), check 4 PASS (Shift+U says 2, Shift+I says 3
and shows the question). This proves cause A and cause B. Check 3 was not rerun with this build.
