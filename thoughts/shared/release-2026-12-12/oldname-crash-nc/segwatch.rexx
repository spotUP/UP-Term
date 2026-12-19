/* segwatch: when the AMARCHY port shows up, print its owner's segments and every task; then low memory/port changes */
if ~show('L','rexxsupport.library') then call addlib('rexxsupport.library',0,-30,0)
b=''; p=-1; done=0
say 'START' time() time('E')
do i=1 to 1500
  m=c2x(import('00000000'x,48)); q=show('P','AMARCHY')
  if m~==b | q~=p then do; say time('E') 'port' q m; b=m; p=q; end
  if q & ~done then do; done=1; call dump; end
  call delay(5)
end
say 'END' time('E')
exit
p4: return c2d(import(d2c(arg(1),4),4))
dump:
  sb=p4(4); o.0=0
  call forbid
  n=p4(sb+392)
  do while p4(n)~=0
    a=p4(n+10); s=import(d2c(a,4),8)
    if left(s,8)=='AMARCHY'||'00'x then do
      t=p4(n+16); call o 'PORTOWNER' d2x(t)
      cli=p4(t+172)*4; if cli~=0 then seg=p4(cli+60)*4; else seg=p4(p4(t+128)*4+12)*4
      do while seg~=0; call o 'SEG' d2x(seg+4) d2x(p4(seg-4)-8); seg=p4(seg)*4; end
    end
    n=p4(n)
  end
  do l=406 to 420 by 14
    n=p4(sb+l)
    do while p4(n)~=0
      a=p4(n+10); call o 'TASK' d2x(n) d2x(p4(n+58)) d2x(p4(n+62)) c2d(import(d2c(n+9,4),1)) translate(import(d2c(a,4),28),' ','00'x)
      n=p4(n)
    end
  end
  call permit
  do k=1 to o.0; say o.k; end
  return
o: k=o.0+1; o.k=arg(1); o.0=k; return
