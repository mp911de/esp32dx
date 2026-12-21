#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "guard.h"
#include "link.h"
#include "packet.h"
#include "request.h"
#include "rig.h"
#include "run.h"

enum {
	REPLY = 2560,
	WHY = 160,
	MCU_GAP_MS = 6,
	TOUCH_POLL_MS = 17,
	READ_MAX = 97,
	SEND_TICKS = pdMS_TO_TICKS(1000)
};

typedef struct {
	char text[REPLY];
	size_t used;
} Reply;

static const char* const tag = "lab";
static PanelMemory memory;
static Reply reply;
static esp_err_t rig_result = ESP_FAIL;
static const char* boot_reason = "?";

static const char* reset_name(esp_reset_reason_t reason) {
	switch (reason) {
		case ESP_RST_POWERON:
			return "power-on";
		case ESP_RST_EXT:
			return "reset-pin";
		case ESP_RST_SW:
			return "software-restart";
		case ESP_RST_PANIC:
		case ESP_RST_CPU_LOCKUP:
			return "crash";
		case ESP_RST_INT_WDT:
		case ESP_RST_TASK_WDT:
		case ESP_RST_WDT:
			return "watchdog";
		case ESP_RST_BROWNOUT:
			return "brownout";
		case ESP_RST_USB:
		case ESP_RST_JTAG:
			return "usb-or-jtag";
		default:
			return "other";
	}
}

static bool crashed(esp_reset_reason_t reason) {
	return reason == ESP_RST_PANIC || reason == ESP_RST_CPU_LOCKUP ||
		   reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT ||
		   reason == ESP_RST_WDT || reason == ESP_RST_BROWNOUT;
}

static void say(const char* format, ...)
	__attribute__((format(printf, 1, 2)));

static void say(const char* format, ...) {
	va_list arguments;
	va_start(arguments, format);
	const int more = vsnprintf(reply.text + reply.used,
							   sizeof(reply.text) - reply.used, format,
							   arguments);
	va_end(arguments);
	if (more > 0) {
		const size_t room = sizeof(reply.text) - reply.used - 1;
		reply.used += (size_t)more < room ? (size_t)more : room;
	}
}

static void say_bytes(const char* name, const uint8_t* bytes, size_t size) {
	say(" %s=", name);
	for (size_t i = 0; i < size; i++) {
		say("%02x", bytes[i]);
	}
}

static bool fail(const char* kind, const char* why) {
	say(" err kind=%s why=%s", kind, why);
	return false;
}

static bool finish(esp_err_t result) {
	if (result != ESP_OK) {
		return fail("failed", esp_err_to_name(result));
	}
	say(" ok");
	return true;
}

static bool ready(bool need_power, bool need_bus) {
	if (rig_result != ESP_OK) {
		return fail("board", esp_err_to_name(rig_result));
	}
	if (need_power && !rig_state()->powered) {
		return fail("state", "panel power is off");
	}
	if (need_bus && !rig_state()->bus_open) {
		return fail("state", "dsi bus is closed");
	}
	return true;
}

static bool allowed(Basis basis, const char* why) {
	return basis != BASIS_REFUSED || fail("refused", why);
}

static void do_status(void) {
	const RigState* const s = rig_state();
	const RigFrames frames = rig_frames();
	say(" ok boot=%s rig=%s powered=%d page=%d bus=%d", boot_reason,
		esp_err_to_name(rig_result), s->powered, memory.page, s->bus_open);
	if (s->bus_open) {
		say(" lanes=%u mbps=%u clocklane=%s", s->bus.lanes, s->bus.mbps,
			s->bus.clock_hs ? "hs" : "stops");
	}
	say(" video=%d light=%u frames=%" PRIu32 " underruns=%" PRIu32, s->video_on,
		s->light, frames.frames, frames.underruns);
	if (rig_result == ESP_OK) {
		say(" ack45=%d ack41=%d ack4f=%d", rig_probe(RIG_MCU),
			rig_probe(RIG_TOUCH), rig_probe(RIG_SLAVE));
	}
}

