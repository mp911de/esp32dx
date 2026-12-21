#include <stdio.h>
#include <string.h>

#include "guard.h"
#include "label.h"
#include "request.h"

static const uint8_t ten_inch[] = {
#include "ili79600a-10inch.inc"
};

static const SetupTable table = {.bytes = ten_inch, .size = sizeof(ten_inch)};
static unsigned int failures;

static void report(bool passed, const char* name, const char* got) {
	failures += !passed;
	printf("%s %s\n     %s\n", passed ? "ok  " : "FAIL", name, got);
}

static void parses(const char* line, bool expected) {
	Request request;
	char why[160] = "accepted";
	const bool parsed = request_parse(line, &request, why, sizeof(why));
	report(parsed == expected, line, why);
}

static void video(const char* line, const BusSpec bus, bool expected) {
	Request request;
	char why[160] = "accepted";
	const bool parsed = request_parse(line, &request, why, sizeof(why));
	const VideoSpec spec = request_video(&request);
	const bool allowed = parsed && spec_allowed(&spec, &bus, why, sizeof(why));
	report(allowed == expected, line, why);
}

static void i2c(const char* line, const char* expected) {
	Request request;
	char why[160] = "does not parse";
	const char* got = why;
	if (request_parse(line, &request, why, sizeof(why))) {
		got = basis_name(guard_i2c((uint8_t)request.value[KEY_ADDR],
								   request.bytes, request.size,
								   request.source[0] != '\0', why, sizeof(why)));
	}
	report(strcmp(got, expected) == 0, line, got);
}

static void dsi(PanelMemory* memory, const char* line, const char* expected) {
	Request request;
	char why[160] = "does not parse";
	const char* got = why;
	if (request_parse(line, &request, why, sizeof(why))) {
		const uint8_t reg = (uint8_t)request.value[KEY_CMD];
		const Basis basis =
			guard_dsi(memory, table, reg, request.bytes, request.size,
					  request.source[0] != '\0', why, sizeof(why));
		got = basis_name(basis);
		if (basis != BASIS_REFUSED) {
			memory_written(memory, reg, request.bytes, request.size);
		}
	}
	report(strcmp(got, expected) == 0, line, got);
}

static void check_parser(void) {
	parses("1 ping", true);
	parses("ping", false);
	parses("0 ping", false);
	parses("1 pong", false);
	parses("1 ping now=1", false);
	parses("1 light", false);
	parses("1 light level=0", true);
	parses("1 light level=31", true);
	parses("1 light level=32", false);
	parses("1 light level=-1", false);
	parses("1 light level=5 level=6", false);
	parses("1 busopen lanes=2 mbps=1500 clocklane=hs", true);
	parses("1 busopen lanes=1 mbps=80 clocklane=stops", true);
	parses("1 busopen lanes=2 mbps=1501 clocklane=hs", false);
	parses("1 busopen lanes=2 mbps=79 clocklane=hs", false);
	parses("1 busopen lanes=3 mbps=1000 clocklane=hs", false);
	parses("1 busopen lanes=4 mbps=1000 clocklane=hs", false);
	parses("1 dsiw speed=lp cmd=29", true);
	parses("1 dsiw speed=lp cmd=129", false);
	parses("1 dsiw speed=lp cmd=ff data=5aa5", true);
	parses("1 dsiw speed=lp cmd=ff data=5aa", false);
	parses("1 dsiw speed=lp cmd=ff data=xy", false);
	parses("1 dsiw speed=lp cmd=29 src=", false);
	parses("1 dsir speed=hs cmd=0a len=98", false);
	parses("1 phytime reg=72 data=5a", true);
	parses("1 phytime data=5a", false);
	parses("1 hostreg reg=9c data=0018003f", true);
	parses("1 hostreg data=0018003f", false);
	parses("1 hdmichip", true);
	parses("1 hdmichip reg=41 data=3d", true);
	parses("1 hdmichip state=off", false);
}

