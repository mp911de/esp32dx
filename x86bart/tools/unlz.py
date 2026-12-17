import struct,sys
exe=open(sys.argv[1],'rb').read()
_,last,pages,nrel,hdr,minx,maxx,ss,sp,ck,ip,cs,relo=struct.unpack_from('<13H',exe,0)
lm=exe[hdr*16:]
ld=cs*16
iip,ics,isp,iss,csize,incsize,dsize,cksum=struct.unpack_from('<8H',lm,ld)
p=ld+0x158;rel=[];seg=0;off=0
while True:
  span=lm[p];p+=1
  if span==0:
    span=struct.unpack_from('<H',lm,p)[0];p+=2
    if span==0:seg+=0xfff;continue
    if span==1:break
  off+=span;seg+=(off&~0xf)>>4;off&=0xf;rel.append((off,seg))
class B:
  def __init__(s,d):s.d=d;s.p=0;s.load();
  def load(s):s.w=struct.unpack_from('<H',s.d,s.p)[0];s.p+=2;s.n=16
  def bit(s):
    b=s.w&1;s.w>>=1;s.n-=1
    if s.n==0:s.load()
    return b
  def byte(s):v=s.d[s.p];s.p+=1;return v
b=B(lm);o=bytearray()
while True:
  if b.bit():o.append(b.byte());continue
  if not b.bit():
    ln=b.bit()*2;ln+=b.bit();ln+=2;span=b.byte()-0x100
  else:
    lo=b.byte();hi=b.byte();span=lo|((hi&~7)<<5)|0xe000;span-=0x10000;ln=(hi&7)+2
    if ln==2:
      ln=b.byte()
      if ln==0:break
      if ln==1:continue
      ln+=1
  for _ in range(ln):o.append(o[span])
print('unpacked %x bytes, %d relocations, entry %x:%x stack %x:%x'%(len(o),len(rel),ics,iip,iss,isp),file=sys.stderr)
open(sys.argv[2],'wb').write(o)
with open(sys.argv[3],'w') as f:
  f.write('entry %x %x\nstack %x %x\n'%(ics,iip,iss,isp))
  for x,y in rel:f.write('%x %x\n'%(y,x))
