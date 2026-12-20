#include "verdict.h"

#include <stdio.h>
#include <string.h>

enum { START_ERRORS = 0x0003, PANEL_ERRORS = 0xffff };

void step_result_clear(StepResult* result) {
	memset(result, 0, sizeof(*result));
	result->reg_0a = UNKNOWN;
	result->reg_0e = UNKNOWN;
	result->reg_05 = UNKNOWN;
	for (unsigned int i = 0; i < 3; i++) {
		result->tear[i] = UNKNOWN;
	}
}

static StepVerdict control_verdict(const StepResult* result) {
	const bool tear_ok = result->tear[0] == TEAR_ON &&
						 result->tear[1] == TEAR_OFF &&
						 result->tear[2] == TEAR_ON;
	if (!tear_ok || result->replies == 0) {
		return VERDICT_CONTROL_FAILED;
	}
	return result->touch_acks == 0 ? VERDICT_NO_TOUCH_CHIP
								   : VERDICT_CONTROL_OK;
}

static StepVerdict lane_verdict(const StepResult* result) {
	if (!result->touch_last) {
		return VERDICT_HS_STOPS_PANEL;
	}
	if (result->hits == 0) {
		return result->reg_05 > 0	 ? VERDICT_LANES_REFUSED
			   : result->reg_05 == 0 ? VERDICT_HS_NOT_SEEN
									 : VERDICT_READS_FAIL;
	}
	if ((result->host_errors & PANEL_ERRORS) != 0) {
		return VERDICT_LINK_ERRORS;
	}
	return result->hits < LANE_TRIES ? VERDICT_SIGNAL_QUALITY
									 : VERDICT_TWO_LANES_DECODE;
}

static StepVerdict video_verdict(const Step* step, const StepResult* result) {
	if (!result->touch_last) {
		return VERDICT_PANEL_HUNG;
	}
	if (result->replies < REGISTER_COUNT) {
		return VERDICT_READS_FAIL;
	}
	if (step->picture == PICTURE_FRAME && result->underruns > 0) {
		return VERDICT_MEMORY_TOO_SLOW;
	}
	if (result->reg_05 != 0 || (result->host_errors & START_ERRORS) != 0) {
		return VERDICT_LINK_ERRORS;
	}
	if (result->packets == 0) {
		return VERDICT_NO_TOUCH_DATA;
	}
	return result->fingers == 0 ? VERDICT_CLEAN_NO_FINGER : VERDICT_CLEAN;
}

StepVerdict step_verdict(const Step* step, const StepResult* result) {
	if (!result->ran) {
		return VERDICT_NOT_RUN;
	}
	if (result->crashed) {
		return VERDICT_CRASHED;
	}
	if (result->failed != FAILED_NONE) {
		return VERDICT_P4_FAILED;
	}
	switch (step->picture) {
		case PICTURE_NONE:
			return control_verdict(result);
		case PICTURE_LANE_TEST:
			return lane_verdict(result);
		default:
			return video_verdict(step, result);
	}
}

const char* verdict_name(StepVerdict verdict) {
	static const char* const names[VERDICT_COUNT] = {
		"NOT_RUN",		   "CRASHED",		  "P4_FAILED",
		"CONTROL_FAILED",  "NO_TOUCH_CHIP",	  "CONTROL_OK",
		"HS_STOPS_PANEL",  "LANES_REFUSED",	  "HS_NOT_SEEN",
		"SIGNAL_QUALITY",  "TWO_LANES_DECODE", "PANEL_HUNG",
		"READS_FAIL",	   "MEMORY_TOO_SLOW", "LINK_ERRORS",
		"NO_TOUCH_DATA",   "CLEAN_NO_FINGER", "CLEAN"};
	return (unsigned int)verdict < VERDICT_COUNT ? names[verdict] : "unknown";
}

const char* failure_name(Failure failure) {
	static const char* const names[FAILED_COUNT] = {
		"none", "power", "bus", "setup", "video", "frame", "stall"};
	return (unsigned int)failure < FAILED_COUNT ? names[failure] : "unknown";
}

uint32_t step_measured_mhz(const StepResult* result) {
	return result->frames_ms == 0
			   ? 0
			   : (uint32_t)((uint64_t)result->frames * 1000000U /
							result->frames_ms);
}

static bool video_step(const Step* step) {
	return step->picture == PICTURE_BARS || step->picture == PICTURE_FRAME;
}

void result_write(const StepResult results[STEP_COUNT], char* line,
				  size_t size) {
	const StepVerdict control = step_verdict(&steps[0], &results[0]);
	if (control == VERDICT_CONTROL_FAILED || control == VERDICT_CRASHED ||
		control == VERDICT_P4_FAILED) {
		(void)snprintf(line, size,
					   "RESULT CONTROL_FAILED: step 0 verdict %s, nothing "
					   "else is proven",
					   verdict_name(control));
		return;
	}
	for (unsigned int n = 0; n < STEP_COUNT; n++) {
		if (video_step(&steps[n]) &&
			step_verdict(&steps[n], &results[n]) == VERDICT_CLEAN) {
			(void)snprintf(
				line, size, "RESULT CLEAN_AT_STEP %u: photo decides%s", n,
				n == STEP_STOCK_PORCHES
					? ". Steps 3 to 8 at 60 Hz were not clean: the shorter "
					  "front porch hurts"
					: "");
			return;
		}
	}
	unsigned int last = 0;
	for (unsigned int n = 0; n < STEP_COUNT; n++) {
		if (results[n].ran) {
			last = n;
		}
	}
	unsigned int lane = 0;
	while (lane < STEP_COUNT && steps[lane].picture != PICTURE_LANE_TEST) {
		lane++;
	}
	(void)snprintf(
		line, size,
		"RESULT FAILED: last step %u verdict %s. Missing fact: how the "
		"ILI79600A is put in two lane mode (register or pin), not public. "
		"Lane test verdict %s",
		last, verdict_name(step_verdict(&steps[last], &results[last])),
		lane < STEP_COUNT ? verdict_name(step_verdict(&steps[lane], &results[lane]))
						  : "-");
}
