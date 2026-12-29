#include "allocation.h"
#include "windows-internal.h"

enum { READY_US = 2000000, POLL_US = 2000 };

static bool drawing_ended(const Framebuffer* framebuffer) {
	const uint64_t due = machine_clock_us() + READY_US;
	while (framebuffer_drawing(framebuffer)) {
		if (machine_clock_us() >= due) {
			return false;
		}
		machine_clock_wait(machine_clock_us() + POLL_US);
	}
	return true;
}

static bool take_panel(Framebuffer* framebuffer) {
	const uint64_t due = machine_clock_us() + READY_US;
	framebuffer_panel_release(framebuffer);
	for (int wanted = 0; wanted < 2; wanted++) {
		if (wanted != 0) {
			framebuffer_panel_ask(framebuffer);
		}
		while (framebuffer_panel_granted(framebuffer) != (wanted != 0)) {
			if (machine_clock_us() >= due) {
				framebuffer_panel_release(framebuffer);
				return false;
			}
			machine_clock_wait(machine_clock_us() + POLL_US);
		}
	}
	return true;
}

static bool show(Call* call) {
	enum { VGA_PLANES = 256 * 1024 };
	WindowsDisplay* windows = call->windows;
	const MachineVideo* video = &call->machine->video;
	Framebuffer* framebuffer = video->framebuffer;
	const FramebufferPanel* panel = &framebuffer->panel;
	windows->shown = false;
	windows->cursor.drawn = false;
	windows->bar_drawn = false;
	windows->bar_wanted = false;
	windows->bar_seen = atomic_load(&framebuffer->overlay_changes);
	windows->panel = panel->origin != NULL &&
					 windows->width == (int)panel->width &&
					 windows->height == (int)panel->height;
	if (windows->width <= 0 || windows->height <= 0 ||
		(windows->panel && is_8bpp(windows))) {
		return false;
	}
	(void)framebuffer_withdraw(framebuffer);
	if (!drawing_ended(framebuffer)) {
		return false;
	}
	if (windows->panel) {
		if (!take_panel(framebuffer)) {
			return false;
		}
		windows->cells = panel->origin;
		windows->across = panel->across;
		windows->down = panel->down;
	} else {
		framebuffer_panel_release(framebuffer);
		if (windows->width > (int)framebuffer->stride ||
			windows->height > video->height) {
			return false;
		}
		windows->cells = framebuffer->canvas;
		windows->across = 1;
		windows->down = (ptrdiff_t)framebuffer->stride;
	}
	if (is_8bpp(windows)) {
		const PC* pc = call->machine->pc;
		if (VGA_PLANES + windows->width * windows->height > pc->vga_mem_size) {
			return false;
		}
		windows->cells = pc->vga_mem + VGA_PLANES;
		windows->down = windows->width;
	}
	windows->shown = true;
	const Surface screen = windows_screen(call);
	const Drawing blank = {.target = &screen, .rop = ROP_BLACKNESS};
	const Rect all = surface_rect(&screen);
	windows_draw(call, &blank, &all, 1);
	return true;
}

static void hand_back(Call* call) {
	WindowsDisplay* windows = call->windows;
	windows->cursor.drawn = false;
	windows->bar_drawn = false;
	windows->shown = false;
	windows->changed = false;
	framebuffer_panel_release(call->machine->video.framebuffer);
	call->machine->pc->full_update = 2;
}

static bool fits(const FramebufferPanel* panel, unsigned int width,
				 unsigned int height) {
	const bool turned = panel->origin != NULL && panel->across != 1;
	if (!turned) {
		return true;
	}
	const bool native = width == panel->width && height == panel->height;
	const bool half =
		width * 2U == panel->width && height * 2U == panel->height;
	const bool monitor = width * 3U == height * 4U && width <= panel->width &&
						 height <= panel->height;
	return native || half || monitor;
}

