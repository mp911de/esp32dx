import sys
img=open('wolf.bin','rb').read();mem=open(sys.argv[1],'rb').read()[:0xa0000];base=0xf990;L=0xf99
R=[int(a,16)*16+int(b,16) for a,b in (l.split() for l in open('wolf.rel') if not l.startswith(('entry','stack')))]
rs=set(R)|{r+1 for r in R}
T={int(a,16):(int(c,16),int(n)) for a,c,k,n in (l.split() for l in open(sys.argv[2]))}
T={a:v for a,v in T.items() if base<=a<base+len(img) and v[0]>=L}
ex=sorted(T)
import bisect
for i in range(len(img)):
  if mem[base+i]!=img[i] and i not in rs:
    a=base+i;j=bisect.bisect_right(ex,a)-1
    if j>=0 and a-ex[j]<8:
      c,n=T[ex[j]];print('%05x in insn at %05x (%04x:%04x, %d runs) file %02x now %02x'%(a,ex[j],c,ex[j]-c*16,n,img[i],mem[a]))
