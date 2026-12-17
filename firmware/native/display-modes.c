#include <stdio.h>
#include <stdlib.h>

#include "machine-core.h"

enum { WIDTH = 1024, HEIGHT = 768 };

static void redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static int frame(const char* directory, unsigned int mode,
				 const uint16_t* pixels) {
	char path[4096];
	int length =
		snprintf(path, sizeof(path), "%s/mode-%03x.ppm", directory, mode);
	if (length < 0 || (size_t)length >= sizeof(path)) {
		return 1;
	}
	FILE* output = fopen(path, "wb");
	if (!output) {
		return 1;
	}
	int failed = fprintf(output, "P6\n%d %d\n255\n", WIDTH, HEIGHT) < 0;
	for (int i = 0; i < WIDTH * HEIGHT && !failed; i++) {
		uint32_t pixel = framebuffer_rgb888(pixels[i]);
		uint8_t rgb[] = {(uint8_t)(pixel >> 16), (uint8_t)(pixel >> 8),
						 (uint8_t)pixel};
		failed = fwrite(rgb, sizeof(rgb), 1, output) != 1;
	}
	return fclose(output) != 0 || failed;
}

int main(int argc, char** argv) {
	if (argc != 5) {
		return 2;
	}
	static const unsigned int modes[] = {3,     0x13,  0x12,  0x101, 0x103,
										 0x105, 0x111, 0x114, 0x117, 3};
	static const int widths[] = {720,  640, 640, 640,  800,
								 1024, 640, 800, 1024, 720};
	static const int heights[] = {400, 400, 480, 480, 600,
								  768, 480, 600, 768, 400};
	MachineConfig config = {.hardware = {.bios = argv[1],
								   .vga_bios = argv[2],
								   .floppy = argv[3],
								   .mem_size = 16 * 1024 * 1024,
								   .vga_mem_size = 2 * 1024 * 1024,
								   .width = WIDTH,
								   .height = HEIGHT,
								   .cpu_gen = 3,
								   .fill_cmos = 1}};
	uint16_t* pixels = calloc(WIDTH * HEIGHT, sizeof(*pixels));
	if (!pixels) {
		return 1;
	}
	Machine* machine = machine_new(&config, redraw, NULL, pixels);
	if (!machine) {
		free(pixels);
		return 1;
	}
	PC* pc = machine_pc(machine);
	for (unsigned int stage = 1; stage <= sizeof(modes) / sizeof(modes[0]);
		 stage++) {
		uint64_t deadline = machine_clock_us() + 60000000;
		while ((unsigned char)pc->phys_mem[0x500] != stage) {
			if (machine_step(machine) != MACHINE_RUNNING ||
				machine_clock_us() > deadline) {
				fprintf(stderr, "FAIL mode %03x did not reach capture\n",
						modes[stage - 1]);
				return 1;
			}
			machine_draw(machine);
		}
		if (pc->phys_mem[0x502]) {
			fprintf(stderr, "FAIL BIOS refused mode %03x\n", modes[stage - 1]);
			return 1;
		}
		vga_refresh(pc->vga, redraw, NULL, 1);
		const unsigned int ports[] = {0x3b4, 0x3d4, 0x3c4, 0x3ce};
		unsigned int selectors[4];
		for (size_t i = 0; i < sizeof(ports) / sizeof(ports[0]); i++) {
			selectors[i] = vga_ioport_read(pc->vga, ports[i]);
		}
		MachinePicture picture = machine_picture(machine);
		for (size_t i = 0; i < sizeof(ports) / sizeof(ports[0]); i++) {
			if (selectors[i] != vga_ioport_read(pc->vga, ports[i])) {
				fprintf(stderr, "FAIL picture query changed VGA selector %x\n",
						ports[i]);
				return 1;
			}
		}
		int left = WIDTH, top = HEIGHT, right = -1, bottom = -1;
		for (int y = 0; y < HEIGHT; y++) {
			for (int x = 0; x < WIDTH; x++) {
				if (pixels[y * WIDTH + x]) {
					left = x < left ? x : left;
					right = x > right ? x : right;
					top = y < top ? y : top;
					bottom = y > bottom ? y : bottom;
				}
			}
		}
		int width = widths[stage - 1], height = heights[stage - 1];
		printf("mode %03x raster %d,%d %dx%d measured %d,%d %dx%d stride %d\n",
			   modes[stage - 1], picture.x, picture.y, picture.width,
			   picture.height, left, top, right - left + 1, bottom - top + 1,
			   picture.stride);
		if (picture.width != width || picture.height != height ||
			picture.x != (WIDTH - width) / 2 ||
			picture.y != (HEIGHT - height) / 2 || picture.stride != WIDTH ||
			left != picture.x || top != picture.y ||
			right - left + 1 != width || bottom - top + 1 != height ||
			frame(argv[4], modes[stage - 1], pixels)) {
			return 1;
		}
		pc->phys_mem[0x501] = (char)stage;
	}
	puts("display modes passed");
	free(pixels);
	return 0;
}
