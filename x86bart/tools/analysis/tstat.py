import sys,collections
base=int(sys.argv[2],16);end=int(sys.argv[3],16)
T=[(int(a,16),int(c,16),int(k),int(n)) for a,c,k,n in (l.split() for l in open(sys.argv[1]))]
tot=sum(t[3] for t in T);ins=[t for t in T if base<=t[0]<end]
print('traced instructions',tot,'in image',sum(t[3] for t in ins),'%.1f%%'%(100*sum(t[3] for t in ins)/tot),'addresses',len(ins))
cs=collections.Counter();
for a,c,k,n in ins:cs[c]+=n
print('code segments in image',[(hex(c),n) for c,n in sorted(cs.items())])
out=collections.Counter()
for a,c,k,n in T:
  if not base<=a<end:out[(c,a>>12)]+=n
print('outside, by cs and 4K page',[(hex(c),hex(p<<12),n) for (c,p),n in out.most_common(15)])