static void do_power(const Request* request) {
	if (!ready(false, false)) {
		return;
	}
	const bool on = request->value[KEY_STATE] != 0;
	if (on && rig_state()->powered) {
		(void)fail("state", "panel power is already on");
		return;
	}
	memory_forget(&memory);
	if (on) {
		(void)finish(rig_power_on());
		return;
	}
	rig_off();
	(void)finish(ESP_OK);
}

static void do_bus_open(const Request* request) {
	if (!ready(false, false)) {
		return;
	}
	if (rig_state()->bus_open) {
		(void)fail("state", "dsi bus is already open");
		return;
	}
	(void)finish(rig_bus_open(request_bus(request)));
}

static void do_setup(const Request* request) {
	static const uint8_t page0[] = {0x5a, 0xa5, 0x00};
	static const uint8_t formats[] = {0x00, 0x55, 0x66, 0x77};
	if (!ready(true, true)) {
		return;
	}
	const int64_t colmod = request->value[KEY_COLMOD];
	link_speed(false);
	memory_forget(&memory);
	if (finish(rig_setup((ResetTiming)request->value[KEY_RESET],
						 colmod == 0 ? NULL : &formats[colmod]))) {
		memory_written(&memory, 0xff, page0, sizeof(page0));
	}
}

static void do_dsi_write(const Request* request) {
	char why[WHY] = "";
	if (!ready(true, true)) {
		return;
	}
	const uint8_t reg = (uint8_t)request->value[KEY_CMD];
	const Basis basis =
		guard_dsi(&memory, rig_table(), reg, request->bytes, request->size,
				  request->source[0] != '\0', why, sizeof(why));
	if (!allowed(basis, why)) {
		return;
	}
	link_speed(request->value[KEY_SPEED] != 0);
	const esp_err_t sent =
		rig_send(reg, request->size > 0 ? request->bytes : NULL, request->size);
	const bool settled = link_settle();
	link_speed(false);
	if (finish(sent)) {
		memory_written(&memory, reg, request->bytes, request->size);
		say(" basis=%s page=%d settled=%d", basis_name(basis), memory.page,
			settled);
	}
}

static void do_phy_time(const Request* request) {
	if (!ready(false, true)) {
		return;
	}
	uint8_t out = 0;
	if (request->size > 1 ||
		!link_phy_time((uint8_t)request->value[KEY_REG],
					   request->size == 1 ? request->bytes : NULL, &out)) {
		(void)fail("refused", 
					   "phytime takes 60..65, 70..74, 35 and 55 with 0 or 1, reads 44");
		return;
	}
	say(" ok out=%02x", out);
}

static void do_host_register(const Request* request) {
	uint32_t wanted = 0;
	uint32_t out = 0;
	if (!ready(false, true)) {
		return;
	}
	for (size_t i = 0; i < request->size; i++) {
		wanted = wanted << 8 | request->bytes[i];
	}
	if ((request->size != 0 && request->size != sizeof(wanted)) ||
		!link_host_register((uint8_t)request->value[KEY_REG],
							request->size == 0 ? NULL : &wanted, &out)) {
		(void)fail("refused", "register or bits not on the list, or not 4 bytes");
		return;
	}
	say(" ok out=%08" PRIx32, out);
}

static bool say_hdmi_chip(const char* name) {
	static const uint8_t main_registers[] = {
		0x03, 0x08, 0x31, 0x32, 0x33, 0x3e, 0x3f, 0x41,
		0x9a, 0x9b, 0x9c, 0x9d, 0x9e, 0x9f, 0xc1};
	static const uint8_t input_registers[] = {0x10, 0x11, 0x13};
	uint8_t value = 0;
	say(" %s=", name);
	for (size_t i = 0; i < sizeof(main_registers); i++) {
		if (rig_hdmi_read(RIG_HDMI, main_registers[i], &value) != ESP_OK) {
			return false;
		}
		say("%02x:%02x,", main_registers[i], value);
	}
	for (size_t i = 0; i < sizeof(input_registers); i++) {
		if (rig_hdmi_read(RIG_HDMI_INPUT, input_registers[i], &value) !=
			ESP_OK) {
			return false;
		}
		say("i%02x:%02x%s", input_registers[i], value,
			i + 1 < sizeof(input_registers) ? "," : "");
	}
	return true;
}