static uint32_t enable(Call* call) {
	enum { INQUIRE = 1, INFORMATION = 0x8000, LOGICAL_PIXELS = 96, SCALE = 24 };
	static const uint16_t SCALES[] = {254, 2540, 100, 1000, 1440};
	WindowsDisplay* windows = call->windows;
	const uint16_t bits = windows_arg_word(call, 4);
	uint16_t height = windows_arg_word(call, 6);
	uint16_t width = windows_arg_word(call, 8);
	if (!fits(&call->machine->video.framebuffer->panel, width, height)) {
		width = 640;
		height = 480;
	}
	const unsigned int style = windows_arg_word(call, 22);
	const Far out = windows_arg_far(call, 24);
	const Depth* depth = windows_depth(bits);
	if (depth == NULL) {
		return 0;
	}
	if (style & INQUIRE) {
		uint16_t info[55] = {
			[0] = 0x030A,
			[1] = 1,
			[2] = (uint16_t)(width * 254U / (LOGICAL_PIXELS * 10)),
			[3] = (uint16_t)(height * 254U / (LOGICAL_PIXELS * 10)),
			[4] = width,
			[5] = height,
			[6] = bits,
			[7] = 1,
			[8] = BASIC_COLORS * (1 + HATCHES),
			[9] = BASIC_COLORS * PEN_STYLES,
			[12] = depth->basic,
			[13] = DEVICE_BYTES,
			[15] = 0x22,
			[16] = 0x08,
			[17] = 0x2004,
			[18] = 1,
			[19] = 0x4699 | depth->raster,
			[20] = 36,
			[21] = 36,
			[22] = 51,
			[23] = 102,
			[44] = LOGICAL_PIXELS,
			[45] = LOGICAL_PIXELS,
			[46] = 4,
			[52] = depth->palette,
			[53] = 20,
			[54] = 18};
		for (size_t i = 0; i < sizeof(SCALES) / sizeof(*SCALES); i++) {
			uint16_t* scale = info + SCALE + i * 4;
			scale[0] = scale[1] = SCALES[i];
			scale[2] = LOGICAL_PIXELS;
			scale[3] = (uint16_t)-LOGICAL_PIXELS;
		}
		windows_far_write(call, out, info, sizeof(info));
		return sizeof(info);
	}
	const uint16_t device[DEVICE_BYTES / 2] = {
		0x2000, width, height, (uint16_t)((uint32_t)width * bits / 8),
		(uint16_t)(bits << 8 | 1)};
	if (!windows_far_write(call, out, device, sizeof(device))) {
		return 0;
	}
	if (style & INFORMATION) {
		return 1;
	}
	windows->cursor = (Cursor){0};
	windows->width = width;
	windows->height = height;
	windows->depth = depth;
	windows_first_palette(windows);
	return show(call);
}

static uint32_t disable(Call* call) {
	hand_back(call);
	return 0xFFFF;
}

static uint32_t switched(Call* call) {
	if (windows_arg_word(call, 4)) {
		show(call);
	} else {
		hand_back(call);
	}
	return 0;
}

static uint32_t inquire(Call* call) {
	static const uint16_t MICKEYS[2] = {1, 2};
	windows_far_write(call, windows_arg_far(call, 4), MICKEYS, sizeof(MICKEYS));
	return sizeof(MICKEYS);
}

static uint32_t control(Call* call) {
	enum { GET_COLOR_TABLE = 5, QUERY_SUPPORT = 8 };
	const unsigned int function = windows_arg_word(call, 12);
	const Far out = windows_arg_far(call, 4);
	uint16_t asked = 0;
	uint32_t rgb = 0;
	if (function != QUERY_SUPPORT && function != GET_COLOR_TABLE) {
		return 0;
	}
	windows_far_read(call, windows_arg_far(call, 8), &asked, sizeof(asked));
	if (function == QUERY_SUPPORT) {
		return asked == QUERY_SUPPORT || asked == GET_COLOR_TABLE;
	}
	return windows_entry(call->windows, asked, &rgb) && !far_is_null(out) &&
		   windows_far_write(call, out, &rgb, sizeof(rgb));
}

typedef uint32_t (*Operation)(Call* call);

static const Operation OPERATIONS[] = {
	[1] = windows_bit_blt,
	[2] = windows_color_info,
	[3] = control,
	[4] = disable,
	[5] = enable,
	[8] = windows_output,
	[9] = windows_pixel,
	[10] = windows_realize_object,
	[11] = windows_str_blt,
	[12] = windows_scan_lr,
	[14] = windows_ext_text_out,
	[15] = windows_get_char_width,
	[17] = windows_fast_border,
	[19] = windows_device_bitmap_bits,
	[21] = windows_dib_to_device,
	[22] = windows_set_palette,
	[23] = windows_get_palette,
	[24] = windows_set_palette_translate,
	[25] = windows_get_palette_translate,
	[26] = windows_update_colors,
	[101] = inquire,
	[102] = windows_set_cursor,
	[103] = windows_move_cursor,
	[200] = windows_enum_obj,
	[201] = switched,
};

