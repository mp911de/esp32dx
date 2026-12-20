#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "packet.h"
#include "steps.h"

typedef enum {
	FAILED_NONE,
	FAILED_POWER,
	FAILED_BUS,
	FAILED_SETUP,
	FAILED_VIDEO,
	FAILED_FRAME,
	FAILED_STALL,
	FAILED_COUNT
} Failure;

typedef enum {
	VERDICT_NOT_RUN,
	VERDICT_CRASHED,
	VERDICT_P4_FAILED,
	VERDICT_CONTROL_FAILED,
	VERDICT_NO_TOUCH_CHIP,
	VERDICT_CONTROL_OK,
	VERDICT_HS_STOPS_PANEL,
	VERDICT_LANES_REFUSED,
	VERDICT_HS_NOT_SEEN,
	VERDICT_SIGNAL_QUALITY,
	VERDICT_TWO_LANES_DECODE,
	VERDICT_PANEL_HUNG,
	VERDICT_READS_FAIL,
	VERDICT_MEMORY_TOO_SLOW,
	VERDICT_LINK_ERRORS,
	VERDICT_NO_TOUCH_DATA,
	VERDICT_CLEAN_NO_FINGER,
	VERDICT_CLEAN,
	VERDICT_COUNT
} StepVerdict;

enum {
	UNKNOWN = -1,
	REGISTER_COUNT = 12,
	LANE_TRIES = 100,
	TEAR_ON = 0x80,
	TEAR_OFF = 0x00
};

typedef struct {
	bool ran;
	bool crashed;
	Failure failed;
	unsigned int replies;
	int reg_0a;
	int reg_0e;
	int reg_05;
	int tear[3];
	unsigned int touch_probes;
	unsigned int touch_acks;
	bool touch_last;
	unsigned int reads;
	unsigned int packets;
	unsigned int bad_sums;
	unsigned int fingers;
	unsigned int first_x;
	unsigned int first_y;
	bool raw_kept;
	uint8_t raw[TOUCH_PACKET_BYTES];
	uint32_t underruns;
	uint32_t host_errors;
	uint32_t link_errors;
	uint32_t frames;
	uint32_t frames_ms;
	unsigned int hits;
} StepResult;

void step_result_clear(StepResult* result);
StepVerdict step_verdict(const Step* step, const StepResult* result);
const char* verdict_name(StepVerdict verdict);
const char* failure_name(Failure failure);
uint32_t step_measured_mhz(const StepResult* result);
void result_write(const StepResult results[STEP_COUNT], char* line,
				  size_t size);