static void do_hdmi_chip(const Request* request) {
	const int64_t reg = request->value[KEY_REG];
	const bool writes = reg >= 0;
	uint8_t now = 0;
	if (!ready(false, false)) {
		return;
	}
	if (request->size != (writes ? 1 : 0)) {
		(void)fail("refused", "hdmichip takes nothing, or reg and one byte");
		return;
	}
	if (writes && rig_hdmi_read(RIG_HDMI, (uint8_t)reg, &now) != ESP_OK) {
		(void)fail("silent", "no answer at 0x48");
		return;
	}
	if (writes && !guard_hdmi_chip((uint8_t)reg, now, request->bytes[0])) {
		(void)fail("refused", "only 08 as 00 or ff, 41 bit 0, 03 bit 7");
		return;
	}
	say(" ok");
	bool done = say_hdmi_chip("before");
	if (done && writes) {
		const esp_err_t wrote = rig_hdmi_write((uint8_t)reg, request->bytes[0]);
		done = say_hdmi_chip("after") && wrote == ESP_OK;
	}
	say(" complete=%d", done);
}

static void do_dsi_read(const Request* request) {
	uint8_t bytes[READ_MAX];
	if (!ready(true, true)) {
		return;
	}
	const uint8_t reg = (uint8_t)request->value[KEY_CMD];
	const size_t size = (size_t)request->value[KEY_LEN];
	link_speed(request->value[KEY_SPEED] != 0);
	const bool answered = link_read(reg, bytes, size);
	link_speed(false);
	if (!answered) {
		(void)fail("silent", "no reply on dsi");
		return;
	}
	memory_read(&memory, reg, bytes[0]);
	say(" ok page=%d", memory.page);
	say_bytes("data", bytes, size);
}

static void do_i2c_write(const Request* request) {
	char why[WHY] = "";
	if (!ready(false, false)) {
		return;
	}
	const uint8_t address = (uint8_t)request->value[KEY_ADDR];
	const Basis basis = guard_i2c(address, request->bytes, request->size,
								  request->source[0] != '\0', why, sizeof(why));
	if (allowed(basis, why) &&
		finish(rig_i2c_write(address, request->bytes, request->size))) {
		say(" basis=%s", basis_name(basis));
	}
}

static void do_i2c_burst(const Request* request) {
	char why[WHY] = "";
	uint32_t sent = 0;
	if (!ready(false, false)) {
		return;
	}
	if (request->value[KEY_ADDR] != RIG_TOUCH) {
		(void)fail("refused", "only 0x41 takes bursts");
		return;
	}
	const Basis basis = guard_i2c(RIG_TOUCH, request->bytes, request->size,
								  request->source[0] != '\0', why, sizeof(why));
	if (allowed(basis, why)) {
		const esp_err_t result =
			rig_touch_burst(request->bytes, request->size,
							(unsigned int)request->value[KEY_REPEATS], &sent);
		if (finish(result)) {
			say(" basis=%s sent=%lu", basis_name(basis), (unsigned long)sent);
		} else {
			say(" sent=%lu", (unsigned long)sent);
		}
	}
}

static void do_i2c_read(const Request* request) {
	uint8_t bytes[READ_MAX];
	if (!ready(false, false)) {
		return;
	}
	const uint8_t address = (uint8_t)request->value[KEY_ADDR];
	const int64_t reg = request->value[KEY_REG];
	const size_t size = (size_t)request->value[KEY_LEN];
	if (address != RIG_MCU && address != RIG_TOUCH && address != RIG_SLAVE) {
		(void)fail("refused", "only 0x45, 0x41 and 0x4f are read");
		return;
	}
	if ((address == RIG_MCU) != (reg >= 1 && reg <= 3)) {
		(void)fail("refused", "0x45 takes reg=1..3, 0x41 and 0x4f take none");
		return;
	}
	esp_err_t done = ESP_OK;
	if (address == RIG_MCU) {
		const uint8_t pointer = (uint8_t)reg;
		done = rig_i2c_write(address, &pointer, 1);
		rig_sleep_ms(MCU_GAP_MS);
	}
	if (done == ESP_OK) {
		done = rig_i2c_read(address, bytes, size);
	}
	if (finish(done)) {
		say_bytes("data", bytes, size);
	}
}

