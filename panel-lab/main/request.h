#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "specs.h"

enum { REQUEST_BYTES = 64, REQUEST_SOURCE = 240, REQUEST_LINE = 512 };

typedef enum {
	KEY_STATE,
	KEY_LANES,
	KEY_MBPS,
	KEY_CLOCKLANE,
	KEY_RESET,
	KEY_COLMOD,
	KEY_SPEED,
	KEY_CMD,
	KEY_DATA,
	KEY_LEN,
	KEY_ADDR,
	KEY_REG,
	KEY_CLOCK,
	KEY_WIDTH,
	KEY_HFP,
	KEY_HSYNC,
	KEY_HBP,
	KEY_VFP,
	KEY_VSYNC,
	KEY_VBP,
	KEY_MODE,
	KEY_FORMAT,
	KEY_PATTERN,
	KEY_ACK,
	KEY_LEVEL,
	KEY_REPEATS,
	KEY_FROM,
	KEY_TO,
	KEYS
} Key;

typedef enum {
	VERB_PING,
	VERB_STATUS,
	VERB_POWER,
	VERB_TOUCHRESET,
	VERB_BUSOPEN,
	VERB_BUSCLOSE,
	VERB_SETUP,
	VERB_DSIW,
	VERB_DSIR,
	VERB_I2CW,
	VERB_I2CR,
	VERB_I2CBURST,
	VERB_PHYTIME,
	VERB_HOSTREG,
	VERB_HDMICHIP,
	VERB_VIDEO,
	VERB_VIDEOSTOP,
	VERB_LIGHT,
	VERB_TOUCH,
	VERB_TOUCHINFO,
	VERB_REGS,
	VERB_ERRORS,
	VERB_RUN,
	VERBS
} Verb;

typedef struct {
	uint32_t id;
	Verb verb;
	int64_t value[KEYS];
	uint8_t bytes[REQUEST_BYTES];
	size_t size;
	char source[REQUEST_SOURCE];
} Request;

bool request_parse(const char* line, Request* request, char* why, size_t size);
const char* request_verb(Verb verb);
const char* request_choice(Key key, int64_t value);
BusSpec request_bus(const Request* request);
VideoSpec request_video(const Request* request);
