#include "run.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "link.h"
#include "packet.h"
#include "rig.h"
#include "steps.h"
#include "verdict.h"

enum {
	SAVED_MAGIC = 0x50414e35,
	STALL_MS = 20000,
	BACKLIGHT = 15,
	TOUCH_POLL_MS = 17,
	LOOK_SECONDS = 20,
	SETTLE_SECONDS = 3,
	BARS_PHOTO_SECONDS = 25,
	FRAME_PHOTO_SECONDS = 60,
	TOUCH_SECONDS = 10,
	WORKER_STACK = 8192,
	WORKER_PRIORITY = 2,
	LINE = 640
};

typedef struct {
	uint32_t magic;
	uint32_t size;
	bool running;
	unsigned int current;
	StepResult results[STEP_COUNT];
} Saved;

static const char* const tag = "lab";
static RTC_NOINIT_ATTR Saved saved;
static _Atomic int64_t deadline = INT64_MAX;
static _Atomic bool finished;
static TaskHandle_t worker;
static unsigned int last_step;

static const char* const bars_text =
	"8 equal bars across the 1200 pixel side: white yellow cyan green magenta "
	"red blue black. Made by the DSI host, not from memory";
static const char* const frame_text =
	"white border on all four edges, even grid, corners clockwise from the "
	"first pixel red, green, yellow, blue. Counter clockwise means mirrored. "
	"Read from PSRAM";

static void alive(void) {
	atomic_store(&deadline,
				 esp_timer_get_time() + (int64_t)STALL_MS * 1000);
}

static bool touch_probe(StepResult* result) {
	const bool answered = rig_probe(RIG_TOUCH);
	result->touch_probes++;
	result->touch_acks += answered;
	result->touch_last = answered;
	return answered;
}

static void touch_poll(StepResult* result) {
	uint8_t bytes[TOUCH_PACKET_BYTES];
	if (!rig_touch_packet(bytes)) {
		return;
	}
	if (result->reads++ == 0) {
		memcpy(result->raw, bytes, sizeof(bytes));
	}
	const TouchReport report = touch_parse(bytes);
	result->packets += report.kind == TOUCH_VALID;
	result->bad_sums += report.kind == TOUCH_BAD_SUM;
	if (report.kind != TOUCH_VALID) {
		return;
	}
	if (report.fingers > 0 && result->fingers++ == 0) {
		result->first_x = report.x;
		result->first_y = report.y;
		memcpy(result->raw, bytes, sizeof(bytes));
		result->raw_kept = true;
	}
}

static void hex(char* text, size_t size, const uint8_t* bytes, size_t count) {
	size_t used = 0;
	text[0] = '\0';
	for (size_t i = 0; i < count && used + 2 < size; i++) {
		used += (size_t)snprintf(text + used, size - used, "%02x", bytes[i]);
	}
}

static void touch_info(void) {
	uint8_t version[RIG_TOUCH_VERSION] = {0};
	uint8_t info[RIG_TOUCH_INFO] = {0};
	char text[2 * RIG_TOUCH_INFO + 2];
	const esp_err_t done = rig_touch_info(version, info);
	hex(text, sizeof(text), version, sizeof(version));
	ESP_LOGI(tag, "TOUCH_INFO result=%s protocol=%s", esp_err_to_name(done),
			 text);
	hex(text, sizeof(text), info, sizeof(info));
	ESP_LOGI(tag, "TOUCH_INFO fw=%u.%u.%u.%u all=%s", info[16], info[17],
			 info[18], info[19], text);
}

static bool display_on(void) {
	const bool sent = rig_send(0x29, NULL, 0) == ESP_OK;
	ESP_LOGI(tag, "DISPLAY_ON 0x29 sent=%s", sent ? "yes" : "no");
	return sent;
}

