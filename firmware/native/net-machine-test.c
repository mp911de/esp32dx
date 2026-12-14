#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "machine-core.h"

static int sent;
static uint8_t received[BRIDGE_FRAME_MAX];
static uint64_t sent_at;

static int send_frame(void* context, const uint8_t* frame, size_t size,
					  uint64_t time_us) {
	assert(context == &sent);
	assert(size == 60);
	memcpy(received, frame, size);
	sent_at = time_us;
	sent++;
	return 0;
}

static void dma(NE2000State* card, unsigned int address, unsigned int size,
				unsigned int command) {
	ne2000_ioport_write(card, 8, address & 255);
	ne2000_ioport_write(card, 9, address >> 8);
	ne2000_ioport_write(card, 10, size & 255);
	ne2000_ioport_write(card, 11, size >> 8);
	ne2000_ioport_write(card, 0, command);
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	MachineConfig config = {.hardware = {.bios = argv[1],
								   .vga_bios = argv[2],
								   .mem_size = 16 * 1024 * 1024,
								   .vga_mem_size = 2 * 1024 * 1024,
								   .width = 720,
								   .height = 480,
								   .cpu_gen = 3,
								   .fill_cmos = 1}};
	uint32_t* pixels = bigmalloc(720 * 480 * sizeof(*pixels));
	Machine* machine = machine_new(&config, NULL, NULL, pixels);
	assert(machine != NULL);
	const uint8_t base[6] = {0x24, 0x6f, 0x28, 0, 0, 1};
	GuestPort* network = machine_network_port(machine, send_frame, &sent, base);
	const uint8_t mac[6] = {0x26, 0x6f, 0x28, 0, 0, 1};
	assert(memcmp(network->mac, mac, 6) == 0);
	NE2000State* card = machine_pc(machine)->ne2000;
	dma(card, 0, 12, 0x0a);
	for (size_t i = 0; i < 6; i++) {
		assert(ne2000_asic_ioport_read(card, 0x10) == mac[i]);
		assert(ne2000_asic_ioport_read(card, 0x10) == mac[i]);
	}
	uint8_t frame[60] = {0};
	memcpy(frame, mac, 6);
	memcpy(frame + 6, mac, 6);
	frame[12] = 8;
	frame[59] = 0xa5;
	ne2000_ioport_write(card, 0, 0x21);
	assert(guest_port_receive(network, frame, sizeof(frame), 0) == 1);
	ne2000_ioport_write(card, 1, 0x40);
	ne2000_ioport_write(card, 2, 0x80);
	ne2000_ioport_write(card, 3, 0x40);
	ne2000_ioport_write(card, 0, 0x61);
	for (unsigned int i = 0; i < 6; i++) {
		ne2000_ioport_write(card, 1 + i, mac[i]);
	}
	ne2000_ioport_write(card, 7, 0x41);
	ne2000_ioport_write(card, 0, 0x22);
	assert(guest_port_receive(network, frame, sizeof(frame), 0) == 0);
	assert(ne2000_ioport_read(card, 7) & 1);
	ne2000_ioport_write(card, 3, 0x43);
	assert(guest_port_receive(network, frame, sizeof(frame), 0) == 1);
	ne2000_ioport_write(card, 3, 0x40);
	dma(card, 0x4104, sizeof(frame), 0x0a);
	for (size_t i = 0; i < sizeof(frame); i++) {
		assert(ne2000_asic_ioport_read(card, 0x10) == frame[i]);
	}
	dma(card, 0x8000, sizeof(frame), 0x12);
	for (size_t i = 0; i < sizeof(frame); i++) {
		ne2000_asic_ioport_write(card, 0x10, frame[i]);
	}
	ne2000_ioport_write(card, 4, 0x80);
	ne2000_ioport_write(card, 5, sizeof(frame));
	ne2000_ioport_write(card, 6, 0);
	ne2000_ioport_write(card, 0, 0x26);
	assert(sent == 1 && sent_at == machine_clock_us());
	assert(memcmp(received, frame, sizeof(frame)) == 0);
	puts("Machine network port passed: base-derived PROM, frames in and out");
	return 0;
}