static void check_link_registers(void) {
	const uint8_t zero = 0;
	const uint8_t one = 1;
	const uint8_t two = 2;
	bool closed = true;
	report(guard_host(0x9c, 0x00320068, 0x0018003f) &&
			   guard_host(0x98, 0x002e0080, 0x0024004f) &&
			   !guard_host(0x9c, 0, 0x04000000),
		   "switch times", "hostreg 98 and 9c");
	report(guard_host(0x08, 0x0603, 0x0604) && !guard_host(0x08, 0x0603, 0x0601),
		   "escape divider stays 2 or more", "hostreg 08");
	report(guard_host(0xa0, 0xf, 0xc) && guard_host(0xa4, 0x3f01, 0x2001) &&
			   !guard_host(0xa4, 0x3f01, 0x3f00),
		   "transmitter reset, stop wait, fixed lane count", "hostreg a0, a4");
	report(guard_phy(0x72, &two) && guard_phy(0x55, &one) &&
			   guard_phy(0x35, &zero) && guard_phy(0x44, NULL) &&
			   !guard_phy(0x35, &two) && !guard_phy(0x44, &zero),
		   "transmitter timing and polarity", "phytime");
	for (unsigned int reg = 0x10; reg <= 0x22; reg++) {
		closed = closed && !guard_phy((uint8_t)reg, NULL) &&
				 !guard_phy((uint8_t)reg, &zero);
	}
	report(closed && !guard_host(0xb4, 0, 0) && !guard_host(0xb8, 0, 0),
		   "bias and termination closed", "phytime, hostreg");
	report(guard_hdmi_chip(0x41, 0x3c, 0x3d) &&
			   guard_hdmi_chip(0x41, 0xbd, 0xbc) &&
			   guard_hdmi_chip(0x03, 0xff, 0x7f) &&
			   !guard_hdmi_chip(0x41, 0x3c, 0xbd) &&
			   !guard_hdmi_chip(0x03, 0xff, 0xfe) &&
			   !guard_hdmi_chip(0x3f, 0xd4, 0xd5),
		   "HDMI receiver bits only", "hdmichip");
	report(guard_hdmi_chip(0x08, 0x00, 0xff) &&
			   guard_hdmi_chip(0x08, 0xff, 0x00),
		   "HDMI chip clocks on and off", "hdmichip");
	report(!guard_hdmi_chip(0x08, 0x00, 0x01) &&
			   !guard_hdmi_chip(0x08, 0xff, 0x7f) &&
			   !guard_hdmi_chip(0x41, 0x00, 0x3d) &&
			   !guard_hdmi_chip(0x10, 0x00, 0x01) &&
			   !guard_hdmi_chip(0x10, 0x01, 0x00) &&
			   !guard_hdmi_chip(0x32, 0x00, 0xa0) &&
			   !guard_hdmi_chip(0x09, 0x00, 0xff),
		   "other HDMI chip writes closed", "hdmichip");
}

static void check_video(void) {
	const BusSpec two = {.lanes = 2, .mbps = 1280, .clock_hs = true};
	const BusSpec fast = {.lanes = 2, .mbps = 1440, .clock_hs = true};
	const BusSpec wrong = {.lanes = 3, .mbps = 1280, .clock_hs = true};
	const BusSpec over = {.lanes = 2, .mbps = 1600, .clock_hs = true};
	const BusSpec top = {.lanes = 2, .mbps = 1500, .clock_hs = true};
	video("1 video mbps=1280 clock=160000000 mode=pulses format=565 "
		  "pattern=bars",
		  two, true);
	video("1 video mbps=1440 clock=160000000 mode=pulses format=666 "
		  "pattern=bars",
		  fast, true);
	video("1 video mbps=1440 clock=120000000 mode=pulses format=888 "
		  "pattern=frame",
		  fast, true);
	video("1 video mbps=1440 clock=160000000 mode=pulses format=666 "
		  "pattern=frame",
		  fast, true);
	video("1 video mbps=1440 clock=160000000 mode=pulses format=666 "
		  "pattern=ramp",
		  fast, true);
	const VideoSpec shown = {.clock_hz = 160000000,
							 .width = 1200,
							 .height = 1920,
							 .hfp = 28,
							 .hsync = 10,
							 .hbp = 30,
							 .vfp = 151,
							 .vsync = 4,
							 .vbp = 28,
							 .mode = MODE_PULSES,
							 .format = FORMAT_565};
	LabelText label;
	label_text(label, &shown, 1280);
	report(strcmp(label[0], "60.0 HZ  16 BIT") == 0 &&
			   strcmp(label[1], "PIXEL CLOCK 160 MHZ") == 0 &&
			   strcmp(label[2], "LINK 1280 MBPS") == 0 &&
			   strcmp(label[3], "PULSES PAUSE 151") == 0,
		   "label names the mode", "label_text");
	for (unsigned int y = 0; y < LABEL_LINES * LABEL_CELL_Y; y++) {
		for (unsigned int x = 0; x < LABEL_COLUMNS * LABEL_CELL_X; x++) {
			putchar(label_ink(label, x, y) ? '#' : ' ');
		}
		putchar('\n');
	}
	uint8_t packed[9];
	memset(packed, 0xff, sizeof(packed));
	const uint32_t colors[] = {0xff0000, 0x00ff00, 0x0000ff, 0x000000};
	for (unsigned int i = 0; i < 4; i++) {
		spec_pack(FORMAT_666, packed, i, colors[i]);
	}
	uint64_t low = 0;
	for (unsigned int i = 0; i < 8; i++) {
		low |= (uint64_t)packed[i] << 8 * i;
	}
	report((low & 0x3ffff) == 0x3f000 && (low >> 18 & 0x3ffff) == 0x00fc0 &&
			   (low >> 36 & 0x3ffff) == 0x0003f && low >> 54 == 0 &&
			   packed[8] == 0,
		   "18 bit pixels sit back to back", "spec_pack");
	video("1 video mbps=1440 clock=160000000 mode=pulses format=888 "
		  "pattern=bars",
		  fast, false);
	video("1 video mbps=1440 clock=160000000 mode=pulses format=565 "
		  "pattern=bars",
		  fast, false);
	video("1 video mbps=1440 clock=160000000 mode=burst format=565 "
		  "pattern=bars",
		  fast, true);
	video("1 video mbps=1280 clock=150000000 mode=burst format=565 "
		  "pattern=bars",
		  two, false);
	video("1 video mbps=1280 clock=240000001 mode=burst format=565 "
		  "pattern=bars",
		  two, false);
	video("1 video mbps=1500 clock=240000000 hfp=586 vfp=238 mode=burst "
		  "format=565 pattern=bars",
		  top, true);
	video("1 video mbps=1500 clock=240000000 mode=burst format=565 "
		  "pattern=bars",
		  top, false);
	video("1 video mbps=1500 clock=240000000 hfp=586 vfp=238 mode=pulses "
		  "format=565 pattern=bars",
		  top, false);
	video("1 video mbps=1280 clock=80000000 mode=burst format=565 pattern=bars",
		  wrong, false);
	video("1 video mbps=1500 clock=80000000 mode=burst format=565 pattern=bars",
		  over, false);
}

