#include <stdio.h>
#include <string.h>

#include "main/packet.h"
#include "main/steps.h"
#include "main/verdict.h"

enum { CONTROL = 0, LANE = 2, BARS = 8, FRAME = 10 };

static unsigned int failures;

static void report(bool passed, const char* name, const char* got) {
	failures += !passed;
	printf("%s %s\n     %s\n", passed ? "ok  " : "FAIL", name, got);
}

static StepResult clean(void) {
	StepResult result;
	step_result_clear(&result);
	result.ran = true;
	result.replies = REGISTER_COUNT;
	result.reg_0a = 0x9c;
	result.reg_0e = TEAR_ON;
	result.reg_05 = 0;
	result.tear[0] = TEAR_ON;
	result.tear[1] = TEAR_OFF;
	result.tear[2] = TEAR_ON;
	result.touch_probes = 38;
	result.touch_acks = 38;
	result.touch_last = true;
	result.packets = 2000;
	result.fingers = 300;
	result.hits = LANE_TRIES;
	return result;
}

#define CASE(name, step, expected, ...)                                  \
	do {                                                                 \
		StepResult result = clean();                                     \
		__VA_ARGS__;                                                     \
		const char* const got =                                          \
			verdict_name(step_verdict(&steps[step], &result));           \
		report(strcmp(got, expected) == 0, name " -> " expected, got);   \
	} while (0)

static void packet(uint8_t bytes[TOUCH_PACKET_BYTES], int x, int y) {
	memset(bytes, 0xff, TOUCH_PACKET_BYTES);
	bytes[0] = 0x5b;
	bytes[1] = 0x00;
	bytes[2] = TOUCH_PACKET_BYTES;
	bytes[3] = 0x00;
	if (x >= 0) {
		bytes[9] = (uint8_t)(x >> 8);
		bytes[10] = (uint8_t)x;
		bytes[11] = (uint8_t)(y >> 8);
		bytes[12] = (uint8_t)y;
		bytes[13] = 0x40;
	}
	uint8_t sum = 0;
	bytes[TOUCH_PACKET_BYTES - 1] = 0;
	for (unsigned int i = 0; i < TOUCH_PACKET_BYTES; i++) {
		sum = (uint8_t)(sum + bytes[i]);
	}
	bytes[TOUCH_PACKET_BYTES - 1] = (uint8_t)-sum;
}

static void parse_case(const char* name, const uint8_t* bytes, TouchKind kind,
					   unsigned int fingers, unsigned int x, unsigned int y) {
	const TouchReport got = touch_parse(bytes);
	char text[96];
	(void)snprintf(text, sizeof(text), "kind=%d fingers=%u x=%u y=%u",
				   (int)got.kind, got.fingers, got.x, got.y);
	report(got.kind == kind && got.fingers == fingers &&
			   (fingers == 0 || (got.x == x && got.y == y)),
		   name, text);
}

static void timing_case(unsigned int step, uint32_t expected_mhz) {
	const uint32_t got = step_millihertz(&steps[step]);
	char name[64];
	char text[64];
	(void)snprintf(name, sizeof(name), "step %u refresh %u.%02u Hz +-0.01",
				   step, expected_mhz / 1000U, expected_mhz % 1000U / 10U);
	(void)snprintf(text, sizeof(text), "%u mHz", got);
	report(got + 10U >= expected_mhz && got <= expected_mhz + 10U, name, text);
}

static void result_case(const char* name, const StepResult* results,
						const char* expected) {
	char line[320];
	result_write(results, line, sizeof(line));
	report(strstr(line, expected) != NULL, name, line);
}

static void all_ran(StepResult results[STEP_COUNT], StepVerdict video) {
	for (unsigned int n = 0; n < STEP_COUNT; n++) {
		results[n] = clean();
		if (video == VERDICT_NO_TOUCH_DATA) {
			results[n].packets = 0;
		}
	}
	results[LANE].hits = 0;
}

