set(TINY386_DEVICE_SOURCES fpu.c pc.c ini.c misc.c pci.c i8259.c i8254.c i8257.c i8042.c ide.c vga.c vgafont.c
        ne2000.c sb16.c adlib.c fmopl.c pcspk.c)
set(TINY386_FAST_SOURCE fast/fast.c)
set(TINY386_INTERPRETER_SOURCE i386.c)
set(TINY386_FEATURES I386_ENABLE_FPU USE_FMOPL I386_TIMING BPP=16 VGA_STORE_CHANGED)
set(TINY386_CORE_DEFINITIONS abort=machine_core_abort)
