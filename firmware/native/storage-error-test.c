#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"
#include "storage-io.h"

#undef fread
#undef fwrite

enum {
	WIDTH = 720,
	HEIGHT = 480,
	SECTOR = 512,
	SECTORS = 2048,
	ERROR_STATUS = 0x01,
	DATA_STATUS = 0x08,
	ABORTED = 0x04,
	READ_SECTORS = 0x20,
	WRITE_SECTORS = 0x30,
	READ_MULTIPLE = 0xc4,
	WRITE_MULTIPLE = 0xc5,
	SET_MULTIPLE = 0xc6,
	PACKET = 0xa0
};

static bool sticky;
static unsigned read_faults;
static unsigned write_faults;
static unsigned reads;
static unsigned stops;
static unsigned stopped_writing;
static unsigned failed_checks;

size_t storage_test_fread(void* data, size_t size, size_t count, FILE* file);
size_t storage_test_fwrite(const void* data, size_t size, size_t count,
						   FILE* file);
int storage_test_ferror(FILE* file);
void storage_test_clearerr(FILE* file);

static bool hit(unsigned* faults) {
	if (!sticky && *faults > 0) {
		(*faults)--;
		sticky = true;
	}
	return sticky;
}

size_t storage_test_fread(void* data, size_t size, size_t count, FILE* file) {
	reads++;
	return hit(&read_faults) ? 0 : fread(data, size, count, file);
}

size_t storage_test_fwrite(const void* data, size_t size, size_t count,
						   FILE* file) {
	return hit(&write_faults) ? 0 : fwrite(data, size, count, file);
}

int storage_test_ferror(FILE* file) { return sticky || ferror(file); }

void storage_test_clearerr(FILE* file) {
	sticky = false;
	clearerr(file);
}

static void check(bool valid, const char* claim) {
	(void)printf("%s %s\n", valid ? "ok  " : "FAIL", claim);
	failed_checks += !valid;
}

static void need(bool valid, const char* step) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL storage error: %s\n", step);
		exit(1);
	}
}

static void redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static void stop(void* context, int writing) {
	(void)context;
	stops++;
	stopped_writing += writing != 0;
}

static unsigned char content(uint32_t sector, size_t byte, unsigned salt) {
	return (unsigned char)(byte * 5 + sector * 37 + salt);
}

static void command(IDEIFState* ide, unsigned code, uint32_t sector,
					unsigned count) {
	ide_ioport_write(ide, 6, 0xe0 | (sector >> 24 & 15));
	ide_ioport_write(ide, 2, count);
	ide_ioport_write(ide, 3, sector & 255);
	ide_ioport_write(ide, 4, sector >> 8 & 255);
	ide_ioport_write(ide, 5, sector >> 16 & 255);
	ide_ioport_write(ide, 7, code);
}

static bool refused(IDEIFState* ide) {
	const unsigned status = ide_ioport_read(ide, 7);
	return (status & ERROR_STATUS) != 0 && (status & DATA_STATUS) == 0 &&
		   (ide_ioport_read(ide, 1) & ABORTED) != 0;
}

static bool drain(IDEIFState* ide, uint32_t sector, unsigned count,
				  unsigned salt) {
	bool right = true;
	for (unsigned index = 0; index < count * SECTOR / 2; index++) {
		if (index % (SECTOR / 2) == 0 &&
			(ide_ioport_read(ide, 7) & (DATA_STATUS | ERROR_STATUS)) !=
				DATA_STATUS) {
			return false;
		}
		const uint32_t word = ide_data_readw(ide);
		const uint32_t at = sector + index * 2 / SECTOR;
		const size_t byte = index * 2 % SECTOR;
		right = right && (word & 255) == content(at, byte, salt) &&
				(word >> 8 & 255) == content(at, byte + 1, salt);
	}
	return right;
}

static void fill(IDEIFState* ide, uint32_t sector, unsigned count,
				 unsigned salt) {
	for (unsigned index = 0; index < count * SECTOR / 2; index++) {
		const uint32_t at = sector + index * 2 / SECTOR;
		const size_t byte = index * 2 % SECTOR;
		ide_data_writew(ide, (uint32_t)content(at, byte, salt) |
								 (uint32_t)content(at, byte + 1, salt) << 8);
	}
}

static bool reading(IDEIFState* ide, unsigned code, uint32_t sector,
					unsigned count, unsigned salt) {
	command(ide, code, sector, count);
	return drain(ide, sector, count, salt);
}

static void card_works(void) {
	read_faults = 0;
	write_faults = 0;
	sticky = false;
}

static void transient(IDEIFState* ide) {
	read_faults = 1;
	check(reading(ide, READ_SECTORS, 100, 4, 0),
		  "one failed read: the Guest gets the right data");
	const StorageErrors errors = storage_errors();
	check(errors.retries == 1 && errors.saved_reads == 1 &&
			  errors.failures == 0,
		  "one failed read counts as one retry and one saved read");
	check(stops == 0, "one failed read does not stop the Guest");
	card_works();
}

static void exhausted(IDEIFState* ide, unsigned code, const char* claim) {
	const unsigned before = stops;
	read_faults = 3;
	command(ide, code, 200, 8);
	check(refused(ide) && stops == before + 1, claim);
	const unsigned done = reads;
	for (unsigned index = 0; index < SECTOR; index++) {
		(void)ide_data_readw(ide);
	}
	check(reads == done, "reading on does not start the failed read again");
	check(reading(ide, code, 200, 8, 0), "the next command reads right data");
	card_works();
}