static void check_i2c(void) {
	i2c("1 i2cw addr=45 data=0203", "power");
	i2c("1 i2cw addr=45 data=0202", "refused");
	i2c("1 i2cw addr=45 data=039f", "light");
	i2c("1 i2cw addr=45 data=03a0", "refused");
	i2c("1 i2cw addr=45 data=031f", "refused");
	i2c("1 i2cw addr=45 data=0100 src=any", "refused");
	i2c("1 i2cw addr=41 data=f622", "touch");
	i2c("1 i2cw addr=4f data=259c0004", "touch");
	i2c("1 i2cw addr=41 data=f623", "refused");
	i2c("1 i2cw addr=41 data=f623 src=touch driver line 40", "source");
	i2c("1 i2cw addr=18 data=0000 src=any", "refused");
	i2c("1 i2cw addr=41 data=325aa5 src=any", "refused");
	i2c("1 i2cw addr=41 data=d101b703 src=any", "refused");
	i2c("1 i2cw addr=41 data=2504100466aa55 src=any", "refused");
	i2c("1 i2cw addr=41 data=2508100406 src=any", "refused");
	i2c("1 i2cw addr=4f data=2508100406 src=any", "refused");
	i2c("1 i2cw addr=41 data=25fe0f04000000 src=any", "refused");
	i2c("1 i2cw addr=41 data=25081004 src=any", "source");
	i2c("1 i2cw addr=41 data=d201b7 src=any", "source");
}