static void do_video(const Request* request) {
	char why[WHY] = "";
	if (!ready(true, true)) {
		return;
	}
	const VideoSpec video = request_video(request);
	const RigState* const s = rig_state();
	if (s->video_on) {
		(void)fail("state", "video is already on");
		return;
	}
	if (s->bus.mbps != (unsigned int)request->value[KEY_MBPS]) {
		(void)fail("state", "the open bus has another lane rate");
		return;
	}
	if (!spec_allowed(&video, &s->bus, why, sizeof(why))) {
		(void)fail("refused", why);
		return;
	}
	if (finish(rig_video_start(video))) {
		const uint32_t hz = spec_millihertz(&video);
		say(" hz=%" PRIu32 ".%03" PRIu32 " need=%" PRIu32
			" hfp=%u hsync=%u hbp=%u vfp=%u vsync=%u vbp=%u mode=%s format=%s "
			"pattern=%s ack=%s",
			hz / 1000U, hz % 1000U, spec_need_mbps(&video, s->bus.lanes),
			video.hfp, video.hsync, video.hbp, video.vfp, video.vsync, video.vbp,
			request_choice(KEY_MODE, video.mode),
			request_choice(KEY_FORMAT, video.format),
			request_choice(KEY_PATTERN, video.pattern),
			request_choice(KEY_ACK, video.frame_ack));
	}
}

static void do_touch(const Request* request) {
	uint8_t bytes[TOUCH_PACKET_BYTES];
	uint8_t kept[TOUCH_PACKET_BYTES] = {0};
	unsigned int read = 0;
	unsigned int valid = 0;
	unsigned int bad = 0;
	unsigned int touched = 0;
	TouchReport finger = {0};
	if (!ready(true, false)) {
		return;
	}
	for (int64_t i = 0; i < request->value[KEY_REPEATS]; i++) {
		if (rig_touch_packet(bytes)) {
			const TouchReport report = touch_parse(bytes);
			if (read++ == 0 || (report.kind == TOUCH_VALID && valid == 0)) {
				memcpy(kept, bytes, sizeof(kept));
			}
			valid += report.kind == TOUCH_VALID;
			bad += report.kind == TOUCH_BAD_SUM;
			if (report.fingers > 0 && touched++ == 0) {
				finger = report;
			}
		}
		rig_sleep_ms(TOUCH_POLL_MS);
	}
	say(" ok read=%u valid=%u badsum=%u finger=%u x=%u y=%u", read, valid, bad,
		touched, finger.x, finger.y);
	say_bytes("raw", kept, sizeof(kept));
}

static void do_touch_info(void) {
	uint8_t version[RIG_TOUCH_VERSION] = {0};
	uint8_t info[RIG_TOUCH_INFO] = {0};
	if (ready(true, false) && finish(rig_touch_info(version, info))) {
		say_bytes("protocol", version, sizeof(version));
		say_bytes("info", info, sizeof(info));
	}
}

static void say_errors(void) {
	char names[400];
	LinkSample sample;
	link_sample(&sample);
	link_describe(&sample, names, sizeof(names));
	say(" pll=%" PRIu32 " clockbusy=%u lane0busy=%u lane1busy=%u"
		" host=%08" PRIx32 " link=%08" PRIx32 " names=%s",
		sample.status & 1U, sample.clock_busy, sample.lane_busy[0],
		sample.lane_busy[1], sample.host_errors, sample.link_errors, names);
}

static void do_errors(void) {
	if (ready(false, true)) {
		say(" ok");
		say_errors();
	}
}

static void say_words(const char* name, bool bridge) {
	uint32_t words[LINK_WORDS];
	const size_t count = link_words(bridge, words, LINK_WORDS);
	say(" %s=", name);
	for (size_t i = 0; i < count; i++) {
		say("%08" PRIx32, words[i]);
	}
}

static void do_regs(void) {
	if (ready(false, true)) {
		say(" ok");
		say_errors();
		say_words("hostregs", false);
		say_words("bridgeregs", true);
	}
}