static void later_block(IDEIFState* ide) {
	const unsigned before = stops;
	bool right = true;
	command(ide, READ_SECTORS, 600, 200);
	for (uint32_t sector = 600; sector < 800 && !refused(ide); sector++) {
		read_faults = 3;
		right = drain(ide, sector, 1, 0) && right;
	}
	check(right && refused(ide) && stops == before + 1,
		  "a failure inside a long read ends it after right data only");
	card_works();
}

static void write_failure(IDEIFState* ide, unsigned code, const char* claim) {
	const unsigned before = stopped_writing;
	write_faults = 3;
	command(ide, code, 400, 8);
	fill(ide, 400, code == WRITE_MULTIPLE ? 8 : 1, 9);
	check(refused(ide) && stopped_writing == before + 1, claim);
	card_works();
	check(reading(ide, READ_SECTORS, 400, 8, 0),
		  "the sectors of a failed write keep their data");
}

static void beyond(IDEIFState* ide, const char* path) {
	const unsigned before = stops;
	command(ide, READ_SECTORS, SECTORS + 8, 1);
	check(refused(ide), "a read behind the end of the image is refused");
	command(ide, WRITE_SECTORS, SECTORS + 8, 1);
	fill(ide, SECTORS + 8, 1, 9);
	struct stat details;
	check(refused(ide) && stat(path, &details) == 0 &&
			  details.st_size == (off_t)SECTORS * SECTOR,
		  "a write behind the end is refused and the image keeps its size");
	check(stops == before, "an access behind the end does not stop the Guest");
}

static unsigned read_disc(IDEIFState* ide) {
	const unsigned char request[12] = {0x28, 0, 0, 0, 0, 4, 0, 0, 1};
	ide_ioport_write(ide, 6, 0xa0);
	ide_ioport_write(ide, 1, 0);
	ide_ioport_write(ide, 4, 0xff);
	ide_ioport_write(ide, 5, 0xff);
	ide_ioport_write(ide, 7, PACKET);
	for (size_t word = 0; word < 6; word++) {
		ide_data_writew(ide, (uint32_t)(request[word * 2] |
										request[word * 2 + 1] << 8));
	}
	return ide_ioport_read(ide, 7);
}

static void disc(IDEIFState* ide) {
	const unsigned before = stops;
	(void)read_disc(ide);
	check((read_disc(ide) & (ERROR_STATUS | DATA_STATUS)) == DATA_STATUS,
		  "the CD-ROM reads");
	read_faults = 3;
	check((read_disc(ide) & ERROR_STATUS) != 0 && stops == before,
		  "a failed CD-ROM read is a drive error and does not stop the Guest");
	card_works();
}

static void create(const char* path) {
	FILE* file = fopen(path, "w+b");
	need(file != NULL, "create the image");
	for (uint32_t sector = 0; sector < SECTORS; sector++) {
		unsigned char data[SECTOR];
		for (size_t byte = 0; byte < SECTOR; byte++) {
			data[byte] = content(sector, byte, 0);
		}
		need(storage_fwrite(data, 1, SECTOR, file) == SECTOR, "fill the image");
	}
	need(fclose(file) == 0, "close the image");
}

int main(int argc, char** argv) {
	need(argc == 4, "usage: storage-error-test BIOS VGA_BIOS WORK_DIRECTORY");
	char disk[1024];
	char iso[1024];
	(void)snprintf(disk, sizeof(disk), "%s/disk.img", argv[3]);
	(void)snprintf(iso, sizeof(iso), "%s/disc.iso", argv[3]);
	create(disk);
	create(iso);
	uint16_t* pixels = calloc((size_t)WIDTH * HEIGHT, sizeof(*pixels));
	need(pixels != NULL, "allocate the framebuffer");
	const MachineConfig config = {.hardware = {.mem_size = 4 * 1024 * 1024,
											   .vga_mem_size = 2 * 1024 * 1024,
											   .width = WIDTH,
											   .height = HEIGHT,
											   .cpu_gen = 3,
											   .bios = argv[1],
											   .vga_bios = argv[2],
											   .cdrom = iso},
								  .boot = {.disk = disk}};
	Machine* machine = machine_new(&config, redraw, NULL, pixels);
	need(machine != NULL, "start the machine");
	IDEIFState* ide = machine_pc(machine)->ide;
	ide_watch_disk_error(ide, stop, NULL);
	command(ide, SET_MULTIPLE, 0, 8);
	transient(ide);
	exhausted(ide, READ_SECTORS,
			  "three failed reads end READ SECTORS with an error");
	exhausted(ide, READ_MULTIPLE,
			  "three failed reads end READ MULTIPLE with an error");
	later_block(ide);
	command(ide, WRITE_MULTIPLE, 500, 8);
	fill(ide, 500, 8, 3);
	check(reading(ide, READ_SECTORS, 500, 8, 3), "a good write reads back");
	write_failure(ide, WRITE_SECTORS,
				  "a failed write ends WRITE SECTORS with an error");
	write_failure(ide, WRITE_MULTIPLE,
				  "a failed write ends WRITE MULTIPLE with an error");
	check(storage_errors().saved_reads == 1,
		  "a failed write never counts as saved");
	beyond(ide, disk);
	disc(machine_pc(machine)->ide2);
	return failed_checks != 0;
}
