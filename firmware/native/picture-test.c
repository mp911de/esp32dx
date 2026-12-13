#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "picture.h"

enum {
	WIDTH = 64,
	HEIGHT = 48,
	PICTURES = 20000,
	READERS = 3,
	HELD_STEPS = 1000000,
	SLICE_US = 1024,
	HOLD_US = 12000,
	PERIOD_US = 16000,
	FRESH_RUN_US = 2000000
};

static uint32_t canvas[WIDTH * HEIGHT];
static Picture picture;
static atomic_bool finished;
static atomic_uint started;
static atomic_ulong reads;
static atomic_ulong torn;
static atomic_ulong forced;
static atomic_ulong stale;

static void require(int condition, const char* message) {
	if (!condition) {
		fprintf(stderr, "FAIL %s\n", message);
		exit(1);
	}
}

static uint64_t now_ns(void) {
	struct timespec time;
	clock_gettime(CLOCK_MONOTONIC, &time);
	return (uint64_t)time.tv_sec * 1000000000ULL + (uint64_t)time.tv_nsec;
}

static void* reader(void* unused) {
	(void)unused;
	atomic_fetch_add(&started, 1);
	while (!atomic_load(&finished)) {
		PictureView view;
		if (!picture_read_begin(&picture, &view)) {
			continue;
		}
		if (view.pixels != NULL) {
			const uint32_t first = view.pixels[0];
			for (unsigned int y = 0; y < view.height; y++) {
				for (unsigned int x = 0; x < view.width; x++) {
					if (view.pixels[y * view.stride + x] != first) {
						atomic_fetch_add(&torn, 1);
					}
				}
			}
			if (first != view.number) {
				atomic_fetch_add(&torn, 1);
			}
		}
		picture_read_end(&picture);
		atomic_fetch_add(&reads, 1);
	}
	return NULL;
}

static void draw(uint32_t number) {
	for (int i = 0; i < WIDTH * HEIGHT; i++) {
		canvas[i] = number;
	}
}

static void complete_pictures(void) {
	picture_init(&picture, canvas, WIDTH);
	pthread_t threads[READERS];
	for (int i = 0; i < READERS; i++) {
		require(pthread_create(&threads[i], NULL, reader, NULL) == 0,
				"reader thread");
	}
	while (atomic_load(&started) < READERS) {
		sched_yield();
	}
	uint32_t drawn = 0;
	unsigned long skipped = 0;
	while (drawn < PICTURES) {
		if (!picture_draw_begin(&picture)) {
			skipped++;
			continue;
		}
		drawn++;
		draw(drawn);
		picture_draw_end(&picture, 0, 0, WIDTH, HEIGHT);
	}
	atomic_store(&finished, true);
	for (int i = 0; i < READERS; i++) {
		pthread_join(threads[i], NULL);
	}
	printf("picture readers: %lu reads of %u pictures, %lu draws skipped, "
		   "%lu torn\n",
		   atomic_load(&reads), drawn, skipped, atomic_load(&torn));
	require(atomic_load(&reads) > 0, "the readers read no picture");
	require(atomic_load(&torn) == 0, "a reader saw a torn picture");
}

static void held_reader(void) {
	picture_init(&picture, canvas, WIDTH);
	PictureView view;
	require(picture_draw_begin(&picture), "an idle picture refused the Guest");
	picture_draw_end(&picture, 8, 4, 32, 16);
	require(picture_read_begin(&picture, &view), "a reader was refused");
	require(view.pixels == canvas + 4 * WIDTH + 8 && view.width == 32 &&
				view.height == 16 && view.stride == WIDTH && view.number == 1,
			"the view does not name the drawn rectangle");
	PictureView second;
	require(picture_read_begin(&picture, &second),
			"a second reader was refused before any draw was due");
	picture_read_end(&picture);
	const uint64_t started = now_ns();
	for (int i = 0; i < HELD_STEPS; i++) {
		require(!picture_draw_begin(&picture),
				"the Guest drew while a reader held the picture");
	}
	const uint64_t held_ns = now_ns() - started;
	printf("picture held: %d refused draws in %.3f ms\n", HELD_STEPS,
		   (double)held_ns / 1e6);
	require(held_ns < 1000000000ULL, "a refused draw waited for the reader");
	require(!picture_read_begin(&picture, &second),
			"a new reader got in while a refused draw was pending");
	require(!picture_draw_begin(&picture),
			"the Guest drew while the first reader still held the picture");
	picture_read_end(&picture);
	require(picture_draw_begin(&picture), "the Guest stayed refused after release");
	require(!picture_read_begin(&picture, &second),
			"a reader got in while the Guest was drawing");
	picture_draw_end(&picture, 0, 0, 0, 0);
	require(picture_read_begin(&picture, &second), "a reader was refused");
	require(second.pixels == NULL && second.width == 0 && second.number == 2,
			"a blank picture was not named blank");
	picture_read_end(&picture);
}

static void* paced_reader(void* offset) {
	usleep((useconds_t)(uintptr_t)offset);
	bool refused = false;
	uint32_t previous = 0;
	while (!atomic_load(&finished)) {
		PictureView view;
		if (!picture_read_begin(&picture, &view)) {
			usleep(1000);
			continue;
		}
		atomic_fetch_add(&reads, 1);
		if (refused) {
			atomic_fetch_add(&forced, 1);
			if (view.number <= previous) {
				atomic_fetch_add(&stale, 1);
			}
		}
		const unsigned int skipped = atomic_load(&picture.skipped);
		usleep(HOLD_US);
		refused = atomic_load(&picture.skipped) != skipped;
		previous = view.number;
		picture_read_end(&picture);
		usleep(PERIOD_US - HOLD_US);
	}
	return NULL;
}

static void fresh_pictures(void) {
	picture_init(&picture, canvas, WIDTH);
	atomic_store(&finished, false);
	atomic_store(&reads, 0);
	pthread_t threads[2];
	for (uintptr_t i = 0; i < 2; i++) {
		require(pthread_create(&threads[i], NULL, paced_reader,
							   (void*)(i * PERIOD_US / 2)) == 0,
				"reader thread");
	}
	const uint64_t started = now_ns();
	uint32_t drawn = 0;
	while (now_ns() - started < FRESH_RUN_US * 1000ULL) {
		if (picture_draw_begin(&picture)) {
			draw(++drawn);
			picture_draw_end(&picture, 0, 0, WIDTH, HEIGHT);
		}
		usleep(SLICE_US);
	}
	atomic_store(&finished, true);
	for (int i = 0; i < 2; i++) {
		pthread_join(threads[i], NULL);
	}
	printf("picture fresh: two readers holding %d of every %d ms, offset by "
		   "half; %u pictures, %lu reads, %lu reads after a draw was refused "
		   "during the reader's hold, %lu of them saw no newer picture\n",
		   HOLD_US / 1000, PERIOD_US / 1000, drawn, atomic_load(&reads),
		   atomic_load(&forced), atomic_load(&stale));
	require(atomic_load(&forced) > 0,
			"no draw was refused while a paced reader held the picture");
	require(atomic_load(&stale) == 0,
			"a reader got the same picture again after a draw was refused "
			"during its hold");
}

int main(void) {
	held_reader();
	complete_pictures();
	fresh_pictures();
	printf("picture-test passed\n");
	return 0;
}