static void read_registers(StepResult* result) {
	static const struct {
		uint8_t reg;
		uint8_t size;
	} list[REGISTER_COUNT] = {{0x04, 3}, {0x09, 4}, {0x0a, 1}, {0x0b, 1},
							  {0x0c, 1}, {0x0d, 1}, {0x0e, 1}, {0x0f, 1},
							  {0xda, 1}, {0xdb, 1}, {0xdc, 1}, {0x05, 1}};
	char text[LINE] = "";
	size_t used = 0;
	link_reset(false);
	rig_sleep_ms(20);
	for (size_t i = 0; i < REGISTER_COUNT; i++) {
		uint8_t bytes[4];
		const bool answered = link_read(list[i].reg, bytes, list[i].size);
		char value[12] = "-";
		if (answered) {
			hex(value, sizeof(value), bytes, list[i].size);
		}
		used += (size_t)snprintf(text + used, sizeof(text) - used, " %02x=%s",
								 list[i].reg, value);
		result->replies += answered;
		const int byte = answered ? bytes[0] : UNKNOWN;
		if (list[i].reg == 0x0a) {
			result->reg_0a = byte;
		} else if (list[i].reg == 0x0e) {
			result->reg_0e = byte;
		} else if (list[i].reg == 0x05) {
			result->reg_05 = byte;
		}
	}
	ESP_LOGI(tag, "REGS replies=%u/%d%s", result->replies, REGISTER_COUNT,
			 text);
}

static int read_tear(void) {
	uint8_t value = 0;
	return link_read(0x0e, &value, 1) ? value : UNKNOWN;
}

static void sample_errors(StepResult* result, bool log) {
	LinkSample sample;
	link_sample(&sample);
	result->host_errors |= sample.host_errors;
	result->link_errors |= sample.link_errors;
	if (log && link_faulty(&sample)) {
		char names[400];
		link_describe(&sample, names, sizeof(names));
		ESP_LOGW(tag, "P4_DSI pll=%s errors=%s",
				 (sample.status & 1U) ? "locked" : "UNLOCKED", names);
	}
}

static void window(unsigned int seconds, Picture picture, StepResult* result) {
	for (unsigned int second = 0; second < seconds; second++) {
		alive();
		const int64_t start = esp_timer_get_time();
		const RigFrames before = rig_frames();
		if (!touch_probe(result)) {
			ESP_LOGW(tag, "TOUCH 0x41 silent at second %u", second);
		}
		for (int64_t slot = start; slot < start + 1000000;
			 slot += TOUCH_POLL_MS * 1000) {
			const int64_t wait = slot - esp_timer_get_time();
			if (wait > 1000) {
				vTaskDelay(pdMS_TO_TICKS((uint32_t)(wait / 1000)));
			}
			touch_poll(result);
		}
		const int64_t rest = start + 1000000 - esp_timer_get_time();
		if (rest > 1000) {
			vTaskDelay(pdMS_TO_TICKS((uint32_t)(rest / 1000)));
		}
		if (picture == PICTURE_FRAME) {
			const RigFrames after = rig_frames();
			result->frames += after.frames - before.frames;
			result->underruns += after.underruns - before.underruns;
			result->frames_ms +=
				(uint32_t)((esp_timer_get_time() - start) / 1000);
		}
		sample_errors(result, picture != PICTURE_NONE);
	}
}

static void control(StepResult* result) {
	static const uint8_t zero = 0x00;
	result->tear[0] = read_tear();
	result->tear[1] = (rig_send(0x34, NULL, 0) == ESP_OK) ? read_tear() : UNKNOWN;
	result->tear[2] = (rig_send(0x35, &zero, 1) == ESP_OK) ? read_tear() : UNKNOWN;
	if (touch_probe(result)) {
		touch_info();
	}
	ESP_LOGI(tag, "LOOK NOW: dim the room, does the black panel glow? %d s",
			 LOOK_SECONDS);
	window(LOOK_SECONDS, PICTURE_NONE, result);
}

static void lane_test(StepResult* result) {
	static const uint8_t zero = 0x00;
	(void)touch_probe(result);
	for (unsigned int i = 0; i < LANE_TRIES; i++) {
		alive();
		if (!(rig_send(0x35, &zero, 1) == ESP_OK)) {
			continue;
		}
		link_speed(true);
		const bool sent = (rig_send(0x34, NULL, 0) == ESP_OK);
		(void)link_settle();
		link_speed(false);
		result->hits += sent && read_tear() == TEAR_OFF;
	}
	sample_errors(result, true);
	(void)touch_probe(result);
}

