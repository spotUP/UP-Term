---
date: 2026-12-13
topic: Release push for UP-Term, Patina, UP-MCC, OpenMUI, HappyCursor, SuperType
tags: [release, handoff]
status: draft
---

# Release-all handoff (2026-12-13)

## Task
Owner request 2026-12-12: get UP-Term, Patina, UP-MCC, OpenMUI, HappyCursor and SuperType ready for release.
Finish line per product: clean merged main, current version + changelog, built release archive, blocker list.
Publishing (tags, releases, making a repo public) needs owner OK each time.

## Done
- UP-Term 1.3 published as Latest: https://github.com/spotUP/vtcon/releases/tag/v1.3 (45 assets; source tag v1.3 in spotUP/UP-Term at 39af7bb1). v1.2 kept.
- Patina v1.5 released (https://github.com/spotUP/patina/releases/tag/v1.5), pinned in UP-Term 85bb214e.
- HappyCursor 1.4 merged, Patina CI fixed, up-mcc readme fixed (RA-6..RA-10, RA-17).
- Kit fixes: dc8e3768 (install_rig flat add-on), 39af7bb1 (test_dist_ipk Flat -> up-flat).

## Critical references
- Ledger: thoughts/spot/todos.md, rows RA-1..RA-18 (around line 5533). Trust it over this file.
- Release notes: thoughts/shared/drafts/2026-12-12-v1.3-release-notes.md
- Release recipe: memory vtcon-release-recipe; kit worktree /private/tmp/claude-501/s/603959511995/scratchpad/kit13 (detached 39af7bb1, ~640 MB; delete once 1.3 is accepted, it is not a registered branch).
- Triage docs: thoughts/shared/release-2026-12-12/*.md

## Next steps (ordered)
1. RA-15: owner eye checks on the 1.3 kit: scroll mode, copper colours AGA + OCS, 68000/68010 install on A500 rig, HappyCursor handoff, scrolling overshoot. Start the rig and open the exact screen first.
2. Re-check known issue "patina-flat stays active after Uninstall" (maybe fixed by PFP-20); edit release notes if fixed.
3. OpenMUI: RA-2 (PR #24 lease push, owner), RA-3 (PR #13 pixel check), RA-4 (merge upstream 1.1b5, build, number release).
4. SuperType: RA-11, RA-12, RA-16 defects; RA-13 packaging; A500 rig check, then private push; RA-18 public export (MIT, fresh one-commit history, internal files excluded).
5. UP-MCC 4.0 release archive + owner OK to publish.

## Notes
- ports kit-main worktree is 3 commits behind origin/main (opkg patch 0063, openmui repins); 1.3 kit does not include them.
- Load limit: one build, emulator or Docker check at a time.
- Commit hook rejects AI attribution trailers.
- 95 stale ledger rows (older than 14 days) still unhandled; ask owner to triage.
