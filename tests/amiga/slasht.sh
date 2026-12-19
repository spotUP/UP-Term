# slasht.sh: "/T/x" in a vsh script is T:x, with a drawer T in the parent as well (VSH-SLASH-T).
# On a rig with T: assigned elsewhere than SYS:T (T: to RAM:T), copy this file to SYS:C/slasht.sh:
#   1. script:   cd SYS:C; vsh slasht.sh            every line must say [OK]
#   2. also:     cd SYS:C; vsh -c '. slasht.sh'     the same
#   3. prompt:   cd SYS:C; . ./slasht.sh prompt     (typed at a vsh prompt) every line [OK] there too
# No "insert volume" requester may come up in any of them. It makes SYS:T when there is none, and
# removes only its own files.
want=T:
[ "$1" = prompt ] && want=SYS:T/
is() { # is NAME WANT GOT
    if [ "$2" = "$3" ]; then echo "[OK] $1"; else echo "[ERROR] $1: want '$2', got '$3'"; fi
}
here=$(pwd)
C:MakeDir SYS:slt.dir >NIL:
C:MakeDir SYS:T >NIL:
cd SYS:C
rm -f T:slt.* SYS:T/slt.*

echo new > /T/slt.new
is "new file" new "$(cat ${want}slt.new 2>/dev/null)"
[ "$want" = T: ] && is "ixemul reads it back" new "$(cat /T/slt.new 2>/dev/null)"
echo more >> /T/slt.new
is "append" 2 "$(wc -l < ${want}slt.new | tr -d ' ')"

echo assign > T:slt.both
echo parent > SYS:T/slt.both
[ "$want" = T: ] && w=assign || w=parent
read got < /T/slt.both; is "read" $w "$got"
read got < ../T/slt.both; is "../T is the parent's" parent "$got"
echo "got=$w" > ${want}slt.src
. /T/slt.src; is "source" $w "$got"

[ "$want" = T: ] && echo 1 > T:slt.only || echo 1 > SYS:T/slt.only
[ -f /T/slt.only ] && got=yes || got=no; is "test -f" yes $got
[ -d /T ] && got=yes || got=no; is "test -d" yes $got
is "glob" /T/slt.only "$(echo /T/slt.onl*)"
is "subshell" $w "$(read g < /T/slt.both; echo $g)"
cd /T; got=$(pwd); cd ${want%/}; is "cd" "$(pwd)" "$got"; cd SYS:C

# a script by its path: the prompt and "../T" run the parent's, a script's "/T/..." the assign's
echo 'echo assign' > T:slt.run
echo 'echo parent' > SYS:T/slt.run
is "run /T/x" $w "$(/T/slt.run)"
is "run ../T/x" parent "$(../T/slt.run)"

# no volume or assign of that name: the parent's drawer, in a script too
echo dir > /slt.dir/x
is "no such volume" dir "$(cat SYS:slt.dir/x 2>/dev/null)"
[ -e /slt.none/x ] && got=yes || got=no; is "nothing there" no $got

rm -f T:slt.* SYS:T/slt.* SYS:slt.dir/x
C:Delete SYS:slt.dir >NIL:
cd "$here"