static void do_run(const Request* request) {
	const unsigned int from = (unsigned int)request->value[KEY_FROM];
	const unsigned int to = (unsigned int)request->value[KEY_TO];
	if (from > to) {
		(void)fail("refused", "from is after to");
		return;
	}
	if (!ready(false, false)) {
		return;
	}
	memory_forget(&memory);
	(void)finish(run_steps(from, to) ? ESP_OK : ESP_FAIL);
}

static void answer(const Request* request) {
	switch (request->verb) {
		case VERB_PING:
			say(" ok uptime_us=%" PRId64, esp_timer_get_time());
			break;
		case VERB_STATUS:
			do_status();
			break;
		case VERB_POWER:
			do_power(request);
			break;
		case VERB_TOUCHRESET:
			if (ready(true, false)) {
				(void)finish(rig_touch_reset());
			}
			break;
		case VERB_BUSOPEN:
			do_bus_open(request);
			break;
		case VERB_BUSCLOSE:
			rig_bus_close();
			(void)finish(ESP_OK);
			break;
		case VERB_SETUP:
			do_setup(request);
			break;
		case VERB_DSIW:
			do_dsi_write(request);
			break;
		case VERB_DSIR:
			do_dsi_read(request);
			break;
		case VERB_I2CW:
			do_i2c_write(request);
			break;
		case VERB_I2CR:
			do_i2c_read(request);
			break;
		case VERB_I2CBURST:
			do_i2c_burst(request);
			break;
		case VERB_PHYTIME:
			do_phy_time(request);
			break;
		case VERB_HOSTREG:
			do_host_register(request);
			break;
		case VERB_HDMICHIP:
			do_hdmi_chip(request);
			break;
		case VERB_VIDEO:
			do_video(request);
			break;
		case VERB_VIDEOSTOP:
			rig_video_stop();
			(void)finish(ESP_OK);
			break;
		case VERB_LIGHT:
			if (ready(false, false)) {
				(void)finish(rig_light((uint8_t)request->value[KEY_LEVEL]));
			}
			break;
		case VERB_TOUCH:
			do_touch(request);
			break;
		case VERB_TOUCHINFO:
			do_touch_info();
			break;
		case VERB_REGS:
			do_regs();
			break;
		case VERB_ERRORS:
			do_errors();
			break;
		case VERB_RUN:
			do_run(request);
			break;
		case VERBS:
			break;
	}
}

static void send_reply(void) {
	say("\n");
	(void)fflush(stdout);
	(void)usb_serial_jtag_write_bytes(reply.text, reply.used, SEND_TICKS);
}

static void handle(const char* line) {
	static Request request;
	char why[WHY] = "";
	const bool parsed = request_parse(line, &request, why, sizeof(why));
	reply.used = 0;
	say("#R %" PRIu32, request.id);
	if (parsed) {
		answer(&request);
	} else {
		(void)fail("syntax", why);
	}
	send_reply();
}

static void read_lines(void) {
	static char line[REQUEST_LINE];
	size_t used = 0;
	while (true) {
		char c = 0;
		if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) {
			continue;
		}
		if (c != '\n' && c != '\r') {
			if (used < sizeof(line)) {
				line[used++] = c;
			}
			continue;
		}
		if (used == sizeof(line)) {
			reply.used = 0;
			say("#R 0 err kind=syntax why=line too long");
			send_reply();
		} else if (used > 0) {
			line[used] = '\0';
			handle(line);
		}
		used = 0;
	}
}

void app_main(void) {
	usb_serial_jtag_driver_config_t serial = {.tx_buffer_size = 8192,
											  .rx_buffer_size = 1024};
	const esp_reset_reason_t reason = esp_reset_reason();
	ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&serial));
	usb_serial_jtag_vfs_use_driver();
	esp_log_level_set("dsi_hal", ESP_LOG_DEBUG);
	boot_reason = reset_name(reason);
	run_prepare(crashed(reason));
	memory_forget(&memory);
	rig_result = rig_start();
	ESP_LOGI(tag, "BENCH waits for commands, reset=%s rig=%s", boot_reason,
			 esp_err_to_name(rig_result));
	read_lines();
}
