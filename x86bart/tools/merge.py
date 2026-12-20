import re,os,glob,subprocess
from concurrent.futures import ThreadPoolExecutor
X=os.environ['WORK']+'/';G=X+os.environ.get('G','g')+'/';O=X+os.environ.get('O','out')+'/'
PF=os.environ.get('PF')
LO=0xf990;L=0xf99;D=0xd
SKIP=[] if PF else [0x1f08c,0x1f0e0,0x2ad90,0x2ad91]
SMCJ={} if PF else {0x25c:(0x2b2,0x25e),0x2b0:(0x25e,0x2b2)}
RELF=X+('pf/none.rel' if PF else 'wolf.rel');TRACE=X+('run/pft/trace.txt' if PF else 'run/t1/trace.txt');HOTSEG=0xf89 if PF else 0x1de8
os.makedirs(O,exist_ok=True)
for f in glob.glob(O+'aot_*.c'):os.remove(f)
tok=re.compile(r'0x[0-9a-f]+u?|[A-Za-z_]\w*|\S|\s+')
tot={};bad=[]
hx=re.compile(r'^0x([0-9a-f]+)(u?)$');lab=re.compile(r'^([LX])([0-9a-f]{8})(_\d+)?$')
src={}
for i in range(16):
  a=open(G+f'gen/aot_gen{i}.c').read();b=open(G+f'gen2/aot_gen{i}.c').read()
  ta=tok.findall(a);tb=tok.findall(b)
  if len(ta)!=len(tb):raise SystemExit(f'part {i}: structure differs {len(ta)} {len(tb)}')
  o=[]
  for n,(x,y) in enumerate(zip(ta,tb)):
    if x==y:o.append(x);continue
    if lab.match(x) and lab.match(y):o.append(x);continue
    h,g=hx.match(x),hx.match(y)
    if not(h and g):bad.append((i,x,y,''.join(ta[n-20:n+10])));o.append(x);continue
    d=(int(g[1],16)-int(h[1],16))&0xffffffff
    if d==D:o.append(f'({x} + RS)')
    elif d==D*16:o.append(f'({x} + RL)')
    elif d==(D<<16):o.append(f'({x} + (RS << 16))')
    elif d==(D<<24):o.append(f'({x} + (RS << 24))')
    elif d==(-D)&0xffffffff:o.append(f'({x} - RS)')
    else:bad.append((i,x,y,''.join(ta[n-20:n+10])));o.append(x)
    tot[d]=tot.get(d,0)+1
  src[i]=''.join(o)
print('relocated constants',{hex(k):v for k,v in tot.items()},'unexplained',len(bad))
for x in bad[:8]:print(x)
img=open(G+'gen/aot_image.bin','rb').read();img2=open(G+'gen2/aot_image.bin','rb').read()
R=sorted(int(a,16)*16+int(b,16) for a,b in (l.split() for l in open(RELF) if not l.startswith(('entry','stack'))))
R=[r for r in R if r+2<=len(img)]
d=[i for i in range(len(img)) if img[i]!=img2[i]];rs=set(R)|{r+1 for r in R}
print('relocations in range',len(R),'image differences outside relocations',sum(1 for i in d if i not in rs))
rel=sorted([(r,r) for r in R]+[(s-LO,(s-LO)|0x80000000) for s in SKIP]);rel=[r[1] for r in rel]
E=[];F=[]
for l in open(G+'gen/aot_tab.inc'):
  v=[int(x,0) for x in re.findall(r'0x[0-9a-f]+|\d+',l)]
  (E if l[0]=='E' else F).append(v)
N=1<<15
while len(E)*1.6<N//2:N//=2
tab=[None]*N;mx=0
H=lambda k:((k*0x9E3779B1)&0xffffffff)>>(32-N.bit_length()+1)
for k,f,l in E:
  h=H(k);c=0
  while tab[h]:h=(h+1)%N;c+=1
  tab[h]=(k,f,l);mx=max(mx,c)
w=lambda v,n:''.join(('\n' if i%n==0 else '')+str(x)+',' for i,x in enumerate(v))
ent={k:(f,l) for k,f,l in E}
with open(O+'aot_tab.c','w') as f:
  f.write('#include "aot_gen.h"\n')
  f.write(f'const AotEntry aot_hash[{N}] = {{'+w([f'{{{hex(t[0])},{t[1]},{t[2]}}}' if t else '{0}' for t in tab],8)+'};\n')
  f.write('AotFn *const aot_fn[AOT_FUNCS] = {'+w([f'aot_f{v[0]}' for v in F],12)+'};\n')
  f.write('const AotRange aot_range[AOT_FUNCS] = {'+w([f'{{{hex(v[1])},{hex(v[2])}}}' for v in F],8)+'};\n')
  sg={}
  for k,fn,l in E:sg.setdefault(fn,k>>16)
  f.write('const u16 aot_segs[AOT_FUNCS] = {'+w([hex(sg[i]) for i in range(len(F))],12)+'};\n')
  f.write('const u32 aot_reloc[] = {'+w([hex(r) for r in rel]+['0x7fffffff'],12)+'};\n')
  f.write('const u8 aot_image[] = {'+w(img,32)+'};\n')
