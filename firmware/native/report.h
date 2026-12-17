#ifndef ESP386DX_NATIVE_REPORT_H
#define ESP386DX_NATIVE_REPORT_H

#include "actions.h"
#include "machine-core.h"

typedef struct {
	unsigned int samples;
	unsigned int divisor_changes;
	int last_divisor;
} SpeakerStats;

void speaker_observe(SpeakerStats* stats, PC* pc);
int save_screenshot(const char* path, const uint16_t* pixels,
					const TextScreen* screen);
void print_screen(const TextScreen* screen);
CPUI386_State print_frame(const PC* pc, const uint16_t* pixels);
int report_finish(const Options* options, PC* pc, uint16_t* pixels,
				  TextScreen* screen, int matched, uint64_t elapsed,
				  int virtual8086_seen, int paging_seen,
				  int paged_virtual8086_seen, const SpeakerStats* speaker);

#endif