static void video(const Step* step, StepResult* result) {
	const bool frame = step->picture == PICTURE_FRAME;
	const char* const expect = frame ? frame_text : bars_text;
	const VideoSpec spec = step_video(step);
	const esp_err_t started = rig_video_start(spec);
	if (started != ESP_OK) {
		ESP_LOGE(tag, "VIDEO failed: %s", esp_err_to_name(started));
		result->failed = frame ? FAILED_FRAME : FAILED_VIDEO;
		return;
	}
	ESP_LOGI(tag, "VIDEO started %s %u.%03u Hz",
			 spec.mode == MODE_BURST ? "burst" : "non-burst",
			 (unsigned int)(step_millihertz(step) / 1000U),
			 (unsigned int)(step_millihertz(step) % 1000U));
	if (step->on == ON_AFTER_VIDEO) {
		(void)display_on();
	}
	window(SETTLE_SECONDS, step->picture, result);
	ESP_LOGI(tag, "PHOTOGRAPH IT NOW %d s, no finger on the glass. Expect: %s",
			 frame ? FRAME_PHOTO_SECONDS : BARS_PHOTO_SECONDS, expect);
	window(frame ? FRAME_PHOTO_SECONDS : BARS_PHOTO_SECONDS, step->picture,
		   result);
	ESP_LOGI(tag,
			 "TOUCH NOW: hold one finger on the panel, %d s. The picture "
			 "stays: %s",
			 TOUCH_SECONDS, expect);
	window(TOUCH_SECONDS, step->picture, result);
	ESP_LOGI(tag, "TOUCH DONE: lift the finger");
}

static void field_hex(char* text, size_t size, int value) {
	if (value == UNKNOWN) {
		(void)snprintf(text, size, "-");
	} else {
		(void)snprintf(text, size, "%02x", value);
	}
}

