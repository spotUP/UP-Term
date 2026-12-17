# Ledger triage 2026-12-17 (rows of thoughts/spot/todos.md; read-only, ledger not edited)

Format: row | class | evidence | next step

- 64 SYNCTERM-PORT | BIG | git log: only ANSI-music/RIP commits follow SyncTERM semantics (c21dc2ae, 1217e530); no port in tree | after 1.7; owner scopes (what "port" means: SyncTERM features into UP-Term, or the app itself)
- 1104 UPKG-SPEED | NEEDS-RIG | owner says after 1.7; item (1) partly landed: bbf870d2 (2026-10-21) "Start upkg browse from lists written in one upkg load"; items (2) install chain, (3) cached index not found | after 1.7: A1200/rig timing before/after; reconcile with browse plan rows 1106/1123
- 1105 INSTALL-PROGRESS | BIG | no commit matches progress/percentage | after 1.7; needs upkg/libopkg progress callback + browse programbox
- 2104 ixemul taskdump | NEEDS-RIG | 6289bd25 "rig 62 ixemul v48 run: requester not reproduced on full-tick OS 3.2" weakens the premise; chain start | rerun on a rig with IXEMUL= fixed lib; may close as not-reproducible
- 2106 Shell install on original lib / `//UP-Term` script path in vfork child | NEEDS-RIG | depends on 2104 result; b140e2f2 (vsh subshell processes) is related but not a proof | after 2104
- 2123 land NP_Cli in ixemul-vtcon | NEEDS-OWNER | no NP_Cli commit in UP-Term or ixemul-vtcon; row says "after A" (2104/2106). Question: still wanted now that rig 62 did not reproduce the requester? | blocked by 2104 -> 2106 -> 2123 chain
- 2131 menu in terminal (prompt takeover) | BIG | plan file thoughts/shared/plans/2026-10-26-patina-menu-in-terminal.md is missing from tree; only unrelated menu commits (e5b51939, d0db5590) | locate or rewrite plan, then T1-T6 (multi-day, rig)
- 2133 text menu scroll cue | QUICK(+rig eye check) | cda923fb caps window at 8 rows but no cue marker commit found | add above/below marker in Patina menu draw + test_keymap case; needs owner eye check
- 2145 AM-GUI-THEMES | DONE-ALREADY (likely) | f00ac33f (2026-10-29) "Style > Theme applies the native desktop theme live (R1.7)", plus 0622dde7, f4e785a2, fdb71b63 | verify Style > Theme submenu lists themes on rig, then tick
- 2158 AM-ROADMAP | BIG | multi-phase; P2 status bar plan e5f7e898 exists, amarchy bar 0622dde7 landed | keep as umbrella; split per phase, tick landed ones
- 2188 CREEP-PKGS CP1-CP9 | BIG | plan 2026-10-26-creep-contributor-packages.md exists; no CP commits found (a8e6d20b is only a pkg/sqlite-row merge, 2026-10-26) | after upkg/wb-ui queue
- 2319 GUI-THEMES T19 FAIL (Enter on Theme exits) | NEEDS-RIG | f00ac33f (10-29) postdates the 10-26 failure and probably fixes it; no explicit T19 proof | one A1200/rig eye check, then tick together with 2145
- 2450 all-packages install test | NEEDS-RIG | dist-full kit commits (6cf9bb6d, c5ce2f39) exist but no all-28-ipk install verdict | owner-test per memory "owner tests packages": test only changed packages, or ask owner if full sweep wanted
- 2455 upkg_ask_rig C FAIL (o-umlaut chain) | DONE-ALREADY (likely) | a8d9eb9d "upkg_ask_rig pass C asks all three question kinds" (2026-10-19 by date, may predate the failure; check) and ac3ebad6 | rerun upkg_ask_rig.py C once to confirm, then tick; else chain separator bug is open
- 2461 wasabid KEY_TEXT MapANSI NULL | NEEDS-OWNER/QUICK | build/wasabi is git-ignored (a pin); wasabid.c:2289,2305 still passes NULL (verified by grep); owner already decided fix in our pin then upstream | QUICK: pass the console's keymap (GetKeyMapDefault) to MapANSI; needs wasabi rebuild and a Swedish-keymap rig check; only the upstream offer to creep-ltx/wasabi needs owner OK

Dependencies: ixemul chain 2104 -> 2106 -> 2123. 2145 + 2319 close together. 1104 overlaps browse plan rows 1106/1123. 1105 follows 1104.
Not verified: Patina repo not grepped for 2133/2145 beyond UP-Term log; wasabid.c git state of the pin.
