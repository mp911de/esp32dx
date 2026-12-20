import os,re,struct
X=os.environ['WORK']+'/'
tok=re.compile(r'0x[0-9a-f]+u?|[A-Za-z_]\w*|\S|\s+')
tot={};bad=[]
hx=re.compile(r'^0x([0-9a-f]+)(u?)$');lab=re.compile(r'^([LX])([0-9a-f]{8})(_\d+)?$')
for i in range(16):
  a=open(X+f'gen/aot_gen{i}.c').read();b=open(X+f'gen2/aot_gen{i}.c').read()
  ta=tok.findall(a);tb=tok.findall(b)
  if len(ta)!=len(tb):raise SystemExit(f'part {i}: structure differs {len(ta)} {len(tb)}')
  o=[]
  for n,(x,y) in enumerate(zip(ta,tb)):
    if x==y:o.append(x);continue
    if lab.match(x) and lab.match(y):o.append(x);continue
    h,g=hx.match(x),hx.match(y)
    if not(h and g):bad.append((i,x,y,''.join(ta[n-20:n+10])));o.append(x);continue
    d=(int(g[1],16)-int(h[1],16))&0xffffffff
    if d==0xd:o.append(f'({x} + RS)')
    elif d==0xd0:o.append(f'({x} + RL)')
    elif d==0xd000000-0 :o.append(f'({x} + (RS << 24))')
    elif d==0xd0000:o.append(f'({x} + (RS << 16))')
    elif d==(-0xd)&0xffffffff:o.append(f'({x} - RS)')
    else:bad.append((i,x,y,''.join(ta[n-20:n+10])));o.append(x)
    tot[d]=tot.get(d,0)+1
  open(X+f'out/aot_gen{i}.c','w').write(''.join(o))
print('relocated constants',{hex(k):v for k,v in tot.items()},'unexplained',len(bad))
for x in bad[:8]:print(x)
a=open(X+'gen/aot_image.bin','rb').read();b=open(X+'gen2/aot_image.bin','rb').read()
d=[i for i in range(len(a)) if a[i]!=b[i]];rel=[];odd=0;k=0
while k<len(d):
  i=d[k]
  ok=False
  for s in(i,i-1):
    if s>=0 and (struct.unpack_from('<H',b,s)[0]-struct.unpack_from('<H',a,s)[0])&0xffff==0xd:rel.append(s);ok=True;break
  if not ok:odd+=1;print('odd',hex(i+0x21e90),a[i-4:i+4].hex(),b[i-4:i+4].hex())if odd<9 else 0
  while k<len(d) and d[k]<=(rel[-1]+1 if ok else i):k+=1
print('relocations',len(rel),'other differences',odd)
import json,shutil,glob
pat=set()
for f in glob.glob(X+'gen/aot_gen*.c'):
  for q in re.finditer(r'L([0-9a-f]{4})[0-9a-f]{4}: \{\s+NATIVE_INT\(0x0, 0x([0-9a-f]+),',open(f).read()):pat.add(int(q[1],16)*16+int(q[2],16)+1-0x21e90)
print('patched interrupt numbers at',[hex(x+0x21e90) for x in pat])
rel=sorted([(r,r) for r in rel]+[(r,r|0x80000000) for r in pat]);rel=[r[1] for r in rel]
shutil.copy(X+'gen/aot_cfg.h',X+'out/aot_cfg.h')
E=[];F=[]
for l in open(X+'gen/aot_tab.inc'):
  v=[int(x,0) for x in re.findall(r'0x[0-9a-f]+|\d+',l)]
  (E if l[0]=='E' else F).append(v)
N=1<<15
while len(E)*1.6<N//2*1:N//=2
tab=[None]*N;mx=0
H=lambda k:((k*0x9E3779B1)&0xffffffff)>>(32-N.bit_length()+1)
for k,f,l in E:
  h=H(k);c=0
  while tab[h]:h=(h+1)%N;c+=1
  tab[h]=(k,f,l);mx=max(mx,c)
