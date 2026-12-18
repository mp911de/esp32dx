#include "psram.h"
#include <string.h>

void __real_psram_budget(const size_t*);
void __wrap_psram_budget(const size_t*);
void __wrap_psram_budget(const size_t* limits) {
	size_t trial[PSRAM_ITEMS];
	memcpy(trial, limits, sizeof(trial));
	const size_t seen = 1024U * 768U / 2U + 256U * 4U + PSRAM_HEADER;
	trial[PSRAM_GUEST] += seen;
	trial[PSRAM_PICTURE] -= seen;
	__real_psram_budget(trial);
}

typedef struct VGAState VGAState;
typedef struct CPUI386 CPUI386;
typedef void Draw(void*, int, int, int, int);
void __real_cpui386_step(CPUI386*, int);
void __real_vga_refresh(VGAState*, Draw*, void*, int);
unsigned __real_mixer_callback(void*, uint8_t*, int);
void __wrap_cpui386_step(CPUI386*, int);
void __wrap_vga_refresh(VGAState*, Draw*, void*, int);
unsigned __wrap_mixer_callback(void*, uint8_t*, int);
static unsigned draw_count;
static int64_t period, video_time, mix_time, step_time;
void __wrap_vga_refresh(VGAState* s, Draw* draw, void* arg, int full) {
	int64_t start = esp_timer_get_time();
	__real_vga_refresh(s, draw, arg, full);
	video_time += esp_timer_get_time() - start;
	draw_count++;
}
unsigned __wrap_mixer_callback(void* arg, uint8_t* p, int n) {
	int64_t start = esp_timer_get_time();
	unsigned frames = __real_mixer_callback(arg, p, n);
	mix_time += esp_timer_get_time() - start;
	return frames;
}
void __wrap_cpui386_step(CPUI386* cpu, int n) {
	int64_t start = esp_timer_get_time();
	__real_cpui386_step(cpu, n);
	int64_t end = esp_timer_get_time();
	step_time += end - start;
	if (end - period >= 5000000) {
		printf("BART wall=%lld step=%lld vga=%lld draws=%u mixer=%lld\n",
			   end - period, step_time, video_time, draw_count, mix_time);
		period = end;
		step_time = video_time = mix_time = 0;
		draw_count = 0;
	}
}
