#include <string.h>

#include "input-queue.h"

enum { DEPTH = 8, TIME_MAX = 60000, REPEAT_MAX = 1000 };

static const long long WHOLE_MAX = 9007199254740991;

typedef struct {
	const char* at;
	const char* error;
	bool broken;
} Reader;

typedef struct {
	const char* start;
	size_t length;
} Name;

typedef enum {
	PRESS = 1 << 0,
	DOWN = 1 << 1,
	UP = 1 << 2,
	BUTTON = 1 << 3,
	STATE = 1 << 4,
	MOVE = 1 << 5,
	TO = 1 << 6,
	WHEEL = 1 << 7,
	HOLD = 1 << 8,
	REPEAT = 1 << 9,
	INTERVAL = 1 << 10,
	OVER = 1 << 11,
	UNKNOWN = 1 << 12
} Field;

static const char* const FIELDS[] = {"press", "down",   "up",       "button",
									 "state", "move",   "to",       "wheel",
									 "hold",  "repeat", "interval", "over"};

static const struct {
	unsigned needs;
	unsigned allows;
	InputStepKind kind;
} SHAPES[] = {{PRESS, HOLD | REPEAT | INTERVAL, INPUT_STEP_PRESS},
			  {BUTTON, HOLD | REPEAT | INTERVAL, INPUT_STEP_PRESS},
			  {DOWN, 0, INPUT_STEP_DOWN},
			  {UP, 0, INPUT_STEP_UP},
			  {MOVE, OVER, INPUT_STEP_MOVE},
			  {TO, OVER, INPUT_STEP_POINT},
			  {WHEEL, 0, INPUT_STEP_WHEEL}};

static void refuse(Reader* reader, const char* sentence) {
	if (reader->error == NULL) {
		reader->error = sentence;
	}
}

static char peek(Reader* reader) {
	reader->at += strspn(reader->at, " \t\r\n");
	return *reader->at;
}

static bool take(Reader* reader, char wanted) {
	if (peek(reader) != wanted) {
		return false;
	}
	reader->at++;
	return true;
}

static bool more(Reader* reader, char close, bool* first) {
	if (reader->broken || take(reader, close)) {
		return false;
	}
	reader->broken = !*first && !take(reader, ',');
	*first = false;
	return !reader->broken;
}

static Name read_text(Reader* reader) {
	if (!take(reader, '"')) {
		reader->broken = true;
		return (Name){0};
	}
	const char* const start = reader->at;
	while (*reader->at != '"' && (unsigned char)*reader->at >= ' ') {
		reader->at += reader->at[0] == '\\' && reader->at[1] != '\0' ? 2 : 1;
	}
	const Name name = {start, (size_t)(reader->at - start)};
	reader->broken = *reader->at != '"';
	reader->at += reader->broken ? 0 : 1;
	return name;
}

static bool named(Name name, const char* wanted) {
	return name.length == strlen(wanted) &&
		   memcmp(name.start, wanted, name.length) == 0;
}

static Name read_name(Reader* reader) {
	const Name name = read_text(reader);
	if (!reader->broken && !take(reader, ':')) {
		reader->broken = true;
	}
	return name;
}

static void skip_word(Reader* reader) {
	static const char* const WORDS[] = {"true", "false", "null"};
	for (size_t i = 0; i < sizeof(WORDS) / sizeof(WORDS[0]); i++) {
		const size_t length = strlen(WORDS[i]);
		if (strncmp(reader->at, WORDS[i], length) == 0) {
			reader->at += length;
			return;
		}
	}
	const size_t digits = strspn(reader->at, "-+.eE0123456789");
	reader->broken = digits == 0;
	reader->at += digits;
}

static void skip(Reader* reader) {
	char closing[DEPTH];
	bool first = true;
	int depth = 0;
	do {
		const char next = peek(reader);
		if (next == '{' || next == '[') {
			if (depth == DEPTH) {
				reader->broken = true;
				return;
			}
			closing[depth++] = next == '{' ? '}' : ']';
			reader->at++;
			first = true;
		} else if (next == '"') {
			(void)read_text(reader);
		} else {
			skip_word(reader);
		}
		while (depth > 0 && !more(reader, closing[depth - 1], &first)) {
			if (reader->broken) {
				return;
			}
			depth--;
			first = false;
		}
		if (depth > 0 && closing[depth - 1] == '}') {
			(void)read_name(reader);
		}
	} while (depth > 0 && !reader->broken);
}

