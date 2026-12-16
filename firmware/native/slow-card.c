#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static uint64_t delay_ns;

__attribute__((constructor)) static void read_settings(void) {
	const char* ms = getenv("SLOW_CARD_MS");
	delay_ns = ms != NULL ? strtoull(ms, NULL, 10) * 1000000 : 0;
}

static size_t slow_fwrite(const void* data, size_t size, size_t count,
						  FILE* file) {
	if (size * count >= 4096) {
		const uint64_t end = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) + delay_ns;
		while (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) < end) {
		}
	}
	return fwrite(data, size, count, file);
}

typedef size_t Write(const void*, size_t, size_t, FILE*);
static const struct {
	Write* replacing;
	Write* replaced;
} interpose_fwrite __attribute__((used, section("__DATA,__interpose"))) = {
	slow_fwrite, fwrite};
