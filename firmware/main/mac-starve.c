#include "mac-starve.h"

#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "priority.h"

enum {
	STACK = 65536,
	PASS = 200,
	HAMMERS = 3,
	STILL_TICKS = 2000,
	WAKE_US = 10000,
	SIDE = 64
};

static _Atomic unsigned long high;
static _Atomic unsigned long low[HAMMERS];
static FILE* sink;

static void encode(void) {
	static uint8_t pixels[SIDE * SIDE * 4];
	CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGDataProviderRef provider =
		CGDataProviderCreateWithData(NULL, pixels, sizeof(pixels), NULL);
	CGImageRef image =
		CGImageCreate(SIDE, SIDE, 8, 32, SIDE * 4, space,
					  (CGBitmapInfo)kCGImageAlphaNoneSkipLast, provider, NULL,
					  false, kCGRenderingIntentDefault);
	CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
	CGImageDestinationRef destination =
		CGImageDestinationCreateWithData(data, CFSTR("public.jpeg"), 1, NULL);
	if (image != NULL && destination != NULL) {
		CGImageDestinationAddImage(destination, image, NULL);
		(void)CGImageDestinationFinalize(destination);
	}
	if (destination != NULL) {
		CFRelease(destination);
	}
	CFRelease(data);
	CGImageRelease(image);
	CGDataProviderRelease(provider);
	CGColorSpaceRelease(space);
}

static void touch(unsigned long round) {
	void* block = malloc(64 + (round % 64) * 1024);
	free(block);
	fprintf(sink, "round %lu\n", round);
	CFStringRef text =
		CFStringCreateWithFormat(NULL, NULL, CFSTR("%lu"), round);
	CFRelease(text);
}

static void allocate(void* unused) {
	(void)unused;
	for (unsigned long round = 0;; round++) {
		void* blocks[16];
		for (int index = 0; index < 16; index++) {
			blocks[index] = malloc(16 + ((round + index) % 97) * 512);
		}
		for (int index = 0; index < 16; index++) {
			free(blocks[index]);
		}
		atomic_fetch_add(&low[0], 1);
	}
}

static void print(void* unused) {
	(void)unused;
	for (unsigned long round = 0;; round++) {
		fprintf(sink, "low %lu\n", round);
		atomic_fetch_add(&low[1], 1);
	}
}

static void draw(void* unused) {
	(void)unused;
	for (;;) {
		encode();
		atomic_fetch_add(&low[2], 1);
	}
}

static void lead(void* unused) {
	(void)unused;
	for (unsigned long round = 0;; round++) {
		touch(round);
		atomic_fetch_add(&high, 1);
		vTaskDelay(1);
	}
}

static void* watch(void* unused) {
	(void)unused;
	sigset_t all;
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, NULL);
	unsigned long last = atomic_load(&high);
	TickType_t moved = xTaskGetTickCount();
	unsigned long half[HAMMERS] = {0};
	bool halfway = false;
	for (;;) {
		usleep(WAKE_US);
		const unsigned long now = atomic_load(&high);
		const TickType_t ticks = xTaskGetTickCount();
		if (now != last) {
			last = now;
			moved = ticks;
		}
		if (!halfway && now >= PASS / 2) {
			for (int index = 0; index < HAMMERS; index++) {
				half[index] = atomic_load(&low[index]);
			}
			halfway = true;
		}
		if (now >= PASS) {
			bool hammering = true;
			for (int index = 0; index < HAMMERS; index++) {
				hammering = hammering && atomic_load(&low[index]) > half[index];
			}
			static const char passed[] = "Starvation test passed\n";
			static const char idle[] =
				"Starvation test FAILED, a hammer stopped\n";
			(void)!write(STDERR_FILENO, hammering ? passed : idle,
						 hammering ? sizeof(passed) - 1 : sizeof(idle) - 1);
			_exit(hammering ? 0 : 1);
		}
		if (ticks - moved >= STILL_TICKS) {
			static const char failed[] =
				"Starvation test FAILED, the lead stopped\n";
			(void)!write(STDERR_FILENO, failed, sizeof(failed) - 1);
			_exit(1);
		}
	}
	return NULL;
}

void mac_starve_run(void) {
	sink = fopen("/dev/null", "w");
	pthread_t watcher;
	if (sink == NULL || pthread_create(&watcher, NULL, watch, NULL) != 0) {
		abort();
	}
	xTaskCreate(allocate, "starve allocate", STACK, NULL,
				PRIORITY_SERVICE_SCREEN, NULL);
	xTaskCreate(print, "starve print", STACK, NULL, PRIORITY_SERVICE_SCREEN,
				NULL);
	xTaskCreate(draw, "starve draw", STACK, NULL, PRIORITY_SERVICE_SCREEN,
				NULL);
	xTaskCreate(lead, "starve lead", STACK, NULL, PRIORITY_SERVICE_HTTP, NULL);
	for (;;) {
		vTaskDelay(portMAX_DELAY);
	}
}
