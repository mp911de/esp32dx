#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

enum {
	REPEAT_ACROSS = 320,
	REPEAT_DOWN = 200,
	REPEAT_TIMES = 6,
	REPEAT_LINE = REPEAT_DOWN * REPEAT_TIMES,
	REPEAT_LINES = REPEAT_ACROSS * REPEAT_TIMES,
	REPEAT_FRAME_BYTES = REPEAT_LINE * REPEAT_LINES * 2,
	REPEAT_TURNED_BYTES = REPEAT_ACROSS * REPEAT_DOWN * 2,
	REPEAT_WRITE_BYTES = 4032,
	REPEAT_WRITES =
		(REPEAT_FRAME_BYTES + REPEAT_WRITE_BYTES - 1) / REPEAT_WRITE_BYTES,
	REPEAT_READS = REPEAT_LINES - REPEAT_ACROSS + 1,
	REPEAT_ITEM_BYTES = 16,
	REPEAT_LIST_BYTES = (REPEAT_READS + REPEAT_WRITES) * REPEAT_ITEM_BYTES,
	REPEAT_ROOMS = 3
};

typedef struct {
	void* memory;
	size_t bytes;
} RepeatRoom;

esp_err_t pixel_repeat_open(const RepeatRoom list_rooms[REPEAT_ROOMS]);
void pixel_repeat_close(void);
bool pixel_repeat_ready(void);
uint16_t* pixel_repeat_source(uint16_t* frame);
esp_err_t pixel_repeat_prepare(uint16_t* frame);
esp_err_t pixel_repeat_run(void);
