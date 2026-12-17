import os,re,struct,collections
X=os.environ['WORK']+'/'
m=open(X+'run/loop/mem.bin','rb').read();LO,HI=0x21e90,0x4b4c0
m2=open(X+'run/disk2/mem.bin','rb').read()
w=lambda b,a:b[a]|b[a+1]<<8
R=set();a=LO
while a<HI-1:
  if m[a]!=m2[a+0xd0] and (w(m2,a+0xd0)-w(m,a))&0xffff==0xd:R.add(a);a+=2
  elif m[a+1]!=m2[a+0xd1] and m[a]==m2[a+0xd0] and (w(m2,a+0xd0)-w(m,a))&0xffff==0xd:R.add(a);a+=2
  else:a+=1
T={}
for r in 'menu','loop':
  for l in open(X+f'run/{r}/trace.txt'):
    a,c,k=l.split();a=int(a,16);c=int(c,16);k=int(k)
    if LO<=a<HI and 0x21e9<=c<0x4b4c:
      T[a]=(c,k|T.get(a,(0,0))[1])
segs=collections.Counter(c for c,k in T.values())
# far calls whose segment is a code segment or plausible relocation
far=[(struct.unpack('<HH',m[x+1:x+5]),x) for x in range(LO,HI-5) if m[x]==0x9a and x+3 in R]
cnt=collections.Counter(s for (o,s),x in far if 0x21e9<=s<0x4b4c)
S=set(segs)
for (o,s),x in far:
  if 0x21e9<=s<0x4b4c:S.add(s)
S=sorted(S);print('code segments',[hex(s)+':'+str(segs[s])+':'+str(cnt[s]) for s in S])
seeds=set();
for a,(c,k) in T.items():
  if k&1:seeds.add(('proc',c,a-c*16))
  elif k:seeds.add(('entry',c,a-c*16))
  if 0: pass
for (o,s),x in far:
  if s in S and LO<=s*16+o<HI:seeds.add(('proc',s,o))
import bisect
n=0
for x in re.finditer(rb'\x55(?:\x89\xe5|\x8b\xec)|\xc8..\x00',m[LO:HI],re.S):
  a=x.start()+LO
  if x[0][0]==0xc8 and a not in T: continue
  i=bisect.bisect_right(S,a>>4)-1;c=S[i];o=a-c*16
  if o>0xffff:continue
  while o<0 and i>0:i-=1;c=S[i];o=a-c*16
  if a in T and T[a][0]!=c:c=T[a][0];o=a-c*16
  if any(s[2]+s[1]*16==a for s in seeds):continue
  seeds.add(('proc',c,o));n+=1
seeds.add(('entry',0x21e9,0)) if 0 else None
with open(X+'seeds.txt','w') as f:
  f.write(f'range {LO:x} {HI:x}\n')
  import os
  for k in sorted({int(l,16) for l in open(X+'bad.txt')} if os.path.exists(X+'bad.txt') else ()):f.write('bad %x %x\n'%(k>>16,k&0xffff))
  for s in sorted(seeds):f.write('%s %x %x\n'%s)
print(len(seeds),'seeds',n,'prologues',len(T),'traced')
import json;json.dump({str(a):v for a,v in T.items()},open(X+'traced.json','w'))
