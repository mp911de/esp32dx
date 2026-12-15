#include "preboot.h"

#include <string.h>

enum {
	KEY_TAB = 15,
	KEY_ENTER = 28,
	KEY_KEYPAD_ENTER = 96,
	KEY_UP = 103,
	KEY_DOWN = 108,
	LIST_ROWS = 10,
	LIST_TOP = 5,
	CELL_WIDTH = 9,
	CELL_HEIGHT = 16,
	SIZE_WIDTH = 7,
	MS_PER_S = 1000,
	SENTENCE_ROW = LIST_TOP + LIST_ROWS + 3,
	FACT_LEFT = 2,
	FACT_RIGHT = 41,
	FACT_GAP = 2,
};

enum {
	UP_ARROW = 0x18,
	DOWN_ARROW = 0x19,
	RIGHT_POINTER = 0x10,
	LEFT_POINTER = 0x11,
	SINGLE_HORIZONTAL = 0xC4,
	SINGLE_VERTICAL = 0xB3,
	SINGLE_TOP_LEFT = 0xDA,
	SINGLE_TOP_RIGHT = 0xBF,
	SINGLE_BOTTOM_LEFT = 0xC0,
	SINGLE_BOTTOM_RIGHT = 0xD9,
	SINGLE_LEFT_TEE = 0xC3,
	SINGLE_RIGHT_TEE = 0xB4,
	DOUBLE_HORIZONTAL = 0xCD,
	DOUBLE_VERTICAL = 0xBA,
	DOUBLE_TOP_LEFT = 0xC9,
	DOUBLE_TOP_RIGHT = 0xBB,
	DOUBLE_BOTTOM_LEFT = 0xC8,
	DOUBLE_BOTTOM_RIGHT = 0xBC,
	LINE_GRAPHICS_FIRST = 0xC0,
	LINE_GRAPHICS_LAST = 0xDF,
};

typedef enum {
	COLOUR_SCREEN,
	COLOUR_TITLE,
	COLOUR_NOTICE,
	COLOUR_FRAME,
	COLOUR_FRAME_KEYS,
	COLOUR_BAR,
	COLOUR_BAR_KEYS,
	COLOURS
} Colour;

static const uint8_t COLOUR_ATTRIBUTES[COLOURS] = {
	[COLOUR_SCREEN] = 0x17,     [COLOUR_TITLE] = 0x1F,
	[COLOUR_NOTICE] = 0x1E,     [COLOUR_FRAME] = 0x17,
	[COLOUR_FRAME_KEYS] = 0x1F, [COLOUR_BAR] = 0x70,
	[COLOUR_BAR_KEYS] = 0x30,
};

static const uint32_t PALETTE[16] = {0x000000, 0x0000A8, 0x00A800, 0x00A8A8,
									 0xA80000, 0xA800A8, 0xA85400, 0xA8A8A8,
									 0x545454, 0x5454FC, 0x54FC54, 0x54FCFC,
									 0xFC5454, 0xFC54FC, 0xFCFC54, 0xFCFCFC};

typedef struct {
	const char* label;
	const char* speed;
} Clock;

static const Clock CLOCKS[] = {
#ifdef I386_TIMING
	{"16 MHz", "16mhz"},
	{"33 MHz", "33mhz"},
	{"40 MHz", "40mhz"},
#endif
	{"Full speed", "default"}};

static const char* const PROCESSORS[] = {"386", "386 with 387"};

static const struct {
	const char* heading;
	int left;
	int width;
} FRAMES[PREBOOT_LISTS] = {[PREBOOT_PROCESSOR] = {"Processor", 2, 16},
						   [PREBOOT_CLOCK] = {"Clock", 22, 14},
						   [PREBOOT_DISK] = {"Disk image", 40, 36}};

extern const uint8_t vgafont16[];

static int entries(const Preboot* screen, PrebootList list) {
	switch (list) {
		case PREBOOT_PROCESSOR:
			return (int)(sizeof(PROCESSORS) / sizeof(PROCESSORS[0]));
		case PREBOOT_CLOCK:
			return (int)(sizeof(CLOCKS) / sizeof(CLOCKS[0]));
		default:
			return screen->setup.images_count +
				   (screen->setup.no_disk_entry ? 1 : 0);
	}
}

