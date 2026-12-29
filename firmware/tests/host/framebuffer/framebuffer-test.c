#include "framebuffer.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition)                                                    \
	do {                                                                    \
		if (!(condition)) {                                                 \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
			exit(1);                                                        \
		}                                                                   \
	} while (0)

static Framebuffer framebuffer;
static uint16_t canvas[4];
static unsigned int paintings;

static void paint(void* context) {
	(void)context;
	CHECK(framebuffer_painting(&framebuffer));
	CHECK(framebuffer_drawing(&framebuffer));
	CHECK(!framebuffer_withdraw(&framebuffer));
	paintings++;
}

static void published(void* context) { (void)context; }

static void publish(uint32_t bands) {
	framebuffer_draw_end_vga(&framebuffer, 0, 0, 2, 2, true, bands);
}

static uint32_t shown(bool begun, const FramebufferView* view) {
	CHECK(begun);
	framebuffer_read_end(&framebuffer);
	return view->number;
}

int main(void) {
	FramebufferView view;
	FramebufferView other;
	framebuffer_init(&framebuffer, canvas, 2);
	framebuffer_paint_with(&framebuffer, paint, NULL);
	CHECK(!framebuffer_watched(&framebuffer));
	framebuffer_listen(&framebuffer, published, NULL);
	CHECK(framebuffer_watched(&framebuffer));
	CHECK(framebuffer_draw_begin(&framebuffer));
	publish(UINT32_MAX);

	framebuffer_offer(&framebuffer);
	CHECK(shown(framebuffer_peek_begin(&framebuffer, &other), &other) == 1);
	CHECK(paintings == 0);

	CHECK(framebuffer_withdraw(&framebuffer));
	CHECK(shown(framebuffer_read_begin(&framebuffer, &view), &view) == 1);
	CHECK(paintings == 0);

	framebuffer_offer(&framebuffer);
	CHECK(framebuffer_peek_begin(&framebuffer, &other));
	CHECK(shown(framebuffer_read_begin(&framebuffer, &view), &view) == 1);
	CHECK(paintings == 0);
	framebuffer_read_end(&framebuffer);

	CHECK(!framebuffer_read_begin(&framebuffer, &view));
	CHECK(paintings == 1);
	CHECK(!framebuffer_painting(&framebuffer));
	CHECK(!framebuffer_drawing(&framebuffer));
	CHECK(!framebuffer_withdraw(&framebuffer));
	CHECK(!framebuffer_peek_begin(&framebuffer, &other));

	CHECK(framebuffer_settle(&framebuffer));
	CHECK(!framebuffer_settle(&framebuffer));
	publish(2);
	CHECK(shown(framebuffer_read_begin(&framebuffer, &view), &view) == 2);
	CHECK(view.bands[0] == 1 && view.bands[1] == 2);
	CHECK(paintings == 1);

	framebuffer_offer(&framebuffer);
	CHECK(!framebuffer_read_begin(&framebuffer, &view));
	CHECK(framebuffer_draw_begin(&framebuffer));
	CHECK(framebuffer_drawing(&framebuffer));
	publish(UINT32_MAX);
	CHECK(shown(framebuffer_peek_begin(&framebuffer, &other), &other) == 3);
	return 0;
}
