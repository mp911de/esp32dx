#include <stdio.h>
#include <string.h>

#include "mood.h"
#include "razer-report.h"

enum { WIDTH = 640, HEIGHT = 400 };

static int failures;
static uint32_t pixels[WIDTH * HEIGHT];

static void expect(int condition, const char* what) {
	printf("%s %s\n", condition ? "ok  " : "FAIL", what);
	failures += !condition;
}

static void paint(int from_row, int to_row, uint32_t colour) {
	for (int index = from_row * WIDTH; index < to_row * WIDTH; index++) {
		pixels[index] = colour;
	}
}

static int mood_is(uint8_t red, uint8_t green, uint8_t blue) {
	const FramebufferView view = {
		.pixels = pixels, .width = WIDTH, .height = HEIGHT, .stride = WIDTH};
	uint8_t rgb[PICTURE_MOOD_CHANNELS];
	picture_mood(&view, rgb);
	return rgb[0] == red && rgb[1] == green && rgb[2] == blue;
}

static void moods(void) {
	paint(0, HEIGHT, 0x0000A8);
	expect(mood_is(0x00, 0x00, 0xA8), "a blue screen gives its blue");
	paint(0, HEIGHT, 0x000000);
	paint(100, 200, 0xA800A8);
	expect(mood_is(0xA8, 0x00, 0xA8),
		   "a quarter of magenta on black gives magenta, not a dark mean");
	paint(200, 250, 0x00A800);
	expect(mood_is(0xA8, 0x00, 0xA8),
		   "the hue that covers more of the picture wins");
	paint(0, HEIGHT, 0xA8A8A8);
	expect(mood_is(0xA8, 0xA8, 0xA8), "a grey screen stays grey");
	paint(0, HEIGHT, 0x000000);
	paint(0, 16, 0xA8A8A8);
	expect(mood_is(0x07, 0x07, 0x07),
		   "a line of grey text on black stays nearly dark");
	const FramebufferView blank = {0};
	uint8_t rgb[PICTURE_MOOD_CHANNELS] = {1, 2, 3};
	picture_mood(&blank, rgb);
	expect(rgb[0] == 0 && rgb[1] == 0 && rgb[2] == 0,
		   "a blank picture gives black");
}

static void reports(void) {
	uint8_t report[RAZER_REPORT_SIZE];
	uint8_t effect[RAZER_REPORT_SIZE] = {0};
	effect[1] = 0x1F;
	effect[5] = 0x0C;
	effect[6] = 0x0F;
	effect[7] = 0x02;
	effect[10] = 0x08;
	effect[88] = 0x09;
	razer_enable_custom_frame_report(report);
	expect(memcmp(report, effect, sizeof(report)) == 0,
		   "the custom frame effect is class 0F command 02 effect 08, "
		   "checksum 09");
	RazerColour leds[RAZER_LEDS] = {0};
	leds[0] = (RazerColour){0x11, 0x22, 0x33};
	leds[RAZER_LEDS - 1] = (RazerColour){0x44, 0x55, 0x66};
	uint8_t frame[RAZER_REPORT_SIZE] = {0};
	frame[1] = 0x1F;
	frame[5] = 0x47;
	frame[6] = 0x0F;
	frame[7] = 0x03;
	frame[12] = 0x0A;
	frame[13] = 0x11;
	frame[14] = 0x22;
	frame[15] = 0x33;
	frame[43] = 0x44;
	frame[44] = 0x55;
	frame[45] = 0x66;
	frame[88] =
		0x47 ^ 0x0F ^ 0x03 ^ 0x0A ^ 0x11 ^ 0x22 ^ 0x33 ^ 0x44 ^ 0x55 ^ 0x66;
	razer_set_custom_frame_report(report, leds);
	expect(memcmp(report, frame, sizeof(report)) == 0,
		   "a frame carries 11 colours from byte 13, columns 0 to 10, in "
		   "class 0F command 03");
	uint8_t reply[RAZER_REPORT_SIZE] = {0x02};
	expect(razer_response_accepted(reply, sizeof(reply)),
		   "status 02 is accepted");
	reply[0] = 0x01;
	expect(razer_response_accepted(reply, sizeof(reply)),
		   "status 01 is accepted: the Basilisk V3 answers a frame with it "
		   "and shows the frame");
	reply[0] = 0x05;
	expect(!razer_response_accepted(reply, sizeof(reply)) &&
			   !razer_response_accepted(reply, 0),
		   "status 05 and a missing reply are not accepted");
}

int main(void) {
	moods();
	reports();
	if (failures) {
		printf("lights-test FAILED: %d\n", failures);
		return 1;
	}
	printf("lights-test passed\n");
	return 0;
}