static void display_call(void* opaque, uint32_t block) {
	enum { FRAME_OPERATION = 10 };
	Machine* machine = opaque;
	Call call = {.machine = machine,
				 .windows = machine->windows,
				 .cpu = machine->pc->cpu,
				 .frame = {.selector = (uint16_t)(block >> 16),
						   .offset = block & 0xFFFF}};
	uint16_t operation = 0;
	uint8_t reply[8] = {0};
	uint32_t result = 0;
	windows_far_read(&call, far_add(call.frame, FRAME_OPERATION), &operation,
					 sizeof(operation));
	if (operation < sizeof(OPERATIONS) / sizeof(*OPERATIONS) &&
		OPERATIONS[operation] != NULL) {
		result = OPERATIONS[operation](&call);
	}
	if (call.status == STATUS_TOUCH_READ || call.status == STATUS_TOUCH_WRITE) {
		put_word(reply, (unsigned int)call.status);
		put_dword(reply + 2, call.touch.offset);
		put_word(reply + 6, call.touch.selector);
	} else if (call.status == STATUS_DONE) {
		windows_cursor_show(&call);
		put_dword(reply + 2, result);
	}
	call.status = STATUS_DONE;
	windows_far_write(&call, call.frame, reply, sizeof(reply));
}

void windows_display_attach(Machine* machine) {
	machine->windows = machine_calloc(1, sizeof(*machine->windows));
	machine->windows->depth = windows_depth(4);
	machine->pc->display_call_data = machine;
	machine->pc->display_call = display_call;
}

void windows_display_reset(Machine* machine) {
	framebuffer_panel_release(machine->video.framebuffer);
	*machine->windows = (WindowsDisplay){.depth = windows_depth(4)};
}

bool windows_display_shown(const Machine* machine) {
	return machine->windows->shown;
}

static bool take_changes(WindowsDisplay* windows, Rect* change) {
	if (!windows->changed) {
		return false;
	}
	*change = windows->change;
	windows->changed = false;
	return true;
}

static void overlay(Machine* machine) {
	Call call = {.machine = machine,
				 .windows = machine->windows,
				 .cpu = machine->pc->cpu};
	windows_bar_sync(&call);
	windows_cursor_show(&call);
}

static void render(const Machine* machine, Rect change) {
	const WindowsDisplay* windows = machine->windows;
	const Framebuffer* framebuffer = machine->video.framebuffer;
	if (!is_8bpp(windows)) {
		return;
	}
	for (int line = change.top; line < change.bottom; line++) {
		const uint8_t* from =
			(const uint8_t*)windows->cells + line * windows->down;
		uint16_t* to = framebuffer->canvas + (size_t)line * framebuffer->stride;
		for (int i = change.left; i < change.right; i++) {
			to[i] = windows->ready[from[i]];
		}
	}
}

static bool convert(const Machine* machine, Rect change) {
	const WindowsDisplay* windows = machine->windows;
	Framebuffer* framebuffer = machine->video.framebuffer;
	if (framebuffer->convert == NULL || !is_8bpp(windows) ||
		change.right <= change.left || change.bottom <= change.top) {
		return false;
	}
	const FramebufferIndexed picture = {
		.from = (const uint8_t*)windows->cells + change.top * windows->down +
				change.left,
		.from_stride = (size_t)windows->down,
		.colors = windows->ready,
		.to = framebuffer->canvas + (size_t)change.top * framebuffer->stride +
			  change.left,
		.width = (unsigned int)(change.right - change.left),
		.height = (unsigned int)(change.bottom - change.top),
		.bands = framebuffer_bands_of(change.top, change.bottom),
		.shown_width = (unsigned int)windows->width,
		.shown_height = (unsigned int)windows->height};
	return framebuffer->convert(framebuffer, &picture);
}

bool windows_display_publish(Machine* machine) {
	WindowsDisplay* windows = machine->windows;
	Framebuffer* framebuffer = machine->video.framebuffer;
	const uint64_t now = machine_clock_us();
	Rect change = {0};
	if (now - machine->video.drawn_us <
		atomic_load(&framebuffer->interval_us)) {
		return false;
	}
	if (windows->panel) {
		if (!framebuffer_panel_asked(framebuffer)) {
			return false;
		}
		if (framebuffer->shown.pixels != NULL &&
			framebuffer_draw_begin(framebuffer)) {
			framebuffer_draw_end(framebuffer, 0, 0, 0, 0);
		}
		overlay(machine);
		if (!take_changes(windows, &change)) {
			return false;
		}
		framebuffer->flush((unsigned int)change.left, (unsigned int)change.top,
						   (unsigned int)(change.right - change.left),
						   (unsigned int)(change.bottom - change.top));
		machine->video.drawn_us = now;
		return true;
	}
	overlay(machine);
	if (!windows->changed || !framebuffer_draw_begin(framebuffer)) {
		return false;
	}
	take_changes(windows, &change);
	machine->video.drawn_us = now;
	if (convert(machine, change)) {
		return true;
	}
	render(machine, change);
	framebuffer_draw_end_vga(framebuffer, 0, 0, windows->width, windows->height,
							 false,
							 framebuffer_bands_of(change.top, change.bottom));
	return true;
}