static void reveal(Preboot* screen, PrebootList list) {
	const int cursor = screen->cursor[list];
	if (cursor < screen->top[list]) {
		screen->top[list] = cursor;
	} else if (cursor >= screen->top[list] + LIST_ROWS) {
		screen->top[list] = cursor - LIST_ROWS + 1;
	}
}

static int clock_index(const char* speed) {
	const int count = (int)(sizeof(CLOCKS) / sizeof(CLOCKS[0]));
	for (int index = 0; index < count; index++) {
		if (speed != NULL && strcmp(CLOCKS[index].speed, speed) == 0) {
			return index;
		}
	}
	return count - 1;
}

static int image_index(const Preboot* screen, const char* name) {
	for (int index = 0; index < screen->setup.images_count; index++) {
		if (strcmp(screen->setup.images[index].name, name) == 0) {
			return index;
		}
	}
	return name[0] == '\0' && screen->setup.no_disk_entry
			   ? screen->setup.images_count
			   : -1;
}

static void point(Preboot* screen, const char* name) {
	const int index = image_index(screen, name);
	screen->cursor[PREBOOT_DISK] =
		index >= 0
			? index
			: (screen->setup.no_disk_entry ? screen->setup.images_count : 0);
	reveal(screen, PREBOOT_DISK);
}

static bool same(const char* left, const char* right) {
	return left == right ||
		   (left != NULL && right != NULL && strcmp(left, right) == 0);
}

void preboot_show(Preboot* screen, const PrebootSetup* setup, uint32_t now_ms) {
	memset(screen, 0, sizeof(*screen));
	screen->setup = *setup;
	screen->focus = PREBOOT_PROCESSOR;
	screen->cursor[PREBOOT_PROCESSOR] = setup->fpu ? 1 : 0;
	screen->cursor[PREBOOT_CLOCK] = clock_index(setup->speed);
	point(screen, setup->active);
	screen->counting = !setup->blocked && setup->countdown_s > 0;
	screen->left_s = setup->countdown_s;
	screen->deadline_ms = now_ms + setup->countdown_s * MS_PER_S;
	screen->changed = true;
}

void preboot_restart_countdown(Preboot* screen, uint32_t now_ms) {
	if (!screen->counting) {
		return;
	}
	screen->left_s = screen->setup.countdown_s;
	screen->deadline_ms = now_ms + screen->setup.countdown_s * MS_PER_S;
	screen->changed = true;
}

void preboot_say(Preboot* screen, const char* sentence) {
	size_t length = strlen(sentence);
	length = length < PREBOOT_LINE - 1 ? length : PREBOOT_LINE - 1;
	memcpy(screen->notice, sentence, length);
	screen->notice[length] = '\0';
	screen->counting = false;
	screen->changed = true;
}

void preboot_update(Preboot* screen, const PrebootSetup* setup) {
	const PrebootImage* image = preboot_image(screen);
	char wanted[PREBOOT_NAME];
	const char* name = image != NULL ? image->name : "";
	memcpy(wanted, name, strlen(name) + 1);
	bool outside = setup->blocked != screen->setup.blocked;
	if (setup->fpu != screen->setup.fpu) {
		screen->cursor[PREBOOT_PROCESSOR] = setup->fpu ? 1 : 0;
		outside = true;
	}
	if (!same(setup->speed, screen->setup.speed)) {
		screen->cursor[PREBOOT_CLOCK] = clock_index(setup->speed);
		outside = true;
	}
	if (strcmp(setup->active, screen->setup.active) != 0) {
		memcpy(wanted, setup->active, sizeof(wanted));
		outside = true;
	}
	screen->setup = *setup;
	if (image_index(screen, wanted) < 0) {
		char gone[PREBOOT_LINE] = "Disk image ";
		const size_t used = strlen(gone);
		const size_t length = strnlen(wanted, 24);
		memcpy(gone + used, wanted, length);
		gone[used + length] = '\0';
		strncat(gone, " is gone.", sizeof(gone) - strlen(gone) - 1);
		preboot_say(screen, gone);
	}
	point(screen, wanted);
	if (outside) {
		screen->counting = false;
	}
	screen->changed = true;
}

