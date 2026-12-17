import struct,sys,os
X=os.environ['WORK']+'/'
PF=os.environ.get('PF')
L=0xf89 if PF else 0xf99;LO=0xf990;D=0xd
img=open(X+('pf/PFTEST.COM' if PF else 'wolf.bin'),'rb').read()
HI=LO+len(img) if PF else 0x314f0
R=[int(a,16)*16+int(b,16) for a,b in (l.split() for l in open(X+('pf/none.rel' if PF else 'wolf.rel')) if not l.startswith(('entry','stack')))]
m1=bytearray(open(sys.argv[1],'rb').read()[:0xa0000])
if PF:m1[LO:LO+len(img)]=img
m2=bytearray(m1);m2[LO+D*16:LO+D*16+len(img)]=m1[LO:LO+len(img)]
for r in R:
  a=LO+D*16+r;struct.pack_into('<H',m2,a,(struct.unpack_from('<H',m2,a)[0]+D)&0xffff)
G=X+os.environ.get('G','g')+'/'
os.makedirs(G,exist_ok=True)
open(G+'mem1.bin','wb').write(m1);open(G+'mem2.bin','wb').write(m2)
segs=set(int(a,16)-L for a,b in (l.split() for l in open(X+('pf/none.rel' if PF else 'wolf.rel')) if not l.startswith(('entry','stack'))))
T={}
for tr in sys.argv[2:]:
  for l in open(tr):
    a,c,k,n=l.split();a=int(a,16);c=int(c,16);k=int(k)
    if LO<=a<HI and L<=c<=HI>>4 and 0<=a-c*16<0x10000:T[a]=(c,k|T.get(a,(0,0))[1])
BAD=[] if PF else [(0x1ee3,0x25c),(0x1ee3,0x2b0),(0x2950,0x188f)]
EXTRA=[] if PF else [(0x1ee3,0x25e),(0x1ee3,0x2b2)]
S=set()
for a,(c,k) in T.items():
  if k&1:S.add(('proc',c,a-c*16))
  elif k or PF:S.add(('entry',c,a-c*16))
for c,o in EXTRA:S.add(('entry',c,o))
ex=sorted(T)
import bisect
nf=0
for a in ex:
  if m1[a]==0xcd and 0x34<=m1[a+1]<=0x3e:
    j=bisect.bisect_right(ex,a+1)
    if j<len(ex) and ex[j]-a<=10:c=T[ex[j]][0];S.add(('entry',c,ex[j]-c*16));nf+=1
print('returns after FPU emulator interrupts',nf)
for v,sh in (('',0),('2',D)):
  with open(G+f'seeds{v}.txt','w') as f:
    f.write(f'range {LO+sh*16:x} {HI+sh*16:x}\n')
    for c,o in BAD:f.write(f'bad {c+sh:x} {o:x}\n')
    for w,c,o in sorted(S):f.write(f'{w} {c+sh:x} {o:x}\n')
print(len(S),'seeds from',len(T),'traced addresses')
