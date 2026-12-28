#include "roms.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "machine.h"
#ifdef ROMS_MT32
#include "esp_log.h"
#include "mt32.h"
#endif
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

static bool load(const char* label, const char* magic, Rom* rom,
				 Problem* problem) {
	const char* name = rom == &bios ? "SeaBIOS" : "VGA BIOS";
	const esp_partition_t* part = esp_partition_find_first(
		ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
	Header header;
	const void* data = NULL;
	esp_partition_mmap_handle_t mapping = 0;
	if (part == NULL ||
		esp_partition_read(part, 0, &header, sizeof(header)) != ESP_OK ||
		memcmp(header.magic, magic, sizeof(header.magic)) != 0 ||
		header.length == 0 || header.length > part->size - sizeof(header) ||
		esp_partition_mmap(part, sizeof(header), header.length,
						   ESP_PARTITION_MMAP_DATA, &data,
						   &mapping) != ESP_OK) {
		(void)snprintf(problem->reason, sizeof(problem->reason), "%s %s", name,
					   part ? "image invalid" : "partition missing");
		(void)snprintf(problem->details[0], sizeof(problem->details[0]),
					   "%-16s%s", "Partition", label);
		return false;
	}
	const uint32_t crc = esp_rom_crc32_le(0, data, header.length);
	esp_partition_munmap(mapping);
	if (crc != header.crc) {
		(void)snprintf(problem->reason, sizeof(problem->reason),
					   "%s CRC mismatch", name);
		(void)snprintf(problem->details[0], sizeof(problem->details[0]),
					   "%-16s0x%08X", "Expected", (unsigned)header.crc);
		(void)snprintf(problem->details[1], sizeof(problem->details[1]),
					   "%-16s0x%08X", "Found", (unsigned)crc);
		return false;
	}
	*rom = (Rom){.part = part, .header = header};
	return true;
}

#ifdef ROMS_MT32
static void start_synth(void) {
	const esp_partition_t* part = esp_partition_find_first(
		ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "mt32");
	Header header;
	const void* data = NULL;
	esp_partition_mmap_handle_t mapping = 0;
	if (part == NULL ||
		esp_partition_read(part, 0, &header, sizeof(header)) != ESP_OK ||
		memcmp(header.magic, "MT32", sizeof(header.magic)) != 0 ||
		header.length == 0 || header.length > part->size - sizeof(header) ||
		esp_partition_mmap(part, sizeof(header), header.length,
						   ESP_PARTITION_MMAP_DATA, &data,
						   &mapping) != ESP_OK) {
		ESP_LOGW("roms", "MT-32 %s",
				 part ? "image invalid" : "partition missing");
		return;
	}
	if (esp_rom_crc32_le(0, data, header.length) != header.crc ||
		!mt32_open(data, header.length)) {
		esp_partition_munmap(mapping);
		ESP_LOGW("roms", "MT-32 image rejected");
		return;
	}
	ESP_LOGI("roms", "MT-32 ready");
}
#endif

bool roms_start(Problem* problem) {
	if (!load("seabios", "BIOS", &bios, problem) ||
		!load("vgabios", "VGAR", &vga, problem)) {
		return false;
	}
	machine_rom_reader(read_rom, bios.header.length, vga.header.length);
#ifdef ROMS_MT32
	start_synth();
#endif
	return true;
}
