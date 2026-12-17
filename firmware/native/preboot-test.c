#include "preboot.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "problem.h"
#include "splash.h"

enum { TAB = 15, ENTER = 28, UP = 103, DOWN = 108, SPACE = 57 };

static int failures;
static PrebootCells cells;
static char rows[PREBOOT_ROWS][PREBOOT_LINE];

static void expect(int condition, const char* what) {
	printf("%s %s\n", condition ? "ok  " : "FAIL", what);
	failures += !condition;
}

static const char* text(const Preboot* screen) {
	static char all[(PREBOOT_ROWS * PREBOOT_LINE) + 1];
	preboot_cells(screen, cells);
	preboot_text(cells, rows);
	all[0] = '\0';
	for (int row = 0; row < PREBOOT_ROWS; row++) {
		strcat(all, rows[row]);
		strcat(all, "\n");
	}
	return all;
}

static int row_with(const Preboot* screen, const char* wanted) {
	(void)text(screen);
	for (int row = 0; row < PREBOOT_ROWS; row++) {
		if (strstr(rows[row], wanted) != NULL) {
			return row;
		}
	}
	return -1;
}

static int marked(const Preboot* screen, const char* label) {
	const int row = row_with(screen, label);
	if (row < 0) {
		return 0;
	}
	const char* at = strstr(rows[row], label);
	const int column = (int)(at - rows[row]) - 2;
	return column >= 0 && (cells[row][column] & 0xFF) == 0x10;
}

static PrebootSetup setup(int images) {
	PrebootSetup value = {
		.speed = "33mhz", .countdown_s = 5, .no_disk_entry = true};
	for (int index = 0; index < images; index++) {
		(void)snprintf(value.images[index].name, PREBOOT_NAME, "DISK%02d.IMG",
					   index);
		value.images[index].megabytes = 64U + (unsigned)index;
	}
	value.images_count = images;
	value.images_total = images;
	if (images > 1) {
		(void)snprintf(value.active, PREBOOT_NAME, "DISK01.IMG");
	}
	(void)snprintf(value.facts[0][0], PREBOOT_LINE, "http://localhost:8421/");
	(void)snprintf(value.facts[0][1], PREBOOT_LINE,
				   "SD Card (32 GB): 500 MB free");
	(void)snprintf(value.facts[1][0], PREBOOT_LINE, "Firmware 0.1.0");
	(void)snprintf(value.facts[1][1], PREBOOT_LINE, "Guest RAM 16 MB");
	return value;
}

static uint16_t pixels[PREBOOT_WIDTH * PREBOOT_HEIGHT];

static int save(const char* path) {
	static unsigned char rgb[PREBOOT_WIDTH * PREBOOT_HEIGHT * 3];
	for (size_t index = 0; index < PREBOOT_WIDTH * PREBOOT_HEIGHT; index++) {
		rgb[index * 3] = (unsigned char)((pixels[index] >> 8) & 0xF8U);
		rgb[index * 3 + 1] = (unsigned char)((pixels[index] >> 3) & 0xFCU);
		rgb[index * 3 + 2] = (unsigned char)(pixels[index] << 3);
	}
	FILE* file = fopen(path, "wb");
	if (file == NULL) {
		return 1;
	}
	const bool written =
		fprintf(file, "P6\n%d %d\n255\n", PREBOOT_WIDTH, PREBOOT_HEIGHT) > 0 &&
		fwrite(rgb, 1, sizeof(rgb), file) == sizeof(rgb);
	return fclose(file) == 0 && written ? 0 : 1;
}

static int frame(const char* path) {
	Preboot screen;
	PrebootSetup value = setup(3);
	(void)snprintf(value.facts[0][0], PREBOOT_LINE, "http://192.168.1.50/");
	preboot_show(&screen, &value, 0);
	preboot_cells(&screen, cells);
	preboot_draw(cells, pixels, PREBOOT_WIDTH);
	return save(path);
}

static int splash_frame(const char* years, const char* path) {
	splash_draw((unsigned)strtoul(years, NULL, 10), pixels, PREBOOT_WIDTH);
	return save(path);
}

static bool splash_rewinds(void) {
	unsigned last = 0;
	for (uint32_t ms = 0; ms <= 2 * SPLASH_RUN_MS; ms += 20) {
		const unsigned years = splash_years(ms, false);
		if (years < last || years >= SPLASH_YEARS) {
			return false;
		}
		last = years;
	}
	return last == SPLASH_YEARS - 1;
}