PrebootStep preboot_key(Preboot* screen, int code) {
	screen->changed = true;
	screen->counting = false;
	const PrebootList list = screen->focus;
	switch (code) {
		case KEY_UP:
			if (screen->cursor[list] > 0) {
				screen->cursor[list]--;
			}
			break;
		case KEY_DOWN:
			if (screen->cursor[list] + 1 < entries(screen, list)) {
				screen->cursor[list]++;
			}
			break;
		case KEY_TAB:
			screen->focus = (PrebootList)((list + 1) % PREBOOT_LISTS);
			break;
		case KEY_ENTER:
		case KEY_KEYPAD_ENTER:
			return screen->setup.blocked ? PREBOOT_WAIT : PREBOOT_START;
		default:
			break;
	}
	reveal(screen, list);
	return PREBOOT_WAIT;
}

PrebootStep preboot_tick(Preboot* screen, uint32_t now_ms) {
	if (!screen->counting) {
		return PREBOOT_WAIT;
	}
	const int32_t remaining = (int32_t)(screen->deadline_ms - now_ms);
	if (remaining <= 0) {
		screen->counting = false;
		return PREBOOT_START;
	}
	const unsigned left = ((unsigned)remaining + MS_PER_S - 1) / MS_PER_S;
	if (left != screen->left_s) {
		screen->left_s = left;
		screen->changed = true;
	}
	return PREBOOT_WAIT;
}

bool preboot_fpu(const Preboot* screen) {
	return screen->cursor[PREBOOT_PROCESSOR] == 1;
}

const char* preboot_speed(const Preboot* screen) {
	return CLOCKS[screen->cursor[PREBOOT_CLOCK]].speed;
}

const PrebootImage* preboot_image(const Preboot* screen) {
	const int chosen = screen->cursor[PREBOOT_DISK];
	return chosen < screen->setup.images_count ? &screen->setup.images[chosen]
											   : NULL;
}

static void say(char* out, size_t capacity, const char* before, unsigned value,
				const char* after) {
	char digits[10];
	size_t count = 0;
	do {
		digits[count++] = (char)('0' + (value % 10U));
		value /= 10U;
	} while (value != 0U && count < sizeof(digits));
	size_t used = 0;
	for (const char* character = before;
		 *character != '\0' && used + 1 < capacity; character++) {
		out[used++] = *character;
	}
	while (count > 0 && used + 1 < capacity) {
		out[used++] = digits[--count];
	}
	for (const char* character = after;
		 *character != '\0' && used + 1 < capacity; character++) {
		out[used++] = *character;
	}
	out[used] = '\0';
}

static void put(PrebootCells cells, int row, int column, uint8_t character,
				Colour colour) {
	if (row >= 0 && row < PREBOOT_ROWS && column >= 0 &&
		column < PREBOOT_COLUMNS) {
		cells[row][column] =
			(uint16_t)(character | (COLOUR_ATTRIBUTES[colour] << 8));
	}
}

static void write(PrebootCells cells, int row, int column, const char* text,
				  int width, Colour colour) {
	for (int index = 0; index < width && text[index] != '\0'; index++) {
		put(cells, row, column + index, (uint8_t)text[index], colour);
	}
}

static void line(PrebootCells cells, int row, int left, int right,
				 uint8_t first, uint8_t middle, uint8_t last, Colour colour) {
	put(cells, row, left, first, colour);
	for (int column = left + 1; column < right; column++) {
		put(cells, row, column, middle, colour);
	}
	put(cells, row, right, last, colour);
}

static void entry(PrebootCells cells, int row, int left, int width,
				  const char* label, const char* size, Colour colour,
				  bool chosen) {
	for (int column = 0; column < width; column++) {
		put(cells, row, left + column, ' ', colour);
	}
	const int size_width = size != NULL ? (int)strlen(size) : 0;
	const int label_width = size != NULL ? width - SIZE_WIDTH - 6 : width - 4;
	write(cells, row, left + 2, label, label_width, colour);
	if (size != NULL) {
		write(cells, row, left + width - 3 - size_width, size, size_width,
			  colour);
	}
	if (chosen) {
		put(cells, row, left, RIGHT_POINTER, colour);
		put(cells, row, left + width - 1, LEFT_POINTER, colour);
	}
}

