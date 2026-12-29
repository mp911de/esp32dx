#include "machine-internal.h"
#include "vga-text.h"

_Static_assert(VGA_BAND_LINES == FRAMEBUFFER_BAND_LINES,
			   "the VGA and the framebuffer count the same bands");

void video_retrace(void* opaque) {
	Machine* machine = opaque;
	machine->video.redraw_pending = true;
}

static void publish_framebuffer(Machine* machine, MachinePicture shown) {
	framebuffer_draw_end_vga(machine->video.framebuffer, shown.x, shown.y,
							 shown.width, shown.height, shown.graphics,
							 vga_drawn_bands(machine->pc->vga));
}

static void paint_offered(void* context) {
	Machine* machine = context;
	PC* pc = machine->pc;
	vga_paint(pc->vga, pc->redraw, pc->redraw_data);
}

static void publish_painted(Machine* machine) {
	PC* pc = machine->pc;
	if (vga_spoiled(pc->vga)) {
		const uint64_t drawing = machine_clock_us();
		if (vga_offers(pc->vga)) {
			vga_take(pc->vga, false);
			vga_paint(pc->vga, pc->redraw, pc->redraw_data);
		} else {
			vga_refresh(pc->vga, pc->redraw, pc->redraw_data, true);
		}
		machine->video.offered = machine_picture(machine);
#ifndef MACHINE_TIME_FROM_STEPS
		cpu_stood_still(&machine->cpu, drawing);
#endif
	}
	publish_framebuffer(machine, machine->video.offered);
}

void video_init(Machine* machine, const MachineConfig* config,
				uint16_t* pixels) {
	machine->video.width = config->hardware.width;
	machine->video.height = config->hardware.height;
	machine->video.framebuffer = config->framebuffer;
	if (machine->video.framebuffer == NULL) {
		machine->video.framebuffer = &machine->video.own_framebuffer;
		framebuffer_init(machine->video.framebuffer, pixels,
						 (size_t)machine->video.width);
	}
	framebuffer_paint_with(machine->video.framebuffer, paint_offered, machine);
}

bool machine_redraw_pending(const Machine* machine) {
	return machine->video.redraw_pending;
}

bool machine_draw(Machine* machine) {
	if (windows_display_shown(machine)) {
		return windows_display_publish(machine);
	}
	if (framebuffer_settle(machine->video.framebuffer)) {
		publish_painted(machine);
		return true;
	}
#ifndef MACHINE_TIME_FROM_STEPS
	if (cpu_is_far_behind(&machine->cpu)) {
		return false;
	}
#endif
	const uint64_t drawing = machine_clock_us();
	if (!machine->video.redraw_pending ||
		drawing - machine->video.drawn_us <
			atomic_load(&machine->video.framebuffer->interval_us) ||
		framebuffer_painting(machine->video.framebuffer)) {
		return false;
	}
	PC* pc = machine->pc;
	if (!pc->full_update && !vga_changed(pc->vga)) {
		machine->video.redraw_pending = false;
		return false;
	}
	const bool offered =
		framebuffer_watched(machine->video.framebuffer) && vga_offers(pc->vga);
	if (!(offered ? framebuffer_withdraw(machine->video.framebuffer)
				  : framebuffer_draw_begin(machine->video.framebuffer))) {
		return false;
	}
	machine->video.drawn_us = drawing;
	if (offered) {
		vga_take(pc->vga, pc->full_update != 0);
	} else {
		vga_refresh(pc->vga, pc->redraw, pc->redraw_data, pc->full_update != 0);
	}
	if (pc->full_update == 2) {
		pc->full_update = 0;
	}
	machine->video.redraw_pending = false;
	const MachinePicture shown = machine_picture(machine);
	if (offered) {
		machine->video.offered = shown;
		framebuffer_offer(machine->video.framebuffer);
		return true;
	}
	publish_framebuffer(machine, shown);
#ifndef MACHINE_TIME_FROM_STEPS
	cpu_stood_still(&machine->cpu, drawing);
#endif
	return true;
}

void machine_capture_text(Machine* machine, struct TextScreen* screen) {
	capture_text(machine->pc, machine->video.width, machine->video.height,
				 screen);
}

Framebuffer* machine_framebuffer(Machine* machine) {
	return machine->video.framebuffer;
}

static unsigned int picture_register(VGAState* vga, unsigned int port,
									 unsigned int index) {
	unsigned int saved = vga_ioport_read(vga, port);
	vga_ioport_write(vga, port, index);
	unsigned int value = vga_ioport_read(vga, port + 1);
	vga_ioport_write(vga, port, saved);
	return value;
}

MachinePicture machine_picture(const Machine* machine) {
	VGAState* vga = machine->pc->vga;
	unsigned int port = vga_ioport_read(vga, 0x3cc) & 1 ? 0x3d4 : 0x3b4;
	unsigned int horizontal = picture_register(vga, port, 1) + 1;
	unsigned int overflow = picture_register(vga, port, 7);
	unsigned int vertical = picture_register(vga, port, 0x12) |
							((overflow & 2) << 7) | ((overflow & 0x40) << 3);
	unsigned int sequencer = picture_register(vga, 0x3c4, 1);
	unsigned int graphics = picture_register(vga, 0x3ce, 6) & 1;
	unsigned int width = horizontal * 8;
	unsigned int height = vertical + 1;
	if (graphics) {
		const unsigned int shift = (picture_register(vga, 0x3ce, 5) >> 5) & 3;
		const unsigned int scan = picture_register(vga, port, 9);
		const bool lines_twice = (scan & 0x81) != 0;
		if (shift < 2 && (sequencer & 8)) {
			width *= lines_twice ? 1 : 2;
			height /= lines_twice ? 2 : 1;
		} else if (shift >= 2 && lines_twice) {
			width /= 2;
			height /= 2;
		}
	} else {
		width = horizontal * ((sequencer & 1) ? 8U : 9U);
		if (sequencer & 8) {
			width *= 2;
		}
	}
	int w = (int)width;
	int h = (int)height;
	if (graphics) {
		w = w < machine->video.width ? w : machine->video.width;
		h = h < machine->video.height ? h : machine->video.height;
	} else if (w > machine->video.width || h > machine->video.height) {
		return (MachinePicture){.stride = machine->video.width};
	}
	return (MachinePicture){.x = (machine->video.width - w) / 2,
							.y = (machine->video.height - h) / 2,
							.width = w,
							.height = h,
							.stride = machine->video.width,
							.graphics = graphics != 0};
}
