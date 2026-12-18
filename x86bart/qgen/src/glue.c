#include "qemu/osdep.h"
#include "qemu-main.h"
#include "sysemu/sysemu.h"
#include "hw/core/cpu.h"

int aot_main(CPUState *cpu, const char *mem, const char *list, const char *outdir);

int qemu_default_main(void)
{
    int status = qemu_main_loop();
    qemu_cleanup();
    return status;
}

int (*qemu_main)(void) = qemu_default_main;

int main(int argc, char **argv)
{
    qemu_init(argc, argv);
    const char *mem = getenv("AOT_MEM"), *list = getenv("AOT_LIST"), *out = getenv("AOT_OUT");
    if (!mem || !list || !out) {
        fprintf(stderr, "qgen: set AOT_MEM, AOT_LIST and AOT_OUT\n");
        _exit(2);
    }
    int status = aot_main(first_cpu, mem, list, out);
    fflush(NULL);
    _exit(status);
}