static long long read_number(Reader* reader, long long low, long long high,
							 const char* sentence) {
	const char next = peek(reader);
	const char* digit = reader->at + (next == '-' ? 1 : 0);
	const size_t length = strspn(digit, "0123456789");
	const bool whole = length > 0 && strchr(".eE", digit[length]) == NULL;
	if (!whole && digit[length] != '\0') {
		skip(reader);
		refuse(reader, sentence);
		return low;
	}
	long long value = 0;
	for (size_t i = 0; i < length; i++) {
		value = value > WHOLE_MAX ? value : value * 10 + (digit[i] - '0');
	}
	value = next == '-' ? -value : value;
	reader->at = digit + length;
	reader->broken = length == 0;
	if (value < low || value > high) {
		refuse(reader, sentence);
		return low;
	}
	return value;
}

static bool open_list(Reader* reader, const char* sentence) {
	if (take(reader, '[')) {
		return true;
	}
	skip(reader);
	refuse(reader, sentence);
	return false;
}

static void read_codes(Reader* reader, InputStep* step) {
	static const char SENTENCE[] =
		"A step lists 1 to 16 key codes from 1 to 255.";
	step->count = 0;
	if (!open_list(reader, SENTENCE)) {
		return;
	}
	for (bool first = true; more(reader, ']', &first);) {
		const uint8_t code =
			(uint8_t)read_number(reader, 1, INPUT_CODE_MAX, SENTENCE);
		if (step->count == INPUT_CODES) {
			refuse(reader, SENTENCE);
		} else {
			step->codes[step->count++] = code;
		}
	}
	if (step->count == 0) {
		refuse(reader, SENTENCE);
	}
}

static void read_pair(Reader* reader, InputStep* step, int low,
					  const char* sentence) {
	int16_t values[2] = {0};
	unsigned count = 0;
	if (!open_list(reader, sentence)) {
		return;
	}
	for (bool first = true; more(reader, ']', &first); count++) {
		values[count % 2] =
			(int16_t)read_number(reader, low, INT16_MAX, sentence);
	}
	if (count != 2) {
		refuse(reader, sentence);
	}
	step->x = values[0];
	step->y = values[1];
}

static uint16_t read_time(Reader* reader) {
	return (uint16_t)read_number(reader, 0, TIME_MAX,
								 "Times are whole numbers from 0 to 60000.");
}

static void read_state(Reader* reader, InputStep* step) {
	Name state = {0};
	if (peek(reader) == '"') {
		state = read_text(reader);
	} else {
		skip(reader);
	}
	const bool down = state.start != NULL && named(state, "down");
	if (!down && (state.start == NULL || !named(state, "up"))) {
		refuse(reader, "state is down or up.");
	}
	step->kind = down ? INPUT_STEP_DOWN : INPUT_STEP_UP;
}

static unsigned find_field(Name name) {
	for (unsigned i = 0; i < sizeof(FIELDS) / sizeof(FIELDS[0]); i++) {
		if (named(name, FIELDS[i])) {
			return 1U << i;
		}
	}
	return UNKNOWN;
}

static void read_field(Reader* reader, InputStep* step, unsigned field) {
	switch ((Field)field) {
		case PRESS:
		case DOWN:
		case UP:
			read_codes(reader, step);
			break;
		case BUTTON:
			step->buttons = (uint8_t)read_number(
				reader, 1, INPUT_BUTTONS_MAX, "button is a mask from 1 to 7.");
			step->count = 1;
			break;
		case STATE:
			read_state(reader, step);
			break;
		case MOVE:
			read_pair(reader, step, INT16_MIN,
					  "move is [dx,dy] with numbers from -32768 to 32767.");
			break;
		case TO:
			read_pair(reader, step, 0,
					  "to is [x,y] with numbers from 0 to 32767.");
			break;
		case WHEEL:
			step->wheel =
				(int16_t)read_number(reader, INT16_MIN, INT16_MAX,
									 "wheel is a number from -32768 to 32767.");
			break;
		case HOLD:
			step->hold_ms = read_time(reader);
			break;
		case REPEAT:
			step->repeat = (uint16_t)read_number(
				reader, 1, REPEAT_MAX, "repeat is a number from 1 to 1000.");
			break;
		case INTERVAL:
			step->interval_ms = read_time(reader);
			break;
		case OVER:
			step->over_ms = read_time(reader);
			break;
		case UNKNOWN:
			skip(reader);
			break;
	}
}

