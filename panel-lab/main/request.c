#include "request.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { KIND_DEC, KIND_HEX, KIND_CHOICE, KIND_BYTES } Kind;

typedef struct {
	const char* name;
	Kind kind;
	int64_t min;
	int64_t max;
	const char* choices[6];
} KeyRule;

typedef struct {
	const char* name;
	uint32_t required;
	uint32_t optional;
} VerbRule;

#define BIT(key) (UINT32_C(1) << (key))

static const KeyRule keys[KEYS] = {
	[KEY_STATE] = {"state", KIND_CHOICE, 0, 0, {"off", "on"}},
	[KEY_LANES] = {"lanes", KIND_DEC, 1, 2, {0}},
	[KEY_MBPS] = {"mbps", KIND_DEC, 80, 1500, {0}},
	[KEY_CLOCKLANE] = {"clocklane", KIND_CHOICE, 0, 0, {"stops", "hs"}},
	[KEY_RESET] = {"reset", KIND_CHOICE, 0, 0, {"5", "120"}},
	[KEY_COLMOD] = {"colmod", KIND_CHOICE, 0, 0, {"none", "55", "66", "77"}},
	[KEY_SPEED] = {"speed", KIND_CHOICE, 0, 0, {"lp", "hs"}},
	[KEY_CMD] = {"cmd", KIND_HEX, 0, 0xff, {0}},
	[KEY_DATA] = {"data", KIND_BYTES, 0, 0, {0}},
	[KEY_LEN] = {"len", KIND_DEC, 1, 97, {0}},
	[KEY_ADDR] = {"addr", KIND_HEX, 0x08, 0x77, {0}},
	[KEY_REG] = {"reg", KIND_HEX, 0, 0xff, {0}},
	[KEY_CLOCK] = {"clock", KIND_DEC, 1000000, 240000000, {0}},
	[KEY_WIDTH] = {"width", KIND_DEC, 64, 1200, {0}},
	[KEY_HFP] = {"hfp", KIND_DEC, 1, 1000, {0}},
	[KEY_HSYNC] = {"hsync", KIND_DEC, 1, 1000, {0}},
	[KEY_HBP] = {"hbp", KIND_DEC, 1, 1000, {0}},
	[KEY_VFP] = {"vfp", KIND_DEC, 1, 1000, {0}},
	[KEY_VSYNC] = {"vsync", KIND_DEC, 1, 1000, {0}},
	[KEY_VBP] = {"vbp", KIND_DEC, 1, 1000, {0}},
	[KEY_MODE] = {"mode", KIND_CHOICE, 0, 0, {"burst", "pulses", "events"}},
	[KEY_FORMAT] = {"format", KIND_CHOICE, 0, 0, {"565", "666", "888"}},
	[KEY_PATTERN] = {"pattern",
					 KIND_CHOICE,
					 0,
					 0,
					 {"bars", "hbars", "ber", "frame", "white", "ramp"}},
	[KEY_ACK] = {"ack", KIND_CHOICE, 0, 0, {"off", "on"}},
	[KEY_LEVEL] = {"level", KIND_DEC, 0, 31, {0}},
	[KEY_REPEATS] = {"count", KIND_DEC, 1, 600, {0}},
	[KEY_FROM] = {"from", KIND_DEC, 0, 10, {0}},
	[KEY_TO] = {"to", KIND_DEC, 0, 10, {0}}};