int main(int argc, char** argv) {
	if (argc == 2) {
		return frame(argv[1]);
	}
	if (argc == 4 && strcmp(argv[1], "splash") == 0) {
		return splash_frame(argv[2], argv[3]);
	}
	Preboot screen;
	PrebootSetup value = setup(3);
	preboot_show(&screen, &value, 1000);
	const char* shown = text(&screen);
	expect(strstr(shown, "Processor") && strstr(shown, "Clock") &&
			   strstr(shown, "Disk image"),
		   "the three lists have their headings");
	expect(strstr(shown, "Starts in 5 s") != NULL, "the countdown shows 5 s");
	expect(marked(&screen, "386 ") && !marked(&screen, "386 with 387") &&
			   marked(&screen, "33 MHz") && marked(&screen, "DISK01.IMG"),
		   "the stored choice is preselected in every list");
	expect(strstr(shown, "DISK02.IMG") && strstr(shown, "66 MB") &&
			   strstr(shown, "No hard disk"),
		   "the Disk image list shows names, sizes and No hard disk");
	expect(row_with(&screen, "http://localhost:8421/") == 22 &&
			   row_with(&screen, "Guest RAM 16 MB") == 23,
		   "the facts fill the two lines above the bottom frame");
	{
		PrebootSetup longest = setup(1);
		(void)snprintf(longest.facts[0][0], PREBOOT_LINE,
					   "http://255.255.255.255/");
		(void)snprintf(longest.facts[1][0], PREBOOT_LINE,
					   "Firmware 0123456789012345678901234567890");
		Preboot wide;
		preboot_show(&wide, &longest, 0);
		(void)text(&wide);
		const char* card = strstr(rows[22], "SD Card");
		const char* ram = strstr(rows[23], "Guest RAM");
		expect(card != NULL && ram != NULL &&
				   card - rows[22] == ram - rows[23] &&
				   strstr(rows[22], "http://255.255.255.255/") != NULL &&
				   rows[23][ram - rows[23] - 1] == ' ' &&
				   rows[23][ram - rows[23] - 2] == ' ',
			   "SD Card and Guest RAM share one column, also beside the "
			   "longest address and a too long firmware version");
	}
	expect(preboot_tick(&screen, 1999) == PREBOOT_WAIT &&
			   strstr(text(&screen), "Starts in 5 s") != NULL,
		   "the countdown still reads 5 s just before a second passed");
	expect(preboot_tick(&screen, 2000) == PREBOOT_WAIT &&
			   strstr(text(&screen), "Starts in 4 s") != NULL,
		   "the countdown reads 4 s after one second");
	expect(preboot_tick(&screen, 6000) == PREBOOT_START,
		   "the countdown starts the Guest after 5 s");
	expect(!preboot_fpu(&screen) &&
			   strcmp(preboot_speed(&screen), "33mhz") == 0 &&
			   strcmp(preboot_image(&screen)->name, "DISK01.IMG") == 0,
		   "the countdown starts with the stored choice");

	preboot_show(&screen, &value, 0);
	expect(preboot_key(&screen, SPACE) == PREBOOT_WAIT &&
			   strstr(text(&screen), "Enter starts") != NULL &&
			   preboot_tick(&screen, 60000) == PREBOOT_WAIT,
		   "any key stops the countdown for good");
	(void)preboot_key(&screen, DOWN);
	(void)preboot_key(&screen, DOWN);
	expect(preboot_fpu(&screen) && marked(&screen, "386 with 387"),
		   "Down moves the bar and stops at the end of the list");
	(void)preboot_key(&screen, TAB);
	(void)preboot_key(&screen, UP);
	(void)preboot_key(&screen, UP);
	(void)preboot_key(&screen, UP);
	expect(strcmp(preboot_speed(&screen), "16mhz") == 0,
		   "Tab moves the keys to Clock and Up stops at the top");
	(void)preboot_key(&screen, TAB);
	(void)preboot_key(&screen, DOWN);
	(void)preboot_key(&screen, DOWN);
	expect(preboot_image(&screen) == NULL && marked(&screen, "No hard disk"),
		   "the Disk image list offers No hard disk last");
	(void)preboot_key(&screen, TAB);
	(void)preboot_key(&screen, UP);
	expect(!preboot_fpu(&screen), "Tab wraps from Disk image to Processor");
	expect(preboot_key(&screen, ENTER) == PREBOOT_START,
		   "Enter starts the Guest");

	value = setup(15);
	(void)snprintf(value.active, PREBOOT_NAME, "DISK14.IMG");
	preboot_show(&screen, &value, 0);
	shown = text(&screen);
	expect(strstr(shown, "DISK14.IMG") && !strstr(shown, "DISK04.IMG") &&
			   strstr(shown, "DISK05.IMG"),
		   "a long list scrolls to show the stored choice");
	(void)preboot_key(&screen, TAB);
	(void)preboot_key(&screen, TAB);
	for (int press = 0; press < 14; press++) {
		(void)preboot_key(&screen, UP);
	}
	shown = text(&screen);
	expect(strstr(shown, "DISK00.IMG") && !strstr(shown, "DISK10.IMG"),
		   "moving up scrolls the list back");

	value = setup(0);
	value.blocked = true;
	(void)snprintf(value.sentence, PREBOOT_LINE,
				   "Insert an SD card and restart the Device.");
	preboot_show(&screen, &value, 0);
	shown = text(&screen);
	expect(!strstr(shown, "Starts in") && !strstr(shown, "Enter starts") &&
			   strstr(shown, "Insert an SD card and restart the Device."),
		   "blocked storage shows its sentence and no countdown");
	expect(preboot_tick(&screen, 60000) == PREBOOT_WAIT &&
			   preboot_key(&screen, ENTER) == PREBOOT_WAIT,
		   "nothing starts while the Guest cannot start");

	value = setup(3);
	preboot_show(&screen, &value, 0);
	PrebootSetup truth = value;
	(void)snprintf(truth.facts[0][0], PREBOOT_LINE, "http://10.0.0.7/");
	truth.no_keyboard = true;
	preboot_update(&screen, &truth);
	expect(screen.counting && strstr(text(&screen), "http://10.0.0.7/") &&
			   strstr(text(&screen), "No keyboard is connected"),
		   "new service facts show without stopping the countdown");
	truth.fpu = true;
	truth.speed = "16mhz";
	(void)snprintf(truth.active, PREBOOT_NAME, "DISK02.IMG");
	preboot_update(&screen, &truth);
	expect(!screen.counting && preboot_fpu(&screen) &&
			   strcmp(preboot_speed(&screen), "16mhz") == 0 &&
			   strcmp(preboot_image(&screen)->name, "DISK02.IMG") == 0,
		   "an outside change shows, wins and stops the countdown");
	preboot_show(&screen, &value, 0);
	(void)preboot_key(&screen, TAB);
	(void)preboot_key(&screen, TAB);
	(void)preboot_key(&screen, DOWN);
	truth = value;
	(void)snprintf(truth.images[0].name, PREBOOT_NAME, "AAA.IMG");
	(void)snprintf(truth.images[1].name, PREBOOT_NAME, "DISK00.IMG");
	(void)snprintf(truth.images[2].name, PREBOOT_NAME, "DISK01.IMG");
	(void)snprintf(truth.images[3].name, PREBOOT_NAME, "DISK02.IMG");
	truth.images_count = truth.images_total = 4;
	preboot_update(&screen, &truth);
	expect(strcmp(preboot_image(&screen)->name, "DISK02.IMG") == 0 &&
			   strstr(text(&screen), "AAA.IMG"),
		   "an added image shows and the bar stays on the chosen image");
	truth.images_count = truth.images_total = 3;
	preboot_update(&screen, &truth);
	expect(preboot_image(&screen) == NULL &&
			   strstr(text(&screen), "Disk image DISK02.IMG is gone."),
		   "a deleted chosen image moves the bar to No hard disk and says so");
	truth = value;
	truth.images_total = 40;
	preboot_show(&screen, &truth, 0);
	expect(strstr(text(&screen), "Disk image (3 of 40 shown)") != NULL,
		   "the heading says how many images are not shown");
	preboot_say(&screen, "The choice could not be saved.");
	expect(!screen.counting &&
			   strstr(text(&screen), "The choice could not be saved."),
		   "a notice shows and stops the countdown");

	value = setup(2);
	value.no_keyboard = true;
	preboot_show(&screen, &value, 0);
	expect(strstr(text(&screen),
				  "No keyboard is connected. The Guest starts by itself.") &&
			   preboot_tick(&screen, 5000) == PREBOOT_START,
		   "without a keyboard the screen says so and the countdown starts");
	(void)snprintf(value.sentence, PREBOOT_LINE, "Disk image X is gone.");
	preboot_show(&screen, &value, 0);
	expect(strstr(text(&screen), "No keyboard") == NULL,
		   "a stronger sentence wins over the keyboard sentence");
	preboot_notice(cells, "Safe mode is on.");
	preboot_text(cells, rows);
	expect(strstr(rows[18], "Safe mode is on.") && strstr(rows[1], "esp386dx"),
		   "a notice shows the frame, the title and its sentence");

	value = setup(2);
	value.countdown_s = 0;
	preboot_show(&screen, &value, 0);
	expect(strstr(text(&screen), "Enter starts") != NULL &&
			   preboot_tick(&screen, 60000) == PREBOOT_WAIT,
		   "a countdown of 0 s waits for Enter");

	preboot_cells(&screen, cells);
	preboot_draw(cells, pixels, PREBOOT_WIDTH);
	const uint16_t blue = 0x0015;
	const uint16_t grey = 0xAD55;
	expect(pixels[(3 * 16 + 8) * PREBOOT_WIDTH + 40 * 9] == blue,
		   "the screen is blue");
	expect(pixels[(0 * 16 + 7) * PREBOOT_WIDTH + 1 * 9 + 8] == grey &&
			   pixels[(0 * 16 + 7) * PREBOOT_WIDTH + 2 * 9] == grey,
		   "frame lines run through the ninth column of a cell");
	const size_t first_block = (size_t)243 * PREBOOT_WIDTH + 191;
	const size_t last_block = first_block + 282;
	const uint16_t white = 0xFFFF;
	expect(splash_years(0, false) == 0 && splash_rewinds(),
		   "the Splash screen rewinds and waits one year short while startup "
		   "runs");
	expect(splash_years(SPLASH_WAIT_MS, false) == 0 &&
			   splash_years((SPLASH_WAIT_MS + SPLASH_RUN_MS) / 2, false) ==
				   SPLASH_YEARS / 2,
		   "the Splash screen waits a second, then rewinds at an even pace");
	expect(splash_years(0, true) == SPLASH_YEARS,
		   "the Splash screen reaches 1993 when startup has finished");
	splash_draw(0, pixels, PREBOOT_WIDTH);
	expect(pixels[0] == blue && pixels[first_block] == white,
		   "the Splash screen starts with an empty bar on blue");
	splash_draw(SPLASH_YEARS - 1, pixels, PREBOOT_WIDTH);
	expect(pixels[first_block] == blue && pixels[last_block] == white,
		   "the last block stays empty while startup runs");
	splash_draw(SPLASH_YEARS, pixels, PREBOOT_WIDTH);
	expect(pixels[last_block] == blue, "the bar is full at 1993");
	const Problem fault = {
		.reason = "CPU core abort",
		.details = {"CS              0x1B40", "EIP             0x0000A73C"}};
	problem_draw(&fault, pixels, PREBOOT_WIDTH);
	expect(pixels[0] == white && pixels[55 * PREBOOT_WIDTH + 345] == white &&
			   pixels[76 * PREBOOT_WIDTH + 350] == white &&
			   pixels[85 * PREBOOT_WIDTH + 342] == white &&
			   pixels[85 * PREBOOT_WIDTH + 350] == 0x52AA,
		   "the sad chip has a raised mouth center on a white screen");
	for (int line = 0; line < 2; line++) {
		int first = PREBOOT_WIDTH;
		for (int y = 219 + 18 * line; y < 235 + 18 * line; y++) {
			for (int x = 0; x < first; x++) {
				if (pixels[y * PREBOOT_WIDTH + x] == blue) {
					first = x;
				}
			}
		}
		expect(first == 108, "each blue detail starts at the left margin");
	}
	if (failures) {
		printf("preboot-test FAILED: %d\n", failures);
		return 1;
	}
	printf("preboot-test passed\n");
	return 0;
}
