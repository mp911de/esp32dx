#undef NDEBUG
#include <assert.h>
#include <stdio.h>

#include "fast/fast.c"

enum { CODE = 0x10010 };

static const u8 image[] = {0xb0, 0x01, 0xeb, 0xfe};
static const u8 patched[] = {0xb0, 0x02, 0xeb, 0xfe};

static int disk(void* opaque, int port, uint8_t* buf, int size, int count) {
	assert(port == 0x1f0 && size * count >= (int)sizeof patched);
	memcpy(buf, patched, sizeof patched);
	return sizeof patched / size;
}

static void prepare(CPUI386* cpu, const u8* code, size_t size) {
	cpui386_reset(cpu);
	assert(set_seg(cpu, SEG_CS, 0x1000));
	assert(set_seg(cpu, SEG_DS, 0x3000));
	assert(set_seg(cpu, SEG_ES, 0x1000));
	assert(set_seg(cpu, SEG_SS, 0x3000));
	cpu->flags = 2;
	cpu->cc.mask = 0;
	cpu->intr = false;
	memset(cpu->phys_mem, 0, cpu->phys_mem_size);
	memcpy(cpu->phys_mem + CODE, image, sizeof image);
	memcpy(cpu->phys_mem + 0x10200, code, size);
	ftlb_check(cpu);
	ftlb_flush(cpu);
	bart_code_writes = 0;
	bart_code_page[CODE >> 12] = BART_PAGE_CLEAN;
	bart_code_watch = true;
}

static int misses_store(CPUI386* cpu, const char* name, const u8* code, size_t size) {
	prepare(cpu, code, size);
	cpu->next_ip = 0x200;
	cpu->gprx[0].r32 = 0;
	assert(aot_interpret(cpu, 2000));
	assert(!memcmp(cpu->phys_mem + CODE, patched, sizeof patched));
	bool noted = false;
	for (u32 i = 0; i < bart_code_writes; i++) noted |= bart_code_from[i] <= CODE + 1 && bart_code_to[i] > CODE + 1;
	printf("%s: the changed byte %s\n", name, noted ? "is noted" : "is not noted");
	return !noted;
}

int main(void) {
	static const u8 store[] = {0x2e, 0xc6, 0x06, 0x11, 0x00, 0x02, 0xeb, 0xfe};
	static const u8 words[] = {0x2e, 0xc7, 0x06, 0x10, 0x00, 0xb0, 0x02, 0xeb, 0xfe};
	static const u8 string[] = {0x0e, 0x07, 0xbf, 0x11, 0x00, 0xb0, 0x02, 0xfc, 0xaa, 0xeb, 0xfe};
	static const u8 insw[] = {0xbf, 0x10, 0x00, 0xba, 0xf0, 0x01, 0xb9, 0x02, 0x00, 0xfc, 0xf3, 0x6d, 0xeb, 0xfe};
	CPU_CB* callbacks;
	CPUI386* cpu = cpui386_new(3, calloc(1, 0x110000), 0x110000, &callbacks);
	callbacks->io_read_string = disk;
	int wrong = misses_store(cpu, "16-bit store", store, sizeof store);
	wrong += misses_store(cpu, "16-bit word store", words, sizeof words);
	wrong += misses_store(cpu, "16-bit string store", string, sizeof string);
	wrong += misses_store(cpu, "disk read by REP INSW", insw, sizeof insw);
	return wrong != 0;
}