int main(void) {
	CASE("control tear wrong", CONTROL, "CONTROL_FAILED",
		 result.tear[1] = TEAR_ON);
	CASE("control no replies", CONTROL, "CONTROL_FAILED", result.replies = 0);
	CASE("control 0x41 silent", CONTROL, "NO_TOUCH_CHIP",
		 result.touch_acks = 0);
	CASE("control good", CONTROL, "CONTROL_OK");
	CASE("board restarted", BARS, "CRASHED", result.crashed = true);
	CASE("board restarted in control", CONTROL, "CRASHED",
		 result.crashed = true);
	CASE("DPI panel refused", BARS, "P4_FAILED", result.failed = FAILED_VIDEO);
	CASE("lane test 0x41 silent after", LANE, "HS_STOPS_PANEL",
		 result.touch_last = false);
	CASE("lane test errors counted", LANE, "LANES_REFUSED", result.hits = 0;
		 result.reg_05 = 3);
	CASE("lane test nothing seen", LANE, "HS_NOT_SEEN", result.hits = 0);
	CASE("lane test some hits", LANE, "SIGNAL_QUALITY", result.hits = 57);
	CASE("lane test all hits", LANE, "TWO_LANES_DECODE");
	CASE("lane test all hits, panel error, run of 2026-12-20", LANE,
		 "LINK_ERRORS", result.host_errors = 0x40);
	CASE("video with start-sync errors", BARS, "LINK_ERRORS",
		 result.host_errors = 0x02);
	CASE("video 0x41 stopped", BARS, "PANEL_HUNG", result.touch_last = false);
	CASE("video reads silent", BARS, "READS_FAIL", result.replies = 0);
	CASE("frame underruns", FRAME, "MEMORY_TOO_SLOW", result.underruns = 4);
	CASE("bars ignore underruns", BARS, "CLEAN", result.underruns = 4);
	CASE("video error counter", BARS, "LINK_ERRORS", result.reg_05 = 0x81);
	CASE("video no touch data", BARS, "NO_TOUCH_DATA", result.packets = 0);
	CASE("video no finger", BARS, "CLEAN_NO_FINGER", result.fingers = 0);
	CASE("video clean", BARS, "CLEAN");
	CASE("not reached", BARS, "NOT_RUN", result.ran = false);

	uint8_t bytes[TOUCH_PACKET_BYTES];
	packet(bytes, 600, 960);
	parse_case("touch valid finger packet", bytes, TOUCH_VALID, 1, 600, 960);
	packet(bytes, -1, 0);
	parse_case("touch no finger, points all FF", bytes, TOUCH_VALID, 0, 0, 0);
	packet(bytes, 600, 960);
	bytes[20] ^= 0x01;
	parse_case("touch bad checksum", bytes, TOUCH_BAD_SUM, 0, 0, 0);
	packet(bytes, 600, 960);
	bytes[0] = 0xaa;
	parse_case("touch wrong id", bytes, TOUCH_IGNORED, 0, 0, 0);

	timing_case(1, 60000);
	timing_case(10, 60000);
	timing_case(STEP_STOCK_PORCHES, 57620);

	StepResult results[STEP_COUNT];
	all_ran(results, VERDICT_NO_TOUCH_DATA);
	results[CONTROL].tear[0] = UNKNOWN;
	result_case("overall control failed", results, "RESULT CONTROL_FAILED");
	all_ran(results, VERDICT_NO_TOUCH_DATA);
	results[5].packets = 100;
	result_case("overall first clean", results,
				"RESULT CLEAN_AT_STEP 5: photo decides");
	all_ran(results, VERDICT_NO_TOUCH_DATA);
	results[STEP_STOCK_PORCHES].packets = 100;
	result_case("overall only stock porches clean", results,
				"RESULT CLEAN_AT_STEP 9: photo decides. Steps 3 to 8 at 60 Hz "
				"were not clean: the shorter front porch hurts");
	all_ran(results, VERDICT_NO_TOUCH_DATA);
	result_case("overall failed", results,
				"RESULT FAILED: last step 10 verdict NO_TOUCH_DATA. Missing "
				"fact: how the ILI79600A is put in two lane mode (register or "
				"pin), not public. Lane test verdict HS_NOT_SEEN");

	printf("%u failed\n", failures);
	return failures != 0;
}