static void check_dsi(void) {
	static PanelMemory memory;
	memory_forget(&memory);
	dsi(&memory, "1 dsiw speed=lp cmd=29", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=29 src=any", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=ff data=5aa500", "page");
	dsi(&memory, "1 dsiw speed=lp cmd=29", "standard");
	dsi(&memory, "1 dsiw speed=hs cmd=23", "standard");
	dsi(&memory, "1 dsiw speed=lp cmd=29 data=00", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=35 data=00", "standard");
	dsi(&memory, "1 dsiw speed=lp cmd=b7 data=03", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=ff data=5aa504", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=ff data=988101", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=ff data=5a", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=ff data=5aa501", "page");
	dsi(&memory, "1 dsiw speed=lp cmd=00 data=42", "table");
	dsi(&memory, "1 dsiw speed=lp cmd=00 data=43", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=29", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=b7 data=03", "refused");
	memory_read(&memory, 0xb7, 0x11);
	dsi(&memory, "1 dsiw speed=lp cmd=b7 data=11", "read-back");
	dsi(&memory, "1 dsiw speed=lp cmd=b7 data=03", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=b7 data=03 src=letter from Ilitek",
		"source");
	memory_read(&memory, 0xe3, 0x00);
	dsi(&memory, "1 dsiw speed=lp cmd=e3 data=00", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=e0 data=00 src=any", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=e3 data=55 src=any", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=e5 data=66 src=any", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=e6 data=00 src=any", "source");
	dsi(&memory, "1 dsiw speed=lp cmd=ff data=5aa524 src=any", "source");
	dsi(&memory, "1 dsiw speed=lp cmd=d7 data=04 src=any", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=ff data=5aa504 src=any", "source");
	dsi(&memory, "1 dsiw speed=lp cmd=6e data=2a src=any", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=6f data=35 src=any", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=8b data=eb src=any", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=d7 data=04 src=any", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=ff data=5aa502", "page");
	dsi(&memory, "1 dsiw speed=lp cmd=00 data=42", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=b7 data=11", "refused");
	dsi(&memory, "1 dsiw speed=lp cmd=ff data=5aa500", "page");
	dsi(&memory, "1 dsiw speed=lp cmd=01", "standard");
	dsi(&memory, "1 dsiw speed=lp cmd=11", "refused");
}

static void check_table(void) {
	PanelMemory memory;
	char why[160] = "every table write passes";
	bool passed = true;
	memory_forget(&memory);
	for (size_t at = 0; at < table.size; at += 1U + table.bytes[at]) {
		const uint8_t* const entry = table.bytes + at + 1;
		const size_t size = table.bytes[at] - 1U;
		passed = passed && guard_dsi(&memory, table, entry[0], entry + 1, size,
									 false, why, sizeof(why)) != BASIS_REFUSED;
		memory_written(&memory, entry[0], entry + 1, size);
	}
	report(passed && memory.page == 0, "Raspberry Pi table", why);
}

static bool line_passes(const char* line, PanelMemory* memory, BusSpec* bus,
						char* why, size_t size) {
	Request request;
	if (!request_parse(line, &request, why, size)) {
		return false;
	}
	if (request.verb == VERB_POWER) {
		memory_forget(memory);
	} else if (request.verb == VERB_SETUP) {
		memory->page = 0;
	} else if (request.verb == VERB_BUSOPEN) {
		*bus = request_bus(&request);
	} else if (request.verb == VERB_VIDEO) {
		const VideoSpec spec = request_video(&request);
		return bus->mbps == (unsigned int)request.value[KEY_MBPS] &&
			   spec_allowed(&spec, bus, why, size);
	} else if (request.verb == VERB_I2CW) {
		return guard_i2c((uint8_t)request.value[KEY_ADDR], request.bytes,
						 request.size, request.source[0] != '\0', why,
						 size) != BASIS_REFUSED;
	} else if (request.verb == VERB_DSIW) {
		const uint8_t reg = (uint8_t)request.value[KEY_CMD];
		if (guard_dsi(memory, table, reg, request.bytes, request.size,
					  request.source[0] != '\0', why, size) == BASIS_REFUSED) {
			return false;
		}
		memory_written(memory, reg, request.bytes, request.size);
	}
	return true;
}

static void check_try(const char* path) {
	static PanelMemory memory;
	BusSpec bus = {0};
	char text[REQUEST_LINE];
	char why[160] = "every line passes";
	bool passed = true;
	FILE* const file = fopen(path, "r");
	memory_forget(&memory);
	while (file != NULL && fgets(text, sizeof(text), file) != NULL) {
		char line[REQUEST_LINE + 8];
		text[strcspn(text, "\n")] = '\0';
		if (text[0] == '#' || strncmp(text, "wait ", 5) == 0 ||
			strncmp(text, "photo ", 6) == 0) {
			continue;
		}
		(void)snprintf(line, sizeof(line), "1 %s", text);
		if (!line_passes(line, &memory, &bus, why, sizeof(why))) {
			passed = false;
			printf("     %s\n", text);
			break;
		}
	}
	if (file != NULL) {
		(void)fclose(file);
	}
	report(passed && file != NULL, path, why);
}

int main(int count, char** paths) {
	check_parser();
	check_link_registers();
	check_video();
	check_i2c();
	check_dsi();
	check_table();
	for (int i = 1; i < count; i++) {
		check_try(paths[i]);
	}
	printf("%u failed\n", failures);
	return failures == 0 ? 0 : 1;
}