w=lambda v,n:''.join(('\n' if i%n==0 else '')+str(x)+',' for i,x in enumerate(v))
odds=set(d)
with open(X+'out/aot_tab.c','w') as f:
  f.write('#include "aot_gen.h"\n')
  f.write(f'const AotEntry aot_hash[{N}] = {{'+w([f'{{{hex(t[0])},{t[1]},{t[2]}}}' if t else '{0}' for t in tab],8)+'};\n')
  f.write('AotFn *const aot_fn[AOT_FUNCS] = {'+w([f'aot_f{v[0]}' for v in F],12)+'};\n')
  f.write('const AotRange aot_range[AOT_FUNCS] = {'+w([f'{{{hex(v[1])},{hex(v[2])}}}' for v in F],8)+'};\n')
  sg={}
  for k,fn,l in E:sg.setdefault(fn,k>>16)
  f.write('const u16 aot_segs[AOT_FUNCS] = {'+w([hex(sg[i]) for i in range(len(F))],12)+'};\n')
  f.write('const u32 aot_reloc[] = {'+w([hex(r) for r in rel]+['0x7fffffff'],12)+'};\n')
  f.write('const u8 aot_image[] = {'+w(a,32)+'};\n')
open(X+'out/aot_cfg.h','a').write(f'#define AOT_SHARED_MEMORY 1\n#define AOT_HASH_SHIFT {32-N.bit_length()+1}\n#define AOT_HASH_N {N}\n')
sig=[v[0] for v in F if v[1]<=0x2ac6c<v[2]]
open(X+'out/aot_cfg.h','a').write(f'#define AOT_SIGNATURE {sig[0]}\n');print('signature',[F[i] for i in sig])
print('entries',len(E),'hash',N,'longest probe',mx)
tr=json.load(open(X+'traced.json'))

hot={int(l.split()[0],16) for l in open(X+'hot.txt')}
import glob,os
for f in glob.glob(X+'out/aot_hot*')+glob.glob(X+'out/aot_cold*'):os.remove(f)
fnr={v[0]:v for v in F};parts={}
nh=0
import subprocess
from concurrent.futures import ThreadPoolExecutor
MEM=open(X+'run/loop/mem.bin','rb').read()
G='eax|ecx|edx|ebx|esp|ebp|esi|edi'
WIDE=re.compile(rf'\b({G}|o32|a32|dword|fs|gs|pushad|popad|pushfd|popfd|movsd|stosd|lodsd|scasd|cmpsd|cwde|cdq|iretd)\b')
def wide(b):
  seg,ip,n=b;a=seg*16+ip
  o=subprocess.run(['ndisasm','-b16','-o',hex(ip),'-'],input=MEM[a:a+16*n+16],capture_output=True).stdout.decode('latin1')
  l=[x for x in o.split('\n') if re.match('[0-9A-F]{8}',x)][:n]
  return len(l)<n or any(WIDE.search(x.split(None,2)[2]) or re.match(r'(f[23]|2e|36|3e|26)*6[67]',x.split()[1].lower()) for x in l)
def blocks(q):
  m=list(re.finditer(r'^L([0-9a-f]{4})([0-9a-f]{4}): \{',q,re.M))
  for x,y in zip(m,m[1:]+[None]):
    c=re.search(r'COUNT\((\d+)\)',q[x.end():y.start() if y else len(q)])
    yield int(x[1],16),int(x[2],16),int(c[1]) if c else 1
pool=ThreadPoolExecutor(16);n16=0;h16=0
def to16(q):
  if 'fs_base' in q or 'gs_base' in q:return None
  if any(pool.map(wide,blocks(q))):return None
  q,k=re.subn(rf'\b({G}) = \(\1 & ~\(u32\)0xffffull\) \| \(\(\(u32\)(.+?) << 0\) & \(u32\)0xffffull\);',r'\1 = (u16)(\2);',q)
  q=re.sub(rf'\(({G}) & ~0xffffu\) \| \((\w+) & 0xffff\)',r'(u16)(\2)',q)
  return q.replace('LOAD();','LOAD16();').replace('STORE();','STORE16();')
for i in range(16):
  txt=open(X+f'out/aot_gen{i}.c').read().split('\nu32 aot_f')[1:]
  os.remove(X+f'out/aot_gen{i}.c')
  for q in txt:
    n=int(q.split('(')[0]);h=fnr[n][1] in hot;nh+=h
    z=to16(q)
    if z:q=z;n16+=1;h16+=h
    elif fnr[n][1]<=0x2ac6c<fnr[n][2]:print('scored procedure is not 16 bit')
    parts.setdefault(f'aot_hot{n%4}.c' if h else f'aot_cold{n%10}.c',[]).append('u32 aot_f'+q)
for k,v in parts.items():open(X+'out/'+k,'w').write('#include "aot_gen.h"\n\n'+'\n'.join(v))
print('hot procedures',nh,'of',len(F))
print('16 bit procedures',n16,'hot',h16)
