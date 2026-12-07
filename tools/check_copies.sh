#!/bin/bash
# check_copies.sh -- every file under copper/ whose first line says "copied unchanged from spotUP/<Repo> <file> at
# commit <sha>" must equal that file at that commit in the source repo ($CODE/<Repo>, CODE default ~/Code), line 1
# left out. [WARN] when the source repo's HEAD has a newer commit touching the file (copy it again).
# Exit 1 on a difference or a missing source. Run by hand or `make check-copies`; not part of the build.
CODE=${CODE:-$HOME/Code}
dir=$(cd "$(dirname "$0")/.." && pwd)
rc=0
for copy in "$dir"/copper/*; do
    head -1 "$copy" | grep -q 'copied unchanged from spotUP/' || continue
    set -- $(head -1 "$copy" | sed -n 's|.*copied unchanged from spotUP/\([^ ]*\) \([^ ]*\) at commit \([0-9a-f]*\).*|\1 \2 \3|p')
    name=copper/$(basename "$copy")
    if [ $# -ne 3 ]; then echo "[ERROR] $name: unreadable copy header"; rc=1; continue; fi
    repo=$1 file=$2 sha=$3 src="$CODE/$1"
    if ! git -C "$src" cat-file -e "$sha:$file" 2>/dev/null; then
        echo "[ERROR] $name: $repo $file at $sha not found in $src"; rc=1; continue
    fi
    if diff <(git -C "$src" show "$sha:$file") <(tail -n +2 "$copy") >/dev/null; then
        echo "[OK] $name = $repo $file at $sha"
    else
        echo "[ERROR] $name differs from $repo $file at $sha"; rc=1
    fi
    newer=$(git -C "$src" log --oneline "$sha..HEAD" -- "$file" 2>/dev/null | head -1)
    [ -n "$newer" ] && echo "[WARN] $name: $repo HEAD has a newer $file ($newer), copy it again"
done
exit $rc
