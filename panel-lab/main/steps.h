#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "specs.h"

typedef enum {
	PICTURE_NONE,
	PICTURE_BARS,
	PICTURE_FRAME,
	PICTURE_LANE_TEST
} Picture;

typedef enum { TIMING_60HZ, TIMING_STOCK, TIMING_COUNT } Timing;

typedef enum { VIDEO_BURST, VIDEO_NON_BURST } VideoMode;

typedef enum { CLOCK_STOPS, CLOCK_HS } ClockLane;

typedef enum { ON_AFTER_VIDEO, ON_BEFORE_VIDEO } DisplayOn;

typedef enum { BUS_AFTER_RESET, BUS_BEFORE_RESET } BusOrder;

typedef struct {
	unsigned int width;
	unsigned int height;
	unsigned int hfp;
	unsigned int hsync;
	unsigned int hbp;
	unsigned int vfp;
	unsigned int vsync;
	unsigned int vbp;
	uint32_t clock_hz;
	unsigned int lanes;
	unsigned int lane_mbps;
} StepTiming;

typedef struct {
	unsigned int number;
	const char* name;
	const char* source;
	Picture picture;
	Timing timing;
	VideoMode video;
	ClockLane clock;
	DisplayOn on;
	ResetTiming reset;
	BusOrder bus;
	bool touch_reset;
} Step;

enum { STEP_COUNT = 11, STEP_STOCK_PORCHES = 9 };

extern const Step steps[STEP_COUNT];
extern const StepTiming step_timings[TIMING_COUNT];

VideoSpec step_video(const Step* step);
uint32_t step_millihertz(const Step* step);