static void log_step(unsigned int n) {
	const Step* const step = &steps[n];
	const StepResult* const r = &saved.results[n];
	const bool video_step =
		step->picture == PICTURE_BARS || step->picture == PICTURE_FRAME;
	const bool frame = step->picture == PICTURE_FRAME;
	const uint32_t hz = step_millihertz(step);
	const uint32_t measured = step_measured_mhz(r);
	char hz_text[16] = "-";
	char measured_text[16] = "-";
	char reg_0a[4];
	char reg_05[4];
	char reg_0e[16];
	char xy[24] = "-";
	char underrun_text[16] = "-";
	char hits[16] = "-";
	char line[LINE];
	if (video_step) {
		(void)snprintf(hz_text, sizeof(hz_text), "%" PRIu32 ".%02" PRIu32,
					   hz / 1000U, hz % 1000U / 10U);
	}
	if (frame) {
		(void)snprintf(measured_text, sizeof(measured_text),
					   "%" PRIu32 ".%02" PRIu32, measured / 1000U,
					   measured % 1000U / 10U);
		(void)snprintf(underrun_text, sizeof(underrun_text), "%" PRIu32,
					   r->underruns);
	}
	field_hex(reg_0a, sizeof(reg_0a), r->reg_0a);
	field_hex(reg_05, sizeof(reg_05), r->reg_05);
	if (step->picture == PICTURE_NONE) {
		char parts[3][4];
		for (unsigned int i = 0; i < 3; i++) {
			field_hex(parts[i], sizeof(parts[i]), r->tear[i]);
		}
		(void)snprintf(reg_0e, sizeof(reg_0e), "%s/%s/%s", parts[0], parts[1],
					   parts[2]);
	} else {
		field_hex(reg_0e, sizeof(reg_0e), r->reg_0e);
	}
	if (r->fingers > 0) {
		(void)snprintf(xy, sizeof(xy), "%u,%u", r->first_x, r->first_y);
	}
	if (step->picture == PICTURE_LANE_TEST) {
		(void)snprintf(hits, sizeof(hits), "%u/%d", r->hits, LANE_TRIES);
	}
	(void)snprintf(
		line, sizeof(line),
		"STEP %u name=%s hz=%s lane=%u mode=%s clock=%s on=%s reset=%s "
		"bus=%s touchreset=%s replies=%u/%d 0A=%s 0E=%s 05=%s touch=%s "
		"ack=%u/%u packets=%u badsum=%u finger=%u xy=%s underruns=%s "
		"host_errors=0x%08" PRIx32 ",0x%08" PRIx32
		" measured_hz=%s hits=%s verdict=%s",
		n, step->name, hz_text, step_timings[step->timing].lane_mbps,
		!video_step						 ? "-"
		: step->video == VIDEO_BURST ? "burst"
									 : "nonburst",
		step->clock == CLOCK_HS ? "hs" : "stops",
		!video_step					   ? "-"
		: step->on == ON_AFTER_VIDEO ? "after"
									 : "before",
		step->reset == RESET_5MS ? "5ms" : "120ms",
		step->bus == BUS_AFTER_RESET ? "after" : "before",
		step->touch_reset ? "yes" : "no", r->replies, REGISTER_COUNT, reg_0a,
		reg_0e, reg_05, r->touch_last ? "answers" : "silent", r->touch_acks,
		r->touch_probes, r->packets, r->bad_sums, r->fingers, xy,
		underrun_text, r->host_errors, r->link_errors, measured_text, hits,
		verdict_name(step_verdict(step, r)));
	ESP_LOGI(tag, "%s", line);
	if (r->failed != FAILED_NONE) {
		ESP_LOGE(tag, "STEP %u P4 side stopped at %s", n,
				 failure_name(r->failed));
	}
	char raw[2 * TOUCH_PACKET_BYTES + 1] = "-";
	if (r->reads > 0) {
		hex(raw, sizeof(raw), r->raw, TOUCH_PACKET_BYTES);
	}
	ESP_LOGI(tag, "TOUCH %u raw=%s reads=%u%s", n, raw, r->reads,
			 r->raw_kept ? " first finger packet" : " first packet read");
	char names[400];
	const LinkSample all = {.host_errors = r->host_errors,
							.link_errors = r->link_errors};
	link_describe(&all, names, sizeof(names));
	ESP_LOGI(tag, "ERRORS %u %s", n, names);
}

static bool step_power(StepResult* result) {
	const esp_err_t powered = rig_power_on();
	if (powered != ESP_OK) {
		ESP_LOGE(tag, "POWER failed: %s", esp_err_to_name(powered));
		result->failed = FAILED_POWER;
	}
	return powered == ESP_OK;
}

static bool step_bus(const Step* step, StepResult* result) {
	const StepTiming* const timing = &step_timings[step->timing];
	const esp_err_t opened =
		rig_bus_open((BusSpec){.lanes = timing->lanes,
							   .mbps = timing->lane_mbps,
							   .clock_hs = step->clock == CLOCK_HS});
	if (opened != ESP_OK) {
		ESP_LOGE(tag, "BUS failed: %s", esp_err_to_name(opened));
		result->failed = FAILED_BUS;
	}
	return opened == ESP_OK;
}

