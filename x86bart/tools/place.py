import struct,sys
img=open(sys.argv[1],'rb').read();mem=open(sys.argv[3],'rb').read()[:0xa0000]
R=[int(a,16)*16+int(b,16) for a,b in (l.split() for l in open(sys.argv[2]) if not l.startswith(('entry','stack')))]
rs=set(R)|{r+1 for r in R}
probe=next(a for a in range(0x200,len(img)-64) if not any(x in rs for x in range(a,a+64)))
pos=[i for i in range(0,0xa0000-64) if mem[i:i+64]==img[probe:probe+64]]
base=pos[0]-probe;L=base>>4;print('probe hits',len(pos),'load segment %x (base %x) psp %x end %x'%(L,base,L-0x10,base+len(img)))
bad=sum(1 for r in R if (struct.unpack_from('<H',mem,base+r)[0]-struct.unpack_from('<H',img,r)[0])&0xffff!=L)
print('relocations',len(R),'not word+L',bad)
diff=[i for i in range(len(img)) if mem[base+i]!=img[i] and i not in rs]
runs=[]
for i in diff:
  if runs and i-runs[-1][1]<=16:runs[-1][1]=i
  else:runs.append([i,i])
print('bytes differing from file',len(diff),'runs',len(runs))
for a,b in runs[:40]:print(' img %05x-%05x lin %05x n%d'%(a,b,base+a,b-a+1))
