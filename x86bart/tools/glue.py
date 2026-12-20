import glob,os,re,shutil,sys
R=os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','runtime');O=os.path.join(sys.argv[1],'')
for f in 'aot_gen.h','aot_run.h','aot_verify.h','aot_undef.h','aot_io.h','aot_rt.c':shutil.copy(os.path.join(R,f),O+f)
n=0
for f in glob.glob(O+"aot_hot*.c")+glob.glob(O+"aot_cold*.c"):
  t=open(f).read()
  t,k=re.subn(r'^(L[0-9a-f]{4}([0-9a-f]{4}): \{\n    \n)    NATIVE_IRET\(\);',r'\1    NATIVE_IRET_AT(0x\2);',t,flags=re.M);n+=k
  open(f,'w').write(t)
left=sum(open(f).read().count("NATIVE_IRET();") for f in glob.glob(O+"aot_hot*.c")+glob.glob(O+"aot_cold*.c"))
print('iret sites',n,'left',left)