static void run_step(unsigned int n) {
	const Step* const step = &steps[n];
	StepResult* const result = &saved.results[n];
	static const uint8_t rgb565 = 0x55;
	alive();
	saved.current = n;
	step_result_clear(result);
	result->ran = true;
	ESP_LOGI(tag, "STEP_START %u name=%s source=%s", n, step->name,
			 step->source);
	rig_off();
	const bool ready =
		step->bus == BUS_AFTER_RESET
			? step_power(result) && step_bus(step, result)
			: step_bus(step, result) && step_power(result);
	alive();
	if (ready && rig_setup(step->reset, &rgb565) != ESP_OK) {
		result->failed = FAILED_SETUP;
	}
	if (ready && result->failed == FAILED_NONE) {
		if (step->picture != PICTURE_NONE && step->picture != PICTURE_LANE_TEST &&
			step->on == ON_BEFORE_VIDEO) {
			(void)display_on();
		}
		ESP_LOGI(tag, "BACKLIGHT %d of 31 sent=%s", BACKLIGHT,
				 esp_err_to_name(rig_light(BACKLIGHT)));
		if (step->touch_reset) {
			ESP_LOGI(tag, "TOUCH_RESET result=%s",
					 esp_err_to_name(rig_touch_reset()));
		}
		alive();
		switch (step->picture) {
			case PICTURE_NONE:
				control(result);
				break;
			case PICTURE_LANE_TEST:
				lane_test(result);
				break;
			default:
				video(step, result);
				break;
		}
	}
	alive();
	if (ready && result->failed == FAILED_NONE) {
		read_registers(result);
		if (step->picture == PICTURE_FRAME) {
			link_reset(true);
		}
	}
	log_step(n);
}

static void log_summary(void) {
	char line[LINE];
	ESP_LOGI(tag, "==== SUMMARY ====");
	ESP_LOGI(tag, "step name           verdict          replies 05 touch "
				  "packets finger hits hz");
	for (unsigned int n = 0; n < STEP_COUNT; n++) {
		const StepResult* const r = &saved.results[n];
		char reg_05[4];
		field_hex(reg_05, sizeof(reg_05), r->reg_05);
		const uint32_t hz = step_millihertz(&steps[n]);
		ESP_LOGI(tag, "%4u %-14s %-16s %2u/%d %2s %-7s %7u %6u %3u %2" PRIu32
				 ".%02" PRIu32,
				 n, steps[n].name, verdict_name(step_verdict(&steps[n], r)),
				 r->replies, REGISTER_COUNT, reg_05,
				 r->touch_last ? "answers" : "silent", r->packets, r->fingers,
				 r->hits, hz / 1000U, hz % 1000U / 10U);
	}
	result_write(saved.results, line, sizeof(line));
	ESP_LOGI(tag, "%s", line);
	ESP_LOGI(tag, "==== END ====");
}

static void work(void* context) {
	(void)context;
	for (unsigned int n = saved.current; n <= last_step; n++) {
		run_step(n);
	}
	atomic_store(&finished, true);
	vTaskDelete(NULL);
}

static bool start_worker(unsigned int from) {
	saved.current = from;
	atomic_store(&finished, false);
	alive();
	return xTaskCreatePinnedToCore(work, "steps", WORKER_STACK, NULL,
								   WORKER_PRIORITY, &worker, 1) == pdPASS;
}

void run_prepare(bool crashed) {
	if (saved.magic != SAVED_MAGIC || saved.size != sizeof(saved)) {
		memset(&saved, 0, sizeof(saved));
		saved.magic = SAVED_MAGIC;
		saved.size = sizeof(saved);
		for (unsigned int n = 0; n < STEP_COUNT; n++) {
			step_result_clear(&saved.results[n]);
		}
	}
	if (saved.running && crashed && saved.current < STEP_COUNT) {
		saved.results[saved.current].ran = true;
		saved.results[saved.current].crashed = true;
		ESP_LOGE(tag, "CRASHED during step %u", saved.current);
	}
	saved.running = false;
}

bool run_steps(unsigned int from, unsigned int to) {
	last_step = to;
	saved.running = true;
	bool started = start_worker(from);
	while (started && !atomic_load(&finished)) {
		vTaskDelay(pdMS_TO_TICKS(200));
		if (atomic_load(&finished) ||
			esp_timer_get_time() <= atomic_load(&deadline)) {
			continue;
		}
		const unsigned int stuck = saved.current;
		ESP_LOGE(tag, "STALL step %u made no progress for %d s", stuck,
				 STALL_MS / 1000);
		vTaskDelete(worker);
		saved.results[stuck].failed = FAILED_STALL;
		log_step(stuck);
		if (stuck >= to) {
			break;
		}
		started = start_worker(stuck + 1);
	}
	saved.running = false;
	log_summary();
	return started;
}
