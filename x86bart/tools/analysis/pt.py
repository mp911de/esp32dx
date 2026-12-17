import struct,sys
m=open(sys.argv[1],'rb').read();cr3=int(sys.argv[2],16)
pd=[struct.unpack_from('<I',m,cr3+4*i)[0] for i in range(1024)]
print('present PDEs',[(hex(i<<22),hex(e)) for i,e in enumerate(pd) if e&1][:12])
pt=pd[0]&~0xfff;ptes=[struct.unpack_from('<I',m,pt+4*i)[0] for i in range(1024)]
runs=[];cur=None
for i in range(0x110):
  e=ptes[i];k=('P' if e&1 else '-')+('W' if e&2 else 'r')+('U' if e&4 else 's')
  same=(e&~0xfff)==i<<12
  desc=(k,'identity' if same else 'remap',)
  if cur and cur[2]==desc and (same or (e>>12)-(cur[3]>>12)==i-cur[1]):cur[1]=i
  else:
    cur=[i,i,desc,e];runs.append(cur)
for a,b,d,e in runs:print('lin %05x-%05x %s %s first phys %08x'%(a<<12,(b<<12)|0xfff,d[0],d[1],e&~0xfff))
