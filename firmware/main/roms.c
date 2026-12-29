#include "roms.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "machine.h"
#include "service.h"

typedef struct {
	char magic[4];
	uint32_t length;
	uint32_t crc;
} Header;

typedef struct {
	const esp_partition_t* part;
	Header header;
} Rom;

static Rom bios;
static Rom vga;

static bool read_rom(const char* file, void* destination, size_t length) {
	const Rom* rom = strcmp(file, ":bios") == 0 ? &bios : &vga;
	return length == rom->header.length &&
		   esp_partition_read(rom->part, sizeof(Header), destination, length) ==
			   ESP_OK &&
		   esp_rom_crc32_le(0, destination, length) == rom->header.crc;
}

static bool map_image(const char* label, const char* magic, const char* name,
					  Rom* rom, RomImage* image, Problem* problem) {
	const esp_partition_t* part = esp_partition_find_first(
		ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
	Header header;
	if (part == NULL ||
		esp_partition_read(part, 0, &header, sizeof(header)) != ESP_OK ||
		memcmp(header.magic, magic, sizeof(header.magic)) != 0 ||
		header.length == 0 || header.length > part->size - sizeof(header) ||
		esp_partition_mmap(part, sizeof(header), header.length,
						   ESP_PARTITION_MMAP_DATA, &image->data,
						   &image->mapping) != ESP_OK) {
		(void)snprintf(problem->reason, sizeof(problem->reason), "%s %s", name,
					   part ? "image invalid" : "partition missing");
		(void)snprintf(problem->details[0], sizeof(problem->details[0]),
					   "%-16s%s", "Partition", label);
		return false;
	}
	const uint32_t crc = esp_rom_crc32_le(0, image->data, header.length);
	if (crc != header.crc) {
		esp_partition_munmap(image->mapping);
		(void)snprintf(problem->reason, sizeof(problem->reason),
					   "%s CRC mismatch", name);
		(void)snprintf(problem->details[0], sizeof(problem->details[0]),
					   "%-16s0x%08X", "Expected", (unsigned)header.crc);
		(void)snprintf(problem->details[1], sizeof(problem->details[1]),
					   "%-16s0x%08X", "Found", (unsigned)crc);
		return false;
	}
	image->length = header.length;
	*rom = (Rom){.part = part, .header = header};
	return true;
}

static bool load(const char* label, const char* magic, Rom* rom,
				 Problem* problem) {
	RomImage image;
	if (!map_image(label, magic, rom == &bios ? "SeaBIOS" : "VGA BIOS", rom,
				   &image, problem)) {
		return false;
	}
	esp_partition_munmap(image.mapping);
	return true;
}

bool roms_mt32(RomImage* image, Problem* problem) {
	Rom rom;
	return map_image("mt32", "MT32", "MT-32", &rom, image, problem);
}

bool roms_start(Problem* problem) {
	if (!load("seabios", "BIOS", &bios, problem) ||
		!load("vgabios", "VGAR", &vga, problem)) {
		return false;
	}
	machine_rom_reader(read_rom, bios.header.length, vga.header.length);
	return true;
}