static void read_step(Reader* reader, InputStep* step) {
	static const char SENTENCE[] =
		"A step has unknown fields or fields that do not go together.";
	*step = (InputStep){.repeat = 1};
	if (!take(reader, '{')) {
		skip(reader);
		refuse(reader, SENTENCE);
		return;
	}
	unsigned seen = 0;
	for (bool first = true; more(reader, '}', &first);) {
		const Name name = read_name(reader);
		if (reader->broken) {
			return;
		}
		const unsigned field = find_field(name);
		seen |= field;
		read_field(reader, step, field);
	}
	if (seen == (BUTTON | STATE)) {
		return;
	}
	for (size_t i = 0; i < sizeof(SHAPES) / sizeof(SHAPES[0]); i++) {
		if ((seen & ~SHAPES[i].allows) == SHAPES[i].needs) {
			step->kind = (uint8_t)SHAPES[i].kind;
			return;
		}
	}
	refuse(reader, SENTENCE);
}

static void read_steps(Reader* reader, InputMessage* message) {
	static const char SENTENCE[] = "do lists 1 to 64 steps.";
	message->count = 0;
	if (!open_list(reader, SENTENCE)) {
		return;
	}
	for (bool first = true; more(reader, ']', &first);) {
		if (message->count == INPUT_STEPS) {
			refuse(reader, SENTENCE);
			message->count--;
		}
		read_step(reader, &message->steps[message->count++]);
	}
	if (message->count == 0) {
		refuse(reader, SENTENCE);
	}
}

static bool read_cancel(Reader* reader) {
	const bool cancel = peek(reader) == 't';
	skip(reader);
	if (!cancel) {
		refuse(reader, "cancel is true.");
	}
	return cancel;
}

static bool read_message(Reader* reader, InputMessage* message) {
	static const char SENTENCE[] = "A message is {id, do} or {cancel}.";
	bool cancel = false;
	bool steps = false;
	bool other = false;
	if (!take(reader, '{')) {
		refuse(reader, SENTENCE);
		return false;
	}
	for (bool first = true; more(reader, '}', &first);) {
		const Name name = read_name(reader);
		if (reader->broken) {
			break;
		}
		if (named(name, "id")) {
			message->id = (uint64_t)read_number(
				reader, 0, WHOLE_MAX, "id is a whole number above 0.");
		} else if (named(name, "do")) {
			steps = true;
			read_steps(reader, message);
		} else if (named(name, "cancel")) {
			cancel = read_cancel(reader);
		} else {
			other = true;
			skip(reader);
		}
	}
	if (cancel && (steps || message->id != 0)) {
		other = true;
	} else if (!cancel && message->id == 0) {
		refuse(reader, "id is a whole number above 0.");
	}
	if (other || cancel == steps) {
		refuse(reader, SENTENCE);
	}
	return cancel;
}

InputRequest input_message_read(InputMessage* message, const char* text,
								size_t length) {
	Reader reader = {.at = text};
	message->id = 0;
	message->count = 0;
	const bool cancel = read_message(&reader, message);
	if (reader.broken ||
		(reader.error == NULL &&
		 (peek(&reader) != '\0' || reader.at != text + length))) {
		reader.error = "The message is not valid JSON.";
	}
	message->error = reader.error;
	return reader.error != NULL ? INPUT_REQUEST_INVALID
		   : cancel             ? INPUT_REQUEST_CANCEL
								: INPUT_REQUEST_STEPS;
}
