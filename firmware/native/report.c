#include "report.h"
#include "cp437.h"
#include "vga-text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void write_screen(FILE* file, const TextScreen* screen) {
	for (int y = 0; y < screen->height; y++) {
		int length = screen->width;
		while (length > 0 && screen->rows[y][length - 1] == ' ') {
			length--;
		}
		if (length > 0) {
			char line[COLUMNS * 3];
			const size_t size = cp437_to_utf8(screen->rows[y], (size_t)length,
											  line, sizeof(line));
			fprintf(file, "%.*s\n", (int)size, line);
		}
	}
}

void print_screen(const TextScreen* screen) {
	printf("Guest text screen:\n");
	write_screen(stdout, screen);
}

CPUI386_State print_frame(const PC* pc, const uint16_t* pixels) {
	CPUI386_State state;
	cpui386_get_state(pc->cpu, &state);
	printf("CPU at capture: CR0=%08X VM=%d\n", state.cr0,
		   (state.flags & 0x20000) != 0);
	uint16_t colours[256];
	size_t count = 0;
	for (int pixel = 0; pixel < WIDTH * HEIGHT; pixel++) {
		size_t colour = 0;
		while (colour < count && colours[colour] != pixels[pixel]) {
			colour++;
		}
		if (colour == count && count < 256) {
			colours[count++] = pixels[pixel];
		}
	}
	printf("Frame: BIOS_mode=%02x colours=%zu palette=",
		   (unsigned char)pc->phys_mem[0x449], count);
	for (size_t colour = 0; colour < count; colour++) {
		printf("%s%06x", colour ? "," : "", framebuffer_rgb888(colours[colour]));
	}
	printf("\n");
	return state;
}

int report_finish(const Options* options, PC* pc, uint16_t* pixels,
				  TextScreen* screen, int matched, uint64_t elapsed,
				  int virtual8086_seen, int paging_seen,
				  int paged_virtual8086_seen, const SpeakerStats* speaker) {
	if (options->run_for || !matched) {
		vga_refresh(pc->vga, pc->redraw, pc->redraw_data, 1);
		capture_text(pc, WIDTH, HEIGHT, screen);
	}
	print_screen(screen);
	const CPUI386_State state = print_frame(pc, pixels);
	int result = save_screenshot(options->screenshot, pixels, screen);
	if (result != 0) {
		return result;
	}
	printf("%s: %s (%.6f Guest seconds)\n",
		   matched ? (options->run_for ? "RUN completed" : "MATCH")
				   : "FAIL no match",
		   options->expect ? options->expect : "", (double)elapsed / 1000000.0);
	printf("Speaker: active_samples=%u divisor_changes=%u mode=%d divisor=%d\n",
		   speaker->samples, speaker->divisor_changes, pit_get_mode(pc->pit, 2),
		   speaker->last_divisor);
	if (options->dump_memory) {
		printf(
			"Guest registers: CS=%04X IP=%08X DS=%04X ES=%04X AX=%08X BX=%08X "
			"CX=%08X DX=%08X SS=%04X SP=%08X\n",
			state.seg[1], state.ip, state.seg[3], state.seg[0], state.gpr[0],
			state.gpr[3], state.gpr[1], state.gpr[2], state.seg[2],
			state.gpr[4]);
		FILE* memory = fopen(options->dump_memory, "wb");
		if (!memory) {
			perror(options->dump_memory);
			return 2;
		}
		int failed = fwrite(pc->phys_mem, 1, (size_t)pc->phys_mem_size,
							memory) != (size_t)pc->phys_mem_size;
		if (fclose(memory) != 0 || failed) {
			return 2;
		}
	}
	printf("Guest CPU: flags=%08X VM=%d VM_seen=%d\n", state.flags,
		   (state.flags & 0x20000) != 0, virtual8086_seen);
	printf("Guest paging: PG_seen=%d VM_PG_seen=%d\n", paging_seen,
		   paged_virtual8086_seen);
	return matched ? 0 : 1;
}

void speaker_observe(SpeakerStats* stats, PC* pc) {
	stats->samples += pcspk_get_active_out(pc->pcspk) != 0;
	int divisor = pit_get_initial_count(pc->pit, 2);
	stats->divisor_changes += divisor != stats->last_divisor;
	stats->last_divisor = divisor;
}

int save_screenshot(const char* path, const uint16_t* pixels,
					const TextScreen* screen) {
	FILE* file = fopen(path, "wb");
	if (file == NULL) {
		perror(path);
		return 2;
	}
	int failed = fprintf(file, "P6\n%d %d\n255\n", WIDTH, HEIGHT) < 0;
	for (int y = 0; y < HEIGHT && !failed; y++) {
		unsigned char row[WIDTH * 3];
		for (int x = 0; x < WIDTH; x++) {
			uint32_t pixel = framebuffer_rgb888(pixels[y * WIDTH + x]);
			row[x * 3] = (unsigned char)(pixel >> 16);
			row[x * 3 + 1] = (unsigned char)(pixel >> 8);
			row[x * 3 + 2] = (unsigned char)pixel;
		}
		failed = fwrite(row, 1, sizeof(row), file) != sizeof(row);
	}
	if (fclose(file) != 0 || failed) {
		fprintf(stderr, "Cannot write screenshot: %s\n", path);
		return 2;
	}
	char* text_path = malloc(strlen(path) + 5);
	if (!text_path) {
		return 2;
	}
	sprintf(text_path, "%s.txt", path);
	file = fopen(text_path, "w");
	if (!file) {
		perror(text_path);
		free(text_path);
		return 2;
	}
	free(text_path);
	write_screen(file, screen);
	failed = ferror(file);
	if (fclose(file) != 0 || failed) {
		return 2;
	}
	printf("Screenshot: %s\n", path);
	return 0;
}
