#include <stdio.h>
#include <string.h>

#include "input_usb.h"
#include "lighting.h"
#include "mood.h"

enum { WIDTH = 640, HEIGHT = 400 };

static int failures;
static uint16_t pixels[WIDTH * HEIGHT];

static void expect(int condition, const char* what) {
	printf("%s %s\n", condition ? "ok  " : "FAIL", what);
	failures += !condition;
}

static void paint(int from_row, int to_row, uint32_t colour) {
	for (int index = from_row * WIDTH; index < to_row * WIDTH; index++) {
		pixels[index] = framebuffer_rgb565(colour);
	}
}

static int mood_is(uint8_t red, uint8_t green, uint8_t blue) {
	const FramebufferView view = {
		.pixels = pixels, .width = WIDTH, .height = HEIGHT, .stride = WIDTH};
	PictureMood mood;
	picture_mood(&view, &mood);
	return mood.ring[0] == red && mood.ring[1] == green && mood.ring[2] == blue;
}

static void moods(void) {
	paint(0, HEIGHT, 0x0000A8);
	expect(mood_is(0x00, 0x00, 0xAD), "a blue screen gives its blue");
	paint(0, HEIGHT, 0x000000);
	paint(100, 200, 0xA800A8);
	expect(mood_is(0xAD, 0x00, 0xAD),
		   "a quarter of magenta on black gives magenta, not a dark mean");
	paint(200, 250, 0x00A800);
	expect(mood_is(0xAD, 0x00, 0xAD),
		   "the hue that covers more of the picture wins");
	paint(0, HEIGHT, 0xA8A8A8);
	expect(mood_is(0xAD, 0xAA, 0xAD), "grey follows RGB565 precision");
	paint(0, HEIGHT, 0x000000);
	paint(0, 16, 0xA8A8A8);
	expect(mood_is(0x07, 0x07, 0x07),
		   "a line of grey text on black stays nearly dark");
	paint(0, HEIGHT, 0x0000FF);
	for (int y = 0; y < 2 * HEIGHT / 3; y++) {
		for (int x = WIDTH / 3; x < 2 * WIDTH / 3; x++) {
			pixels[y * WIDTH + x] =
				framebuffer_rgb565(y < HEIGHT / 3 ? 0x00FF00 : 0xFF0000);
		}
	}
	const FramebufferView view = {
		.pixels = pixels, .width = WIDTH, .height = HEIGHT, .stride = WIDTH};
	PictureMood mood;
	picture_mood(&view, &mood);
	const PictureMood expected = {
		.ring = {0, 0, 255}, .wheel = {0, 255, 0}, .logo = {255, 0, 0}};
	expect(memcmp(&mood, &expected, sizeof(mood)) == 0,
		   "wheel follows top centre, logo follows centre, ring follows the "
		   "whole picture");
	const FramebufferView blank = {0};
	picture_mood(&blank, &mood);
	expect(memcmp(&mood, &(PictureMood){0}, sizeof(mood)) == 0,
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

static const InputUsbDriver* driver;
static InputUsbDevice target;
static unsigned writes;
static unsigned reads;
static uint8_t command;
static uint8_t colour;
static bool accepted;

bool input_usb_driver(const InputUsbDriver* registered) {
	driver = registered;
	return true;
}

bool input_usb_feature_write(InputUsbDevice device, const uint8_t* report,
							 size_t size) {
	target = device;
	command = report[7];
	writes++;
	return size == RAZER_REPORT_SIZE;
}

bool input_usb_feature_read(InputUsbDevice device, size_t size) {
	target = device;
	reads++;
	return size == RAZER_REPORT_SIZE;
}

void razer_render_frame(RazerColour leds[RAZER_LEDS]) {
	memset(leds, colour, sizeof(RazerColour) * RAZER_LEDS);
}

void razer_initial_response(const uint8_t* reply, size_t size) {
	accepted = razer_response_accepted(reply, size);
}

static void usb_lights(void) {
	razer_usb_start();
	driver->attach((InputUsbDevice){1, 3});
	driver->poll(0);
	expect(writes == 1 && command == 3, "the connected mouse gets its frame");
	driver->poll(600000);
	driver->transferred(NULL, RAZER_REPORT_SIZE, 600001);
	expect(writes == 1, "an outstanding or late frame is never enabled");
	driver->poll(650001);
	expect(writes == 2 && command == 3, "the timed out frame is retried");
	driver->transferred(NULL, RAZER_REPORT_SIZE, 650002);
	expect(writes == 3 && command == 2, "the completed frame is enabled");
	driver->transferred(NULL, RAZER_REPORT_SIZE, 650003);
	driver->poll(670002);
	expect(reads == 0, "the mouse has 20 ms to prepare its reply");
	driver->poll(670003);
	expect(reads == 1, "the first enabled frame requests its status");
	uint8_t reply[RAZER_REPORT_SIZE] = {2};
	driver->transferred(reply, sizeof(reply), 670004);
	driver->poll(720004);
	expect(accepted && writes == 3, "an unchanged frame stays on the mouse");
	colour = 1;
	driver->poll(770004);
	expect(writes == 4 && command == 3, "a changed colour sends a new frame");
	driver->transferred(NULL, 0, 770005);
	driver->detach();
	driver->poll(820005);
	expect(writes == 4, "a disconnect cancels a failed frame's retry");
	colour = 0;
	driver->attach((InputUsbDevice){2, 1});
	driver->poll(820006);
	expect(
		writes == 5 && command == 3 && target.address == 2 && target.index == 1,
		"the new interface gets a fresh frame after reconnecting");
}

int main(void) {
	moods();
	reports();
	usb_lights();
	if (failures) {
		printf("lights-test FAILED: %d\n", failures);
		return 1;
	}
	printf("lights-test passed\n");
	return 0;
}
