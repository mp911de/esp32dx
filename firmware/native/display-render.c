#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "level-bar.h"

static void fail(const char* message) {
	fprintf(stderr, "display-render: %s\n", message);
	exit(1);
}

static unsigned int number(const char* text) {
	char* end;
	errno = 0;
	unsigned long value = strtoul(text, &end, 10);
	if (errno || !*text || *end || value > 4096) {
		fail("invalid geometry");
	}
	return (unsigned int)value;
}

static uint16_t* load(const char* path, DisplaySize* size) {
	FILE* input = fopen(path, "rb");
	unsigned int maximum = 0;
	if (!input ||
		fscanf(input, "P6\n%u %u\n%u", &size->width, &size->height, &maximum) !=
			3 ||
		maximum != 255 || !size->width || !size->height || size->width > 4096 ||
		size->height > 4096 || fgetc(input) != '\n') {
		fail("invalid source PPM");
	}
	uint16_t* pixels =
		malloc((size_t)size->width * size->height * sizeof(*pixels));
	if (!pixels) {
		fail("source allocation");
	}
	for (size_t i = 0; i < (size_t)size->width * size->height; i++) {
		unsigned char rgb[3];
		if (fread(rgb, 1, sizeof(rgb), input) != sizeof(rgb)) {
			fail("truncated source PPM");
		}
		pixels[i] = framebuffer_rgb565((uint32_t)rgb[0] << 16 |
									   (uint32_t)rgb[1] << 8 | rgb[2]);
	}
	if (fgetc(input) != EOF || fclose(input)) {
		fail("source PPM size");
	}
	return pixels;
}

static uint16_t* geometry(DisplaySize size) {
	uint16_t* pixels =
		malloc((size_t)size.width * size.height * sizeof(*pixels));
	if (!pixels) {
		fail("geometry allocation");
	}
	for (unsigned int y = 0; y < size.height; y++) {
		for (unsigned int x = 0; x < size.width; x++) {
			uint32_t colour = ((x / 8 + y / 8) & 1U) ? 0x606060 : 0x202020;
			if (x == 0 || y == 0 || x + 1 == size.width ||
				y + 1 == size.height || x == size.width / 2 ||
				y == size.height / 2) {
				colour = 0xffffff;
			}
			if (x < 32 && y < 32) {
				colour = 0xff0000;
			} else if (x + 32 >= size.width && y < 32) {
				colour = 0x00ff00;
			} else if (x < 32 && y + 32 >= size.height) {
				colour = 0x0000ff;
			} else if (x + 32 >= size.width && y + 32 >= size.height) {
				colour = 0xffff00;
			}
			if (x >= 40 && x < 104 && y >= 8 && y < 24) {
				colour = (x & 1U) ? 0xffffff : 0;
			}
			pixels[(size_t)y * size.width + x] = framebuffer_rgb565(colour);
		}
	}
	return pixels;
}

static void save(const char* path, const uint16_t* pixels, DisplaySize size) {
	FILE* output = fopen(path, "wb");
	if (!output ||
		fprintf(output, "P6\n%u %u\n255\n", size.width, size.height) < 0) {
		fail("open output PPM");
	}
	for (size_t i = 0; i < (size_t)size.width * size.height; i++) {
		unsigned int red = pixels[i] >> 11;
		unsigned int green = (pixels[i] >> 5) & 63U;
		unsigned int blue = pixels[i] & 31U;
		unsigned char rgb[] = {(unsigned char)(red * 8 + red / 4),
							   (unsigned char)(green * 4 + green / 16),
							   (unsigned char)(blue * 8 + blue / 4)};
		if (fwrite(rgb, 1, sizeof(rgb), output) != sizeof(rgb)) {
			fail("write output PPM");
		}
	}
	if (fclose(output)) {
		fail("close output PPM");
	}
	size_t length = strlen(path) + sizeof(".rgb565");
	char* raw_path = malloc(length);
	if (!raw_path) {
		fail("output path allocation");
	}
	(void)snprintf(raw_path, length, "%s.rgb565", path);
	output = fopen(raw_path, "wb");
	if (!output) {
		fail("open RGB565 output");
	}
	for (size_t i = 0; i < (size_t)size.width * size.height; i++) {
		unsigned char bytes[] = {(unsigned char)pixels[i],
								 (unsigned char)(pixels[i] >> 8)};
		if (fwrite(bytes, 1, sizeof(bytes), output) != sizeof(bytes)) {
			fail("write RGB565 output");
		}
	}
	if (fclose(output)) {
		fail("close RGB565 output");
	}
	free(raw_path);
}

static LevelBar level_bar(const char* kind, const char* level) {
	const bool brightness = strcmp(kind, "brightness") == 0;
	const bool muted = strcmp(kind, "muted") == 0;
	if (!brightness && !muted && strcmp(kind, "volume") != 0) {
		fail("level bar is none of brightness, volume, muted");
	}
	return (LevelBar){
		.kind = brightness ? LEVEL_BAR_BRIGHTNESS : LEVEL_BAR_VOLUME,
		.level = number(level),
		.muted = muted};
}

int main(int argc, char** argv) {
	if (argc != 10 && argc != 12) {
		fail(
			"usage: display-render INPUT|- X Y WIDTH HEIGHT OUTPUT_WIDTH "
			"OUTPUT_HEIGHT ROTATION OUTPUT.ppm [brightness|volume|muted "
			"LEVEL]");
	}
	unsigned int x = number(argv[2]);
	unsigned int y = number(argv[3]);
	DisplaySize picture = {number(argv[4]), number(argv[5])};
	DisplaySize output = {number(argv[6]), number(argv[7])};
	DisplayRotation rotation = (DisplayRotation)number(argv[8]);
	const char* path = argv[9];
	DisplaySize source_size = picture;
	uint16_t* source =
		strcmp(argv[1], "-") ? load(argv[1], &source_size) : geometry(picture);
	if (x > source_size.width || picture.width > source_size.width - x ||
		y > source_size.height || picture.height > source_size.height - y) {
		fail("picture rectangle outside source canvas");
	}
	DisplayPlacement placement;
	if (!display_place(picture, output, rotation, &placement)) {
		fail("picture does not fit output");
	}
	uint16_t* destination =
		malloc((size_t)output.width * output.height * sizeof(*destination));
	if (!destination ||
		!display_blit_rgb565(&placement,
							 source + (size_t)y * source_size.width + x,
							 source_size.width, destination, output.width)) {
		fail("reference blit");
	}
	if (argc == 12) {
		const LevelBar bar = level_bar(argv[10], argv[11]);
		if (level_bar_draw(&bar, destination, output, rotation).count == 0) {
			fail("level bar does not fit output");
		}
	}
	save(path, destination, output);
	printf(
		"%s: source=%ux%u canvas=%ux%u crop=%u,%u output=%ux%u rotation=%u "
		"scale=%u/16x%u/16 rectangle=%u,%u,%u,%u bars=%u,%u,%u,%u RGB565\n",
		path, picture.width, picture.height, source_size.width,
		source_size.height, x, y, output.width, output.height,
		(unsigned int)rotation, placement.scale_x, placement.scale_y,
		placement.x, placement.y, placement.width, placement.height,
		placement.x, output.width - placement.width - placement.x, placement.y,
		output.height - placement.height - placement.y);
	free(destination);
	free(source);
	return 0;
}
