import re,sys
L=[l for l in open(sys.argv[1]) if l.startswith('COVER')]
v=[list(map(int,re.findall(r'\d+',l))) for l in L]
def show(a,b):
  d=[y-x for x,y in zip(a,b)];tot=sum(d[1:7])
  names=['native','interp-image','interp-below','interp-above','interp-rom','before-detect']
  print('guest s %.1f-%.1f'%(a[0]/58e6,b[0]/58e6),'instructions',tot,' '.join('%s %.2f%%'%(n,100*x/tot) for n,x in zip(names,d[1:7])),'interp-in-vm',d[7])
show([0]*9,v[-1])
t=float(sys.argv[2]);i=next(k for k,x in enumerate(v) if x[0]/58e6>t)
show(v[i],v[-1])
