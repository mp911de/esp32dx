#include "steps.h"

const StepTiming step_timings[TIMING_COUNT] = {
	[TIMING_60HZ] = {.width = 1200,
					 .height = 1920,
					 .hfp = 28,
					 .hsync = 10,
					 .hbp = 30,
					 .vfp = 151,
					 .vsync = 4,
					 .vbp = 28,
					 .clock_hz = 160000000,
					 .lanes = 2,
					 .lane_mbps = 1280},
	[TIMING_STOCK] = {.width = 1200,
					  .height = 1920,
					  .hfp = 28,
					  .hsync = 10,
					  .hbp = 30,
					  .vfp = 238,
					  .vsync = 4,
					  .vbp = 28,
					  .clock_hz = 160000000,
					  .lanes = 2,
					  .lane_mbps = 1280}};

const Step steps[STEP_COUNT] = {
	{0, "control", "INVESTIGATION board run step 1, ILI9881C p. 131",
	 PICTURE_NONE, TIMING_60HZ, VIDEO_BURST, CLOCK_STOPS, ON_AFTER_VIDEO,
	 RESET_5MS, BUS_AFTER_RESET, false},
	{1, "stock-60hz", "port-p4.c 637-747 at 60 Hz, launch post 60 Hz",
	 PICTURE_BARS, TIMING_60HZ, VIDEO_BURST, CLOCK_STOPS, ON_AFTER_VIDEO,
	 RESET_5MS, BUS_AFTER_RESET, false},
	{2, "lane-test", "RPI10 mode_flags lack LPM, RP1 491, INVESTIGATION 4",
	 PICTURE_LANE_TEST, TIMING_60HZ, VIDEO_BURST, CLOCK_STOPS, ON_AFTER_VIDEO,
	 RESET_5MS, BUS_AFTER_RESET, false},
	{3, "non-burst", "RPI10 636 mode_flags, no frame ack, RP1 479-489",
	 PICTURE_BARS, TIMING_60HZ, VIDEO_NON_BURST, CLOCK_STOPS, ON_AFTER_VIDEO,
	 RESET_5MS, BUS_AFTER_RESET, false},
	{4, "clock-hs", "RP1 555", PICTURE_BARS, TIMING_60HZ, VIDEO_NON_BURST,
	 CLOCK_HS, ON_AFTER_VIDEO, RESET_5MS, BUS_AFTER_RESET, false},
	{5, "on-before", "RPI10 prepare 472, mainline rpi_10inch_init",
	 PICTURE_BARS, TIMING_60HZ, VIDEO_NON_BURST, CLOCK_HS, ON_BEFORE_VIDEO,
	 RESET_5MS, BUS_AFTER_RESET, false},
	{6, "rpi-reset", "RPI10 prepare 446-467", PICTURE_BARS, TIMING_60HZ,
	 VIDEO_NON_BURST, CLOCK_HS, ON_BEFORE_VIDEO, RESET_120MS, BUS_AFTER_RESET,
	 false},
	{7, "bus-first", "RPI10 prepare_prev_first, mainline ili9882t_prepare LP11",
	 PICTURE_BARS, TIMING_60HZ, VIDEO_NON_BURST, CLOCK_HS, ON_BEFORE_VIDEO,
	 RESET_120MS, BUS_BEFORE_RESET, false},
	{8, "touch-reset", "ilitek_v3_ts_i2c.c ili_v3_ts_resume, RESET_DELAY_MS",
	 PICTURE_BARS, TIMING_60HZ, VIDEO_NON_BURST, CLOCK_HS, ON_BEFORE_VIDEO,
	 RESET_120MS, BUS_BEFORE_RESET, true},
	{9, "stock-porches", "RPI10 491-501 porches, step 8 otherwise",
	 PICTURE_BARS, TIMING_STOCK, VIDEO_NON_BURST, CLOCK_HS, ON_BEFORE_VIDEO,
	 RESET_120MS, BUS_BEFORE_RESET, true},
	{10, "frame", "step 8 at 60 Hz, picture from PSRAM", PICTURE_FRAME,
	 TIMING_60HZ, VIDEO_NON_BURST, CLOCK_HS, ON_BEFORE_VIDEO, RESET_120MS,
	 BUS_BEFORE_RESET, true}};

VideoSpec step_video(const Step* step) {
	const StepTiming* const t = &step_timings[step->timing];
	return (VideoSpec){
		.clock_hz = t->clock_hz,
		.width = t->width,
		.height = t->height,
		.hfp = t->hfp,
		.hsync = t->hsync,
		.hbp = t->hbp,
		.vfp = t->vfp,
		.vsync = t->vsync,
		.vbp = t->vbp,
		.mode = step->video == VIDEO_BURST ? MODE_BURST : MODE_PULSES,
		.format = FORMAT_565,
		.pattern = step->picture == PICTURE_FRAME ? PATTERN_FRAME : PATTERN_BARS,
		.frame_ack = step->video == VIDEO_BURST};
}

uint32_t step_millihertz(const Step* step) {
	const VideoSpec video = step_video(step);
	return spec_millihertz(&video);
}