cfg=open(G+'gen/aot_cfg.h').read()+'\n#define AOT_SHARED_MEMORY 1\n'
T=[(int(a,16),int(c,16),int(n)) for a,c,k,n in (l.split() for l in open(TRACE))]
hot=max((t for t in T if t[1]==HOTSEG),key=lambda t:t[2])[0]
sig=[v[0] for v in F if v[1]<=hot<v[2]] or [max(F,key=lambda v:sum(t[2] for t in T if v[1]<=t[0]<v[2]))[0]]
cfg+=f'#define AOT_HASH_SHIFT {32-N.bit_length()+1}\n#define AOT_HASH_N {N}\n#define AOT_SIGNATURE {sig[0]}\n'
open(O+'aot_cfg.h','w').write(cfg)
print('signature function',sig[0],'for hot address %x'%hot,'entries',len(E),'hash',N,'longest probe',mx)
MEM=open(G+'mem1.bin','rb').read()
G8='eax|ecx|edx|ebx|esp|ebp|esi|edi'
WIDE=re.compile(rf'\b({G8}|o32|a32|dword|fs|gs|pushad|popad|pushfd|popfd|movsd|stosd|lodsd|scasd|cmpsd|cwde|cdq|iretd)\b')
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
pool=ThreadPoolExecutor(16)
def to16(q):
  if 'fs_base' in q or 'gs_base' in q:return None
  if any(pool.map(wide,blocks(q))):return None
  q,k=re.subn(rf'\b({G8}) = \(\1 & ~\(u32\)0xffffull\) \| \(\(\(u32\)(.+?) << 0\) & \(u32\)0xffffull\);',r'\1 = (u16)(\2);',q)
  q=re.sub(rf'\(({G8}) & ~0xffffu\) \| \((\w+) & 0xffff\)',r'(u16)(\2)',q)
  return q.replace('LOAD();','LOAD16();').replace('STORE();','STORE16();')
def smcj(q):
  n=0
  if 'L1ee3' not in q:return q,0
  for ip,(tj,tn) in SMCJ.items():
    pat=f'JUMP_OUT(0x{ip:x});'
    if pat not in q:continue
    def go(t):
      return f'BACK(0x{t:x}, L1ee3{t:04x});' if f'L1ee3{t:04x}: {{' in q else (f'CHAIN(0x{t:x}, {ent[0x1ee30000|t][0]}, {ent[0x1ee30000|t][1]});' if 0x1ee30000|t in ent else f'JUMP_OUT(0x{t:x});')
    code=('{ u32 f_ = cc_all(cc_dst, cc_src, cc_src2, cc_op), o_ = LD8(cs_base + 0x%x), x_ = ((f_ >> 7) ^ (f_ >> 11)) & 1; '
      'if (o_ != 0x7d && o_ != 0x7e) JUMP_OUT(0x%x); steps -= 1; '
      'if (o_ == 0x7d ? !x_ : (x_ | (f_ >> 6 & 1))) %s %s }')%(ip+1-1,ip,go(tj),go(tn))
    n+=q.count(pat);q=q.replace(pat,code)
  return q,n
heat={}
for t in T:
  for v in F:
    if v[1]<=t[0]<v[2]:heat[v[0]]=heat.get(v[0],0)+t[2];break
tot=sum(heat.values());acc=0;HOT=set()
for f,c in sorted(heat.items(),key=lambda x:-x[1]):
  if acc>=0.995*tot:break
  HOT.add(f);acc+=c
parts={};n16=0;nsm=0
for i in range(16):
  for q in src[i].split('\nu32 aot_f')[1:]:
    n=int(q.split('(')[0])
    q,k=smcj(q);nsm+=k
    z=to16(q)
    if z:q=z;n16+=1
    parts.setdefault(f'aot_hot{n%4}.c' if n in HOT else f'aot_cold{n%10}.c',[]).append('u32 aot_f'+q)
for k,v in parts.items():open(O+k,'w').write('#include "aot_gen.h"\n\n'+'\n'.join(v))
print('hot functions',len(HOT),'functions',len(F),'16 bit',n16,'patched-jump sites made native',nsm)
