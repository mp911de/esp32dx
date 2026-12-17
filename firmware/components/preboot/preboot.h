#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	PREBOOT_COLUMNS = 80,
	PREBOOT_ROWS = 25,
	PREBOOT_WIDTH = 720,
	PREBOOT_HEIGHT = 400,
	PREBOOT_IMAGES = 32,
	PREBOOT_NAME = 64,
	PREBOOT_LINE = PREBOOT_COLUMNS + 1,
	PREBOOT_FACTS = 2,
	PREBOOT_FACT_COLUMNS = 2,
};

typedef enum {
	PREBOOT_PROCESSOR,
	PREBOOT_CLOCK,
	PREBOOT_DISK,
	PREBOOT_LISTS
} PrebootList;

typedef enum { PREBOOT_WAIT, PREBOOT_START } PrebootStep;

typedef struct {
	char name[PREBOOT_NAME];
	uint32_t megabytes;
} PrebootImage;

typedef struct {
	bool fpu;
	const char* speed;
	PrebootImage images[PREBOOT_IMAGES];
	int images_count;
	int images_total;
	char active[PREBOOT_NAME];
	bool no_disk_entry;
	bool blocked;
	bool no_keyboard;
	unsigned countdown_s;
	char sentence[PREBOOT_LINE];
	char facts[PREBOOT_FACTS][PREBOOT_FACT_COLUMNS][PREBOOT_LINE];
} PrebootSetup;

typedef struct {
	PrebootSetup setup;
	PrebootList focus;
	int cursor[PREBOOT_LISTS];
	int top[PREBOOT_LISTS];
	bool counting;
	uint32_t deadline_ms;
	unsigned left_s;
	bool changed;
	char notice[PREBOOT_LINE];
} Preboot;

typedef uint16_t PrebootCells[PREBOOT_ROWS][PREBOOT_COLUMNS];

typedef struct {
	Preboot screen;
	PrebootSetup setup;
	PrebootCells cells;
	char rows[PREBOOT_ROWS][PREBOOT_LINE];
} PrebootMemory;

void preboot_show(Preboot* screen, const PrebootSetup* setup, uint32_t now_ms);
void preboot_restart_countdown(Preboot* screen, uint32_t now_ms);
void preboot_update(Preboot* screen, const PrebootSetup* setup);
void preboot_say(Preboot* screen, const char* sentence);
PrebootStep preboot_key(Preboot* screen, int code);
PrebootStep preboot_tick(Preboot* screen, uint32_t now_ms);
bool preboot_fpu(const Preboot* screen);
const char* preboot_speed(const Preboot* screen);
const PrebootImage* preboot_image(const Preboot* screen);
void preboot_cells(const Preboot* screen, PrebootCells cells);
void preboot_notice(PrebootCells cells, const char* sentence);
void preboot_text(const PrebootCells cells,
				  char rows[PREBOOT_ROWS][PREBOOT_LINE]);
void preboot_draw(const PrebootCells cells, uint16_t* pixels, size_t stride);
