#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static inline uint16_t framebuffer_rgb565(uint32_t rgb) {
	return ((rgb >> 8) & 0xf800U) | ((rgb >> 5) & 0x07e0U) |
		   ((rgb >> 3) & 0x1fU);
}

static inline uint32_t framebuffer_rgb888(uint16_t pixel) {
	const uint32_t r = pixel >> 11;
	const uint32_t g = (pixel >> 5) & 63U;
	const uint32_t b = pixel & 31U;
	return ((r * 255 + 15) / 31 << 16) | ((g * 255 + 31) / 63 << 8) |
		   ((b * 255 + 15) / 31);
}

typedef struct {
	const uint16_t* pixels;
	unsigned int width;
	unsigned int height;
	size_t stride;
	uint32_t number;
	const uint32_t* bands;
	bool vga_graphics;
} FramebufferView;

enum {
	FRAMEBUFFER_INTERVAL_US = 20000,
	FRAMEBUFFER_BANDS = 32,
	FRAMEBUFFER_BAND_LINES = 16
};

typedef void FramebufferListener(void* context);
typedef void FramebufferPainter(void* context);

typedef struct {
	uint16_t* origin;
	ptrdiff_t across;
	ptrdiff_t down;
	unsigned int width;
	unsigned int height;
} FramebufferPanel;

typedef void FramebufferFlush(unsigned int x, unsigned int y,
							  unsigned int width, unsigned int height);

typedef struct {
	unsigned int x;
	unsigned int y;
	unsigned int width;
	unsigned int height;
} FramebufferRect;

typedef FramebufferRect FramebufferOverlay(unsigned int shape, bool paint);

typedef struct {
	const uint8_t* from;
	size_t from_stride;
	const uint16_t* colors;
	uint16_t* to;
	unsigned int width;
	unsigned int height;
	uint32_t bands;
	unsigned int shown_width;
	unsigned int shown_height;
} FramebufferIndexed;

struct Framebuffer;
typedef bool FramebufferConvert(struct Framebuffer* framebuffer,
								const FramebufferIndexed* picture);

typedef void FramebufferMove(struct Framebuffer* framebuffer,
							 FramebufferRect to, int x, int y);

typedef bool FramebufferFillRect(struct Framebuffer* framebuffer,
								 FramebufferRect to, uint16_t pixel);

typedef void FramebufferReadRow(void* context, unsigned int x, unsigned int y,
								unsigned int count, void* pixels);

typedef bool FramebufferBlitRect(struct Framebuffer* framebuffer,
								 FramebufferRect to,
								 FramebufferReadRow* read_row, void* context,
								 bool rgb888);

typedef struct Framebuffer {
	uint16_t* canvas;
	size_t stride;
	FramebufferConvert* convert;
	FramebufferMove* move;
	FramebufferFillRect* fill_rect;
	FramebufferBlitRect* blit_rect;
	FramebufferPanel panel;
	FramebufferFlush* flush;
	FramebufferOverlay* overlay;
	atomic_uint overlay_shape;
	atomic_uint overlay_changes;
	atomic_bool panel_asked;
	atomic_bool panel_granted;
	atomic_uint lease;
	atomic_uint drawn;
	atomic_uint skipped;
	atomic_uint interval_us;
	FramebufferView shown;
	uint32_t bands[FRAMEBUFFER_BANDS];
	FramebufferListener* listener;
	void* listener_context;
	atomic_uint offer;
	FramebufferPainter* painter;
	void* painter_context;
} Framebuffer;

uint32_t framebuffer_bands_of(int top, int bottom);
void framebuffer_init(Framebuffer* framebuffer, uint16_t* canvas,
					  size_t stride);
void framebuffer_listen(Framebuffer* framebuffer, FramebufferListener* listener,
						void* context);
void framebuffer_paint_with(Framebuffer* framebuffer,
							FramebufferPainter* painter, void* context);
bool framebuffer_watched(const Framebuffer* framebuffer);
bool framebuffer_painting(const Framebuffer* framebuffer);
bool framebuffer_withdraw(Framebuffer* framebuffer);
bool framebuffer_settle(Framebuffer* framebuffer);
void framebuffer_offer(Framebuffer* framebuffer);
bool framebuffer_draw_begin(Framebuffer* framebuffer);
bool framebuffer_drawing(const Framebuffer* framebuffer);
void framebuffer_draw_end(Framebuffer* framebuffer, int x, int y, int width,
						  int height);
void framebuffer_draw_end_vga(Framebuffer* framebuffer, int x, int y, int width,
							  int height, bool graphics, uint32_t bands);
bool framebuffer_read_begin(Framebuffer* framebuffer, FramebufferView* view);
bool framebuffer_peek_begin(Framebuffer* framebuffer, FramebufferView* view);
void framebuffer_read_end(Framebuffer* framebuffer);
void framebuffer_panel_ask(Framebuffer* framebuffer);
void framebuffer_panel_release(Framebuffer* framebuffer);
bool framebuffer_panel_asked(const Framebuffer* framebuffer);
void framebuffer_panel_grant(Framebuffer* framebuffer, bool granted);
bool framebuffer_panel_granted(const Framebuffer* framebuffer);
