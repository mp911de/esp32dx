#include <stdbool.h>

#include "internal.h"

static unsigned bits(struct cle_stream* s, unsigned count) {
	unsigned value = 0;
	while (count--) {
		if (s->state == CLE_REFILL) {
			unsigned low = cle_word(s);
			cle_load(s, low | (uint32_t)cle_word(s) << 16, 32);
		}
		value = value << 1 | cle_high_bit(s, 32);
	}
	return value;
}

static unsigned long_match(struct cle_stream* s) {
	for (unsigned length = 3; length < 7; length++) {
		if (bits(s, 1)) {
			return length;
		}
	}
	return bits(s, 1) ? cle_byte(s) + 15 : bits(s, 3) + 7;
}

static enum cle_token next_token(struct cle_stream* s) {
	return bits(s, 1) ? CLE_MATCH : CLE_LITERAL;
}

static enum cle_token read_match(struct cle_stream* s, unsigned low,
								 unsigned* distance, unsigned* length) {
	*distance = low;
	*length = 2;
	if (bits(s, 1)) {
		unsigned width = bits(s, 1) ? bits(s, 1) ? 4 : 2 : 0;
		*distance = (bits(s, width) << 8 | low) + 1;
		*length = long_match(s);
	} else if (bits(s, 1)) {
		*distance = (bits(s, 3) << 8 | low) + 1;
	} else if (!low) {
		return CLE_END;
	}
	return CLE_MATCH;
}

bool cle_pmw1_unpack(const uint8_t* in, size_t size, uint8_t* out,
					 size_t room) {
	struct cle_stream s = {.data = in, .size = size};
	size_t made = 0;
	for (enum cle_token token = CLE_LITERAL; !cle_truncated(&s);
		 token = next_token(&s)) {
		unsigned low = cle_byte(&s), distance = 0, length = 0;
		if (token == CLE_MATCH) {
			token = read_match(&s, low, &distance, &length);
		}
		switch (token) {
			case CLE_LITERAL:
				if (cle_truncated(&s) || made == room) {
					return false;
				}
				out[made++] = (uint8_t)low;
				break;
			case CLE_MATCH:
				if (distance > made || length > room - made) {
					return false;
				}
				for (; length; length--, made++) {
					out[made] = out[made - distance];
				}
				break;
			case CLE_CONTROL:
				break;
			case CLE_END:
				return !cle_truncated(&s) && made == room;
		}
	}
	return false;
}
