#include <stdint.h>
#include <stdlib.h>

#include "guest-timer.h"

uint32_t i8257_memory_writes;

struct vga_quick {
	uint32_t* ram;
	uint32_t mask;
} vga_quick;

uint8_t* probe_text;
void *probe_window, *probe_vga;
void (*probe_port_write)(void* vga, uint32_t port, uint32_t value);
uint32_t (*probe_port_read)(void* vga, uint32_t port);

uint8_t* pc_text_window(void* iomem, uint32_t addr, uint32_t size, int write) {
	return probe_text ? probe_text + (addr - 0xb8000) * 4 : NULL;
}

void* pc_video_window(void* iomem) {
	static uint8_t none[1 << 15];
	return probe_window ? probe_window : none;
}

GuestClock probe_clock = {.limit = UINT32_MAX};

int probe_vga_calls, probe_vga_at, probe_vga_value;

void* pc_vga(void* io, const GuestClock** clock) {
	*clock = &probe_clock;
	return probe_vga;
}

uint32_t vga_ioport_read(void* vga, uint32_t port) {
	if (probe_port_read) return probe_port_read(vga, port);
	if (!probe_vga_calls++) probe_vga_at = port;
	return 0x5a;
}

void vga_ioport_write(void* vga, uint32_t port, uint32_t value) {
	if (probe_port_write) {
		probe_port_write(vga, port, value);
		return;
	}
	if (!probe_vga_calls++) probe_vga_at = port, probe_vga_value = 0;
	probe_vga_value |= value << 8 * (port - probe_vga_at);
}
