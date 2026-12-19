# ncloop.sh: fresh boot of rig 9 per run, null catcher installed, installer case "shell"; stops at first trapped fault (rig left running)
. /private/tmp/claude-501/s/501134551527/scratchpad/r9env.sh
export UPTERM_KIT=$S/crashkit; N=$S/nc; O=$N/ncloop.txt; R=/Users/spot/Code/UP-Term/build/rig9; L=$R/logs/fs-uae.log.txt
PU="bdddd4-next: old-name install crash, null catcher"
W="python3 build/wasabi/wasabi --host 127.0.0.1 --port 1242 --key rigwasabi"
cnt(){ c=$(grep -c "$1" $2 2>/dev/null); echo ${c:-0}; }
for n in $(seq 1 16); do
  grep -q "^RUN $n " $O 2>/dev/null && continue
  python3 tools/rig/rig.py stop --keep --purpose "$PU" >/dev/null 2>&1
  timeout 900 python3 tools/rig/rig.py start --max --purpose "$PU" > $N/nc-$n.boot.log 2>&1; b=$?
  if [ $b != 0 ] || ! timeout 25 ${=W} ping >/dev/null 2>&1; then echo "SKIP $n $(date +%H:%M:%S) boot failed rc $b" >> $O; continue; fi
  cp $N/nullcatch $N/segwatch.rexx $R/vtc/
  timeout 25 ${=W} run "VTC:nullcatch" > $N/nc-$n.inst 2>&1
  vec=$(timeout 25 ${=W} rexx "say c2x(import('00000010'x,4))" 2>&1 | head -1)
  s0=$(cnt '^NC ' $R/serial.log); r0=$(cnt 'CPU reset' $L); f0=$(cnt 'Illegal instruction\|A-Trap\|Exception [0-9]' $L)
  (timeout 200 ${=W} run "SYS:Rexxc/rx VTC:segwatch.rexx" > $N/nc-$n.seg 2>&1) &
  sleep 2
  PYTHONUNBUFFERED=1 timeout 400 python3 tools/rig/patina_oldname_rig.py $S/oldam/Amarchy $S/install.dos.agent shell > $N/nc-$n.log 2>&1; r=$?
  sleep 8
  timeout 25 ${=W} ping >/dev/null 2>&1; pg=$?
  hd=$(timeout 25 ${=W} rexx "say c2x(import('$vec'x,12))" 2>&1 | head -1)
  s1=$(cnt '^NC ' $R/serial.log); r1=$(cnt 'CPU reset' $L); f1=$(cnt 'Illegal instruction\|A-Trap\|Exception [0-9]' $L)
  v=CLEAN; { [ $r1 != $r0 ] || [ $f1 != $f0 ] || [ $pg != 0 ]; } && v=CRASH; [ $s1 != $s0 ] && v=TRAPPED
  echo "RUN $n $(date +%H:%M:%S) $v rc=$r ping=$pg vec=$vec head=$hd serialNC=$s0>$s1 resets=$r0>$r1 faults=$f0>$f1 | $(tail -1 $N/nc-$n.log | cut -c1-60)" >> $O
  if [ $v != CLEAN ]; then
    cp $R/serial.log $N/nc-$n.serial; cp $L $N/nc-$n.fs-uae.log
    timeout 40 ${=W} rexx "say c2x(import('$vec'x,3200))" > $N/nc-$n.block 2>&1
    timeout 40 ${=W} ps > $N/nc-$n.ps 2>&1
    echo "STOPPED-ON-HIT $n $(date +%H:%M:%S)" >> $O; exit 0
  fi
done
python3 tools/rig/rig.py stop --keep --purpose "$PU" > $N/nc-stop.log 2>&1
echo "DONE $(date +%H:%M:%S)" >> $O
