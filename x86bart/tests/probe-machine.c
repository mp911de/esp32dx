#include <stdint.h>
#include <stdlib.h>

uint32_t i8257_memory_writes;

struct vga_quick {
	uint32_t* ram;
	uint32_t mask;
} vga_quick;

uint8_t* pc_text_window(void* iomem, uint32_t addr, uint32_t size, int write) {
	abort();
}
