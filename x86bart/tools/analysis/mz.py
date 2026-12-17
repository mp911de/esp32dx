import struct,sys
exe=open(sys.argv[1],'rb').read();mem=open(sys.argv[2],'rb').read()[:0xa0000]
sig,last,pages,nrel,hdr,minx,maxx,ss,sp,ck,ip,cs,relo=struct.unpack_from('<13H',exe,0)
size=pages*512-(512-last if last else 0)-hdr*16
img=exe[hdr*16:hdr*16+size]
rel=[struct.unpack_from('<HH',exe,relo+4*i) for i in range(nrel)]
R=sorted(o+s*16 for o,s in rel)
print('image bytes',hex(len(img)),'relocs',nrel,'entry %x:%x ss %x:%x min %x max %x'%(cs,ip,ss,sp,minx,maxx))
rs=set(R)|{r+1 for r in R}
probe=next(a for a in range(0x100,len(img)-64) if not any(x in rs for x in range(a,a+64)))
pos=[i for i in range(0,0xa0000-64) if mem[i:i+64]==img[probe:probe+64]]
print('probe',hex(probe),'found at',[hex(p) for p in pos])
base=pos[0]-probe;assert base%16==0;L=base>>4;print('load segment %x psp %x'%(L,L-0x10))
d=[];bad=0
for r in R:
  w=struct.unpack_from('<H',img,r)[0];m=struct.unpack_from('<H',mem,base+r)[0]
  if (m-w)&0xffff!=L:bad+=1
print('relocated words not equal to word+load',bad)
diff=[i for i in range(len(img)) if mem[base+i]!=img[i] and i not in rs]
print('bytes that differ from file (not relocations)',len(diff))
runs=[];
for i in diff:
  if runs and i-runs[-1][1]<=16:runs[-1][1]=i
  else:runs.append([i,i])
print('runs',len(runs));
for a,b in runs[:60]:print(' %05x-%05x lin %05x n%d'%(a,b,base+a,b-a+1))