static void list(const Preboot* screen, PrebootCells cells, PrebootList which) {
	const bool keys = screen->focus == which;
	const Colour frame = keys ? COLOUR_FRAME_KEYS : COLOUR_FRAME;
	const int left = FRAMES[which].left;
	const int right = left + FRAMES[which].width + 1;
	char heading[PREBOOT_LINE];
	char shown[PREBOOT_LINE];
	memcpy(heading, FRAMES[which].heading, strlen(FRAMES[which].heading) + 1);
	if (which == PREBOOT_DISK &&
		screen->setup.images_total > screen->setup.images_count) {
		say(shown, sizeof(shown), " (", (unsigned)screen->setup.images_count,
			" of ");
		say(heading + strlen(FRAMES[which].heading),
			sizeof(heading) - strlen(FRAMES[which].heading), shown,
			(unsigned)screen->setup.images_total, " shown)");
	}
	write(cells, LIST_TOP - 1, left + 1, heading, FRAMES[which].width,
		  COLOUR_TITLE);
	line(cells, LIST_TOP, left, right, keys ? DOUBLE_TOP_LEFT : SINGLE_TOP_LEFT,
		 keys ? DOUBLE_HORIZONTAL : SINGLE_HORIZONTAL,
		 keys ? DOUBLE_TOP_RIGHT : SINGLE_TOP_RIGHT, frame);
	line(cells, LIST_TOP + LIST_ROWS + 1, left, right,
		 keys ? DOUBLE_BOTTOM_LEFT : SINGLE_BOTTOM_LEFT,
		 keys ? DOUBLE_HORIZONTAL : SINGLE_HORIZONTAL,
		 keys ? DOUBLE_BOTTOM_RIGHT : SINGLE_BOTTOM_RIGHT, frame);
	for (int row = 0; row < LIST_ROWS; row++) {
		const int at = LIST_TOP + 1 + row;
		put(cells, at, left, keys ? DOUBLE_VERTICAL : SINGLE_VERTICAL, frame);
		put(cells, at, right, keys ? DOUBLE_VERTICAL : SINGLE_VERTICAL, frame);
		const int index = screen->top[which] + row;
		if (index < 0 || index >= entries(screen, which)) {
			continue;
		}
		const bool chosen = index == screen->cursor[which];
		const Colour colour = !chosen ? COLOUR_SCREEN
							  : keys  ? COLOUR_BAR_KEYS
									  : COLOUR_BAR;
		char size[SIZE_WIDTH + 1] = "";
		const char* label = NULL;
		if (which == PREBOOT_PROCESSOR) {
			label = PROCESSORS[index];
		} else if (which == PREBOOT_CLOCK) {
			label = CLOCKS[index].label;
		} else if (index < screen->setup.images_count) {
			label = screen->setup.images[index].name;
			say(size, sizeof(size), "",
				(unsigned)screen->setup.images[index].megabytes, " MB");
		} else {
			label = "No hard disk";
		}
		entry(cells, at, left + 1, FRAMES[which].width, label,
			  which == PREBOOT_DISK ? size : NULL, colour, chosen);
	}
}

static int frame(PrebootCells cells) {
	for (int row = 0; row < PREBOOT_ROWS; row++) {
		for (int column = 0; column < PREBOOT_COLUMNS; column++) {
			put(cells, row, column, ' ', COLOUR_SCREEN);
		}
	}
	const int last_row = PREBOOT_ROWS - 1;
	const int last_column = PREBOOT_COLUMNS - 1;
	line(cells, 0, 0, last_column, SINGLE_TOP_LEFT, SINGLE_HORIZONTAL,
		 SINGLE_TOP_RIGHT, COLOUR_FRAME);
	line(cells, 2, 0, last_column, SINGLE_LEFT_TEE, SINGLE_HORIZONTAL,
		 SINGLE_RIGHT_TEE, COLOUR_FRAME);
	const int divider = last_row - PREBOOT_FACTS - 1;
	line(cells, divider, 0, last_column, SINGLE_LEFT_TEE, SINGLE_HORIZONTAL,
		 SINGLE_RIGHT_TEE, COLOUR_FRAME);
	line(cells, last_row, 0, last_column, SINGLE_BOTTOM_LEFT, SINGLE_HORIZONTAL,
		 SINGLE_BOTTOM_RIGHT, COLOUR_FRAME);
	for (int row = 1; row < last_row; row++) {
		if (row != 2 && row != divider) {
			put(cells, row, 0, SINGLE_VERTICAL, COLOUR_FRAME);
			put(cells, row, last_column, SINGLE_VERTICAL, COLOUR_FRAME);
		}
	}
	write(cells, 1, 2, "esp386dx", PREBOOT_COLUMNS, COLOUR_TITLE);
	return divider;
}