static const VerbRule verbs[VERBS] = {
	[VERB_PING] = {"ping", 0, 0},
	[VERB_STATUS] = {"status", 0, 0},
	[VERB_POWER] = {"power", BIT(KEY_STATE), 0},
	[VERB_TOUCHRESET] = {"touchreset", 0, 0},
	[VERB_BUSOPEN] = {"busopen",
					  BIT(KEY_LANES) | BIT(KEY_MBPS) | BIT(KEY_CLOCKLANE), 0},
	[VERB_BUSCLOSE] = {"busclose", 0, 0},
	[VERB_SETUP] = {"setup", BIT(KEY_RESET) | BIT(KEY_COLMOD), 0},
	[VERB_DSIW] = {"dsiw", BIT(KEY_SPEED) | BIT(KEY_CMD), BIT(KEY_DATA)},
	[VERB_DSIR] = {"dsir", BIT(KEY_SPEED) | BIT(KEY_CMD) | BIT(KEY_LEN), 0},
	[VERB_I2CW] = {"i2cw", BIT(KEY_ADDR) | BIT(KEY_DATA), 0},
	[VERB_I2CR] = {"i2cr", BIT(KEY_ADDR) | BIT(KEY_LEN), BIT(KEY_REG)},
	[VERB_I2CBURST] = {"i2cburst",
						BIT(KEY_ADDR) | BIT(KEY_DATA) | BIT(KEY_REPEATS), 0},
	[VERB_PHYTIME] = {"phytime", BIT(KEY_REG), BIT(KEY_DATA)},
	[VERB_HOSTREG] = {"hostreg", BIT(KEY_REG), BIT(KEY_DATA)},
	[VERB_HDMICHIP] = {"hdmichip", 0,
					   BIT(KEY_REG) | BIT(KEY_DATA)},
	[VERB_VIDEO] = {"video",
					BIT(KEY_MBPS) | BIT(KEY_CLOCK) | BIT(KEY_MODE) |
						BIT(KEY_FORMAT) | BIT(KEY_PATTERN),
					BIT(KEY_HFP) | BIT(KEY_HSYNC) | BIT(KEY_HBP) |
						BIT(KEY_VFP) | BIT(KEY_VSYNC) | BIT(KEY_VBP) |
						BIT(KEY_WIDTH) | BIT(KEY_ACK)},
	[VERB_VIDEOSTOP] = {"videostop", 0, 0},
	[VERB_LIGHT] = {"light", BIT(KEY_LEVEL), 0},
	[VERB_TOUCH] = {"touch", BIT(KEY_REPEATS), 0},
	[VERB_TOUCHINFO] = {"touchinfo", 0, 0},
	[VERB_REGS] = {"regs", 0, 0},
	[VERB_ERRORS] = {"errors", 0, 0},
	[VERB_RUN] = {"run", BIT(KEY_FROM) | BIT(KEY_TO), 0}};

static bool refuse(char* why, size_t size, const char* text,
				   const char* subject) {
	(void)snprintf(why, size, "%s %.40s", text, subject);
	return false;
}

static int digit(char c) {
	return c >= '0' && c <= '9'	  ? c - '0'
		   : c >= 'a' && c <= 'f' ? c - 'a' + 10
								  : -1;
}

static bool parse_bytes(const char* text, Request* request) {
	const size_t count = strlen(text);
	if (count == 0 || count % 2 != 0 || count / 2 > REQUEST_BYTES) {
		return false;
	}
	for (size_t i = 0; i < count; i += 2) {
		const int high = digit(text[i]);
		const int low = digit(text[i + 1]);
		if (high < 0 || low < 0) {
			return false;
		}
		request->bytes[i / 2] = (uint8_t)(high << 4 | low);
	}
	request->size = count / 2;
	return true;
}

static bool parse_value(const KeyRule* rule, const char* text, int64_t* value) {
	if (rule->kind == KIND_CHOICE) {
		for (unsigned int i = 0; i < 6 && rule->choices[i] != NULL; i++) {
			if (strcmp(rule->choices[i], text) == 0) {
				*value = i;
				return true;
			}
		}
		return false;
	}
	for (const char* c = text; *c != '\0'; c++) {
		const int d = digit(*c);
		if (d < 0 || (rule->kind == KIND_DEC && d > 9)) {
			return false;
		}
	}
	if (text[0] == '\0' || strlen(text) > 10) {
		return false;
	}
	*value = strtoll(text, NULL, rule->kind == KIND_HEX ? 16 : 10);
	return *value >= rule->min && *value <= rule->max;
}

static bool parse_argument(char* token, uint32_t allowed, uint32_t* given,
						   Request* request, char* why, size_t size) {
	char* const equals = strchr(token, '=');
	if (equals == NULL) {
		return refuse(why, size, "argument without =", token);
	}
	*equals = '\0';
	for (unsigned int k = 0; k < KEYS; k++) {
		if (strcmp(keys[k].name, token) != 0) {
			continue;
		}
		if ((allowed & BIT(k)) == 0 || (*given & BIT(k)) != 0) {
			return refuse(why, size, "argument not expected here:", token);
		}
		const bool parsed =
			keys[k].kind == KIND_BYTES
				? parse_bytes(equals + 1, request)
				: parse_value(&keys[k], equals + 1, &request->value[k]);
		if (!parsed) {
			(void)snprintf(why, size, "bad or out of range %s=%.20s", token,
						   equals + 1);
			return false;
		}
		*given |= BIT(k);
		return true;
	}
	return refuse(why, size, "unknown argument", token);
}

