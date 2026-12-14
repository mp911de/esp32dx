#include "text-stream.h"

#include <string.h>

#include "cp437.h"

_Static_assert(sizeof(((TextStream*)0)->chunk) >= COLUMNS * 3 + 1,
			   "one UTF-8 row must fit in a chunk");

bool stream_text(TextStream* stream, ServiceTextSink send, void* context) {
	const TextScreen* screen = &stream->screen;
	size_t used = 0;
	for (int y = 0; y < screen->height; y++) {
		const char* row = screen->rows[y];
		size_t length = strlen(row);
		while (length && row[length - 1] == ' ') {
			length--;
		}
		if (used + length * 3 + 1 > sizeof(stream->chunk)) {
			if (!send(context, stream->chunk, used)) {
				return false;
			}
			used = 0;
		}
		used += cp437_to_utf8(row, length, stream->chunk + used,
							  sizeof(stream->chunk) - used - 1);
		stream->chunk[used++] = '\n';
	}
	return !used || send(context, stream->chunk, used);
}