void preboot_notice(PrebootCells cells, const char* sentence) {
	(void)frame(cells);
	write(cells, SENTENCE_ROW, 3, sentence, PREBOOT_COLUMNS - 5, COLOUR_NOTICE);
}

void preboot_cells(const Preboot* screen, PrebootCells cells) {
	const int divider = frame(cells);
	const int last_column = PREBOOT_COLUMNS - 1;
	char corner[PREBOOT_LINE] = "";
	if (screen->counting) {
		say(corner, sizeof(corner), "Starts in ", screen->left_s, " s");
	} else if (!screen->setup.blocked) {
		memcpy(corner, "Enter starts", sizeof("Enter starts"));
	}
	write(cells, 1, last_column - 3 - (int)strlen(corner), corner,
		  PREBOOT_COLUMNS, COLOUR_NOTICE);
	for (PrebootList which = PREBOOT_PROCESSOR; which < PREBOOT_LISTS;
		 which++) {
		list(screen, cells, which);
	}
	const char* sentence = screen->setup.sentence;
	if (sentence[0] == '\0') {
		sentence = screen->notice;
	}
	if (sentence[0] == '\0' && screen->setup.no_keyboard) {
		sentence = "No keyboard is connected. The Guest starts by itself.";
	}
	write(cells, SENTENCE_ROW, 3, sentence, last_column - 4, COLOUR_NOTICE);
	const char help[] = {UP_ARROW, ' ', DOWN_ARROW, '\0'};
	write(cells, SENTENCE_ROW + 2, 3, help, PREBOOT_COLUMNS, COLOUR_SCREEN);
	write(cells, SENTENCE_ROW + 2, 7,
		  "choose     Tab next list     Enter start", PREBOOT_COLUMNS,
		  COLOUR_SCREEN);
	for (int fact = 0; fact < PREBOOT_FACTS; fact++) {
		write(cells, divider + 1 + fact, FACT_LEFT,
			  screen->setup.facts[fact][0], FACT_RIGHT - FACT_LEFT - FACT_GAP,
			  COLOUR_SCREEN);
		write(cells, divider + 1 + fact, FACT_RIGHT,
			  screen->setup.facts[fact][1],
			  last_column - FACT_GAP - FACT_RIGHT + 1, COLOUR_SCREEN);
	}
}

void preboot_text(const PrebootCells cells,
				  char rows[PREBOOT_ROWS][PREBOOT_LINE]) {
	for (int row = 0; row < PREBOOT_ROWS; row++) {
		for (int column = 0; column < PREBOOT_COLUMNS; column++) {
			const int character = cells[row][column] & 0xFF;
			rows[row][column] =
				character >= ' ' && character < 127 ? (char)character : ' ';
		}
		rows[row][PREBOOT_COLUMNS] = '\0';
	}
}

void preboot_draw(const PrebootCells cells, uint32_t* pixels, size_t stride) {
	for (int row = 0; row < PREBOOT_ROWS; row++) {
		for (int column = 0; column < PREBOOT_COLUMNS; column++) {
			const unsigned character = cells[row][column] & 0xFFU;
			const unsigned attribute = cells[row][column] >> 8;
			const uint32_t ink = PALETTE[attribute & 0xFU];
			const uint32_t paper = PALETTE[(attribute >> 4) & 0xFU];
			const bool extend = character >= LINE_GRAPHICS_FIRST &&
								character <= LINE_GRAPHICS_LAST;
			for (int y = 0; y < CELL_HEIGHT; y++) {
				const unsigned glyph =
					vgafont16[(character * CELL_HEIGHT) + (unsigned)y];
				uint32_t* out = pixels +
								((size_t)(row * CELL_HEIGHT + y) * stride) +
								((size_t)column * CELL_WIDTH);
				for (int x = 0; x < CELL_WIDTH - 1; x++) {
					out[x] = (glyph & (0x80U >> x)) != 0 ? ink : paper;
				}
				out[CELL_WIDTH - 1] = extend && (glyph & 1U) != 0 ? ink : paper;
			}
		}
	}
}