static bool parse_verb(const char* token, Request* request) {
	for (unsigned int v = 0; v < VERBS; v++) {
		if (strcmp(verbs[v].name, token) == 0) {
			request->verb = (Verb)v;
			return true;
		}
	}
	return false;
}

bool request_parse(const char* line, Request* request, char* why, size_t size) {
	static const int64_t defaults[KEYS] = {
		[KEY_WIDTH] = 1200,
		[KEY_HFP] = 28,	  [KEY_HSYNC] = 10, [KEY_HBP] = 30, [KEY_VFP] = 238,
		[KEY_VSYNC] = 4,  [KEY_VBP] = 28,	[KEY_REG] = -1};
	char text[REQUEST_LINE];
	memset(request, 0, sizeof(*request));
	memcpy(request->value, defaults, sizeof(defaults));
	if (strlen(line) >= sizeof(text)) {
		return refuse(why, size, "line too long", "");
	}
	(void)snprintf(text, sizeof(text), "%s", line);
	char* const source = strstr(text, " src=");
	if (source != NULL) {
		*source = '\0';
		if (source[5] == '\0' || strlen(source + 5) >= REQUEST_SOURCE) {
			return refuse(why, size, "source empty or too long", "");
		}
		(void)snprintf(request->source, sizeof(request->source), "%s",
					   source + 5);
	}
	char* rest = NULL;
	const char* const id = strtok_r(text, " ", &rest);
	char* end = NULL;
	request->id = id == NULL ? 0 : (uint32_t)strtoul(id, &end, 10);
	if (id == NULL || end == id || *end != '\0' || request->id == 0) {
		request->id = 0;
		return refuse(why, size, "no request number", "");
	}
	const char* const verb = strtok_r(NULL, " ", &rest);
	if (verb == NULL || !parse_verb(verb, request)) {
		return refuse(why, size, "unknown command", verb == NULL ? "" : verb);
	}
	const VerbRule* const rule = &verbs[request->verb];
	uint32_t given = 0;
	for (char* token = strtok_r(NULL, " ", &rest); token != NULL;
		 token = strtok_r(NULL, " ", &rest)) {
		if (!parse_argument(token, rule->required | rule->optional, &given,
							request, why, size)) {
			return false;
		}
	}
	for (unsigned int k = 0; k < KEYS; k++) {
		if ((rule->required & BIT(k)) != 0 && (given & BIT(k)) == 0) {
			return refuse(why, size, "missing argument", keys[k].name);
		}
	}
	return true;
}

const char* request_verb(Verb verb) { return verbs[verb].name; }

const char* request_choice(Key key, int64_t value) {
	return keys[key].choices[value];
}

BusSpec request_bus(const Request* request) {
	return (BusSpec){.lanes = (unsigned int)request->value[KEY_LANES],
					 .mbps = (unsigned int)request->value[KEY_MBPS],
					 .clock_hs = request->value[KEY_CLOCKLANE] != 0};
}

VideoSpec request_video(const Request* request) {
	const int64_t* const v = request->value;
	return (VideoSpec){.clock_hz = (uint32_t)v[KEY_CLOCK],
					   .width = (unsigned int)v[KEY_WIDTH],
					   .height = 1920,
					   .hfp = (unsigned int)v[KEY_HFP],
					   .hsync = (unsigned int)v[KEY_HSYNC],
					   .hbp = (unsigned int)v[KEY_HBP],
					   .vfp = (unsigned int)v[KEY_VFP],
					   .vsync = (unsigned int)v[KEY_VSYNC],
					   .vbp = (unsigned int)v[KEY_VBP],
					   .mode = (SyncMode)v[KEY_MODE],
					   .format = (PixelFormat)v[KEY_FORMAT],
					   .pattern = (Pattern)v[KEY_PATTERN],
					   .frame_ack = v[KEY_ACK] != 0};
}
