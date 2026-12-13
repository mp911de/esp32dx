#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exchange.h"
#include "machine.h"
#include "storage-io.h"

enum {
	WIDTH = 720,
	HEIGHT = 480,
	ERROR_STATUS = 1,
	DATA_STATUS = 8,
	NO_SENSE = 0,
	NOT_READY = 2,
	UNIT_ATTENTION = 6,
	MEDIUM_CHANGED = 0x28,
	SECTOR = 2048,
	BLOCK = 512,
	READ_SECTORS = 8,
	IN_SECOND_SECTOR = SECTOR + SECTOR / 2,
	IN_LAST_SECTOR = READ_SECTORS * SECTOR - SECTOR / 2
};

static void require(bool valid, const char* message) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL folder CD-ROM: %s\n", message);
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

static unsigned send(IDEIFState* ide, const unsigned char command[12]) {
	ide_ioport_write(ide, 6, 0xa0);
	ide_ioport_write(ide, 1, 0);
	ide_ioport_write(ide, 4, 0xff);
	ide_ioport_write(ide, 5, 0xff);
	ide_ioport_write(ide, 7, 0xa0);
	require((ide_status_read(ide) & DATA_STATUS) != 0,
			"drive did not accept packet");
	for (size_t word = 0; word < 6; word++) {
		ide_data_writew(ide, command[word * 2] | command[word * 2 + 1] << 8);
	}
	return ide_ioport_read(ide, 7);
}

static void take(IDEIFState* ide, unsigned char* reply, size_t length) {
	for (size_t byte = 0; byte < length; byte += 2) {
		const uint32_t word = ide_data_readw(ide);
		reply[byte] = (unsigned char)word;
		reply[byte + 1] = (unsigned char)(word >> 8);
	}
}

static unsigned packet(IDEIFState* ide, const unsigned char command[12],
					   unsigned char* reply, size_t length) {
	const unsigned status = send(ide, command);
	if ((status & ERROR_STATUS) != 0) {
		return status;
	}
	if (length != 0) {
		require((status & DATA_STATUS) != 0, "packet returned no data");
		take(ide, reply, length);
	}
	return status;
}

static unsigned sensed(IDEIFState* ide) {
	const unsigned char command[12] = {0x03, 0, 0, 0, 18};
	unsigned char reply[18];
	require((packet(ide, command, reply, sizeof(reply)) & ERROR_STATUS) == 0,
			"REQUEST SENSE failed");
	return (reply[2] & 15u) << 8 | reply[12];
}

static void sense(IDEIFState* ide, unsigned key, unsigned asc) {
	require(sensed(ide) == (key << 8 | asc),
			"wrong sense key or additional sense code");
}

static void change_attention(IDEIFState* ide) {
	const unsigned char command[12] = {0x25};
	unsigned char reply[8];
	require((packet(ide, command, reply, sizeof(reply)) & ERROR_STATUS) != 0,
			"media change did not report unit attention");
	sense(ide, 6, 0x28);
}

static void empty(IDEIFState* ide) {
	const unsigned char command[12] = {0x25};
	unsigned char reply[8];
	require((packet(ide, command, reply, sizeof(reply)) & ERROR_STATUS) != 0,
			"empty drive reported usable capacity");
	sense(ide, 2, 0x3a);
}

static uint32_t big_endian(const unsigned char* bytes) {
	return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 |
		   (uint32_t)bytes[2] << 8 | bytes[3];
}

static void disc(IDEIFState* ide, const char* path) {
	struct stat details;
	require(stat(path, &details) == 0, "inspect reference medium");
	ExchangeDisc* folder = NULL;
	FILE* image = NULL;
	uint32_t sectors;
	if (S_ISDIR(details.st_mode)) {
		char error[512];
		folder = exchange_disc_open(path, error, sizeof(error));
		require(folder != NULL, "open reference folder");
		sectors = exchange_disc_sectors(folder);
	} else {
		image = fopen(path, "rb");
		require(image != NULL, "open reference ISO");
		sectors = (uint32_t)(details.st_size / 2048);
	}
	const unsigned char capacity[12] = {0x25};
	unsigned char reply[8];
	require((packet(ide, capacity, reply, sizeof(reply)) & ERROR_STATUS) == 0,
			"inserted medium has no capacity");
	require(big_endian(reply) == sectors - 1 && big_endian(reply + 4) == 2048,
			"capacity differs from reference medium");
	unsigned char want[2048];
	unsigned char got[2048];
	for (uint32_t sector = 0; sector < sectors; sector++) {
		if (folder != NULL) {
			require(exchange_disc_read(folder, sector, want, 1) == 0,
					"read reference folder sector");
		} else {
			require(fread(want, 1, sizeof(want), image) == sizeof(want),
					"read reference ISO sector");
		}
		const unsigned char read_sector[12] = {0x28,
											   0,
											   (unsigned char)(sector >> 24),
											   (unsigned char)(sector >> 16),
											   (unsigned char)(sector >> 8),
											   (unsigned char)sector,
											   0,
											   0,
											   1};
		require(
			(packet(ide, read_sector, got, sizeof(got)) & ERROR_STATUS) == 0,
			"read inserted medium sector through ATAPI");
		require(memcmp(want, got, sizeof(got)) == 0,
				"ATAPI sector differs from reference medium");
	}
	if (image != NULL) {
		require(fclose(image) == 0, "close reference ISO");
	}
	exchange_disc_close(folder);
}

static void folder_lock(const char* path, bool held) {
	char probe[1200];
	const int length = snprintf(probe, sizeof(probe), "%s/.hold-probe", path);
	require(length > 0 && (size_t)length < sizeof(probe), "build lock probe");
	struct stat details;
	require(stat(path, &details) == 0, "inspect folder timestamps");
	errno = 0;
	FILE* file = fopen(probe, "wb");
	if (held) {
		require(file == NULL && errno == EBUSY, "inserted folder is writable");
		require(rename(path, probe) == -1 && errno == EBUSY,
				"inserted folder can be renamed");
	} else {
		require(file != NULL, "ejected folder remains locked");
		require(fclose(file) == 0 && unlink(probe) == 0,
				"clean released-folder probe");
		const struct utimbuf times = {details.st_atime, details.st_mtime};
		require(utime(path, &times) == 0, "restore fixture timestamps");
	}
}

static void image_lock(const char* path, bool held) {
	errno = 0;
	FILE* file = fopen(path, "r+b");
	if (held) {
		require(file == NULL && errno == EBUSY, "inserted ISO is writable");
		require(unlink(path) == -1 && errno == EBUSY,
				"inserted ISO can be deleted");
	} else {
		require(file != NULL && fclose(file) == 0,
				"ejected ISO remains locked");
	}
}

static void failed_insert(Machine* machine, IDEIFState* ide, const char* iso) {
	char path[1200];
	const int length = snprintf(path, sizeof(path), "%s.empty", iso);
	require(length > 0 && (size_t)length < sizeof(path),
			"build empty image path");
	FILE* file = fopen(path, "wbx");
	require(file != NULL && fclose(file) == 0, "create empty image");
	require(machine_cdrom(machine, path) == -1, "empty image was accepted");
	require(unlink(path) == 0, "failed insert kept the file lease");
	require(ide_change_cd(ide, 0, path) == -1, "missing image was accepted");
}

static void reference(const char* path, uint32_t sector, uint32_t count,
					  unsigned char* data) {
	struct stat details;
	require(stat(path, &details) == 0, "inspect reference medium");
	if (S_ISDIR(details.st_mode)) {
		char error[512];
		ExchangeDisc* folder = exchange_disc_open(path, error, sizeof(error));
		require(folder != NULL &&
					exchange_disc_read(folder, sector, data, count) == 0,
				"read reference folder sectors");
		exchange_disc_close(folder);
	} else {
		FILE* image = fopen(path, "rb");
		require(image != NULL &&
					fseek(image, (long)sector * SECTOR, SEEK_SET) == 0 &&
					fread(data, SECTOR, count, image) == count &&
					fclose(image) == 0,
				"read reference ISO sectors");
	}
}

static uint32_t distinct_run(const char* from, const char* to) {
	unsigned char first[SECTOR];
	unsigned char second[SECTOR];
	uint32_t sector = 16;
	for (uint32_t distinct = 0; distinct < READ_SECTORS; sector++) {
		reference(from, sector, 1, first);
		reference(to, sector, 1, second);
		distinct = memcmp(first, second, SECTOR) != 0 ? distinct + 1 : 0;
	}
	return sector - READ_SECTORS;
}

static unsigned sense_key(IDEIFState* ide) {
	return ide_ioport_read(ide, 1) >> 4;
}

static void disc_changed_in_read(Machine* machine, IDEIFState* ide,
								 const char* from, const char* to,
								 size_t change_at, bool sense_first) {
	const uint32_t first = to != NULL ? distinct_run(from, to) : 16;
	const unsigned char read[12] = {0x28,
									0,
									(unsigned char)(first >> 24),
									(unsigned char)(first >> 16),
									(unsigned char)(first >> 8),
									(unsigned char)first,
									0,
									0,
									READ_SECTORS};
	static unsigned char want[READ_SECTORS * SECTOR];
	static unsigned char got[READ_SECTORS * SECTOR];
	reference(from, first, READ_SECTORS, want);
	unsigned status = send(ide, read);
	size_t taken = 0;
	bool changed = false;
	while ((status & (ERROR_STATUS | DATA_STATUS)) == DATA_STATUS) {
		const size_t announced =
			ide_ioport_read(ide, 4) | ide_ioport_read(ide, 5) << 8;
		require(announced != 0 && announced <= sizeof(got) - taken,
				"drive announced no data or more than the read asked for");
		size_t before = 0;
		if (!changed && taken + announced > change_at) {
			before = change_at - taken;
			take(ide, got + taken, before);
			require(machine_cdrom(machine, to) == 0,
					"change the disc during a read");
			changed = true;
		}
		take(ide, got + taken + before, announced - before);
		taken += announced;
		status = ide_ioport_read(ide, 7);
	}
	require(changed, "read ended before the disc was changed");
	require(memcmp(want, got, taken) == 0,
			"drive announced bytes that are not from the first disc");
	require(taken == (change_at / SECTOR + 1) * SECTOR,
			"read went on after the sector the drive held at the change");
	if (taken == sizeof(got)) {
		require((status & (ERROR_STATUS | DATA_STATUS)) == 0,
				"read changed in its last sector did not end with good status");
	} else {
		require((status & (ERROR_STATUS | DATA_STATUS)) == ERROR_STATUS &&
					sense_key(ide) == NOT_READY,
				"read ended by a disc change did not report NOT READY");
	}
	if (!sense_first) {
		const unsigned char capacity[12] = {0x25};
		require((packet(ide, capacity, got, 8) & ERROR_STATUS) != 0 &&
					sense_key(ide) == UNIT_ATTENTION,
				"command after the ended read did not report unit attention");
	}
	require(sensed(ide) == (UNIT_ATTENTION << 8 | MEDIUM_CHANGED),
			"REQUEST SENSE after the ended read did not report the change");
	require(sensed(ide) == NO_SENSE << 8,
			"sense data was left after the change was reported");
}

static void label(unsigned char* data, const char* name, unsigned first,
				  unsigned count) {
	memset(data, 0, (size_t)count * BLOCK);
	for (size_t at = 0; at < (size_t)count * BLOCK; at += 32) {
		(void)snprintf((char*)data + at, 32, "%s sector %u", name,
					   first + (unsigned)(at / BLOCK));
	}
}

static void medium(char* path, size_t size, const char* beside,
				   const char* name, unsigned sectors) {
	const int length = snprintf(path, size, "%s.%s", beside, name);
	require(length > 0 && (size_t)length < size, "build medium path");
	FILE* file = fopen(path, "wb");
	require(file != NULL, "create medium");
	for (unsigned sector = 0; sector < sectors; sector++) {
		unsigned char data[BLOCK];
		label(data, name, sector, 1);
		require(fwrite(data, 1, BLOCK, file) == BLOCK, "write medium");
	}
	require(fclose(file) == 0, "close medium");
}

static void intact(const char* path, const char* name, unsigned sectors) {
	FILE* file = fopen(path, "rb");
	require(file != NULL, "open medium");
	unsigned char want[BLOCK];
	unsigned char got[BLOCK];
	for (unsigned sector = 0; sector < sectors; sector++) {
		label(want, name, sector, 1);
		require(fread(got, 1, BLOCK, file) == BLOCK &&
					memcmp(want, got, BLOCK) == 0,
				"request in flight wrote to the second medium");
	}
	require(fread(got, 1, 1, file) == 0 && fclose(file) == 0,
			"request in flight made the second medium longer");
}

static unsigned floppy_request(EMULINK* link, unsigned command,
							   unsigned count) {
	emulink_cmd_write(link, command);
	emulink_data_write(link, 0);
	emulink_data_write(link, 1);
	emulink_data_write(link, count);
	return emulink_status_read(link);
}

static bool floppy_change_line(EMULINK* link) {
	emulink_cmd_write(link, 0x103);
	emulink_data_write(link, 0);
	return emulink_status_read(link) != 0;
}

static void floppy_changed_in_request(Machine* machine, const char* beside) {
	enum { SECTORS = 2880, RUN = 4 * BLOCK, TAKEN = BLOCK + BLOCK / 2 };
	char one[1200];
	char two[1200];
	char bad[1200];
	medium(one, sizeof(one), beside, "floppy-one", SECTORS);
	medium(two, sizeof(two), beside, "floppy-two", SECTORS);
	medium(bad, sizeof(bad), beside, "floppy-bad", 1);
	EMULINK* link = machine_pc(machine)->emulink;
	unsigned char want[RUN];
	unsigned char got[RUN];
	require(machine_floppy(machine, one, true) == 0, "insert first floppy");
	require(floppy_request(link, 0x101, RUN / BLOCK) == 0, "begin read");
	memset(got, 0xe5, RUN);
	(void)emulink_data_read_string(link, got, 1, TAKEN);
	require(machine_floppy(machine, two, false) == 0,
			"change the floppy during a read");
	require(emulink_status_read(link) != 0,
			"floppy read was still in flight after the disk was changed");
	(void)emulink_data_read_string(link, got + TAKEN, 1, RUN - TAKEN);
	label(want, "floppy-one", 0, RUN / BLOCK);
	memset(want + TAKEN, 0xe5, RUN - TAKEN);
	require(memcmp(want, got, RUN) == 0,
			"floppy read ended by a change holds more than the first disk");
	require(floppy_change_line(link) && !floppy_change_line(link),
			"floppy change line did not report the change once");
	require(
		machine_floppy(machine, bad, true) != 0 && !floppy_change_line(link),
		"bad image changed the drive");
	require(
		floppy_request(link, 0x102, 1) == 3 && !machine_floppy_dirty(machine),
		"write protection lost after rejected change");
	require(floppy_request(link, 0x101, 1) == 0, "read protected floppy");
	(void)emulink_data_read_string(link, got, 1, BLOCK);
	label(want, "floppy-two", 0, 1);
	require(emulink_status_read(link) == 0 && memcmp(want, got, BLOCK) == 0,
			"floppy read after the change is not from the second disk");
	require(machine_floppy(machine, one, true) == 0,
			"insert first floppy again");
	require(floppy_request(link, 0x102, RUN / BLOCK) == 0, "begin write");
	memset(got, 'W', RUN);
	(void)emulink_data_write_string(link, got, 1, TAKEN);
	require(machine_floppy_busy(machine) && machine_floppy_dirty(machine),
			"partial write did not mark the floppy busy and dirty");
	require(machine_floppy(machine, bad, false) != 0 &&
				machine_floppy_busy(machine) && machine_floppy_dirty(machine),
			"bad image interrupted a write");
	require(machine_floppy(machine, two, true) == 0,
			"change the floppy during a write");
	require(emulink_status_read(link) != 0,
			"floppy write was still in flight after the disk was changed");
	(void)emulink_data_write_string(link, got + TAKEN, 1, RUN - TAKEN);
	require(!machine_floppy_busy(machine) && !machine_floppy_dirty(machine),
			"replacement inherited a pending write");
	require(machine_floppy(machine, NULL, true) == 0, "eject second floppy");
	intact(two, "floppy-two", SECTORS);
	require(unlink(bad) == 0, "remove invalid floppy");
	require(unlink(one) == 0 && unlink(two) == 0, "remove floppy media");
}

int main(int argc, char** argv) {
	require(argc == 8,
			"usage: exchange-machine-test BIOS VGA_BIOS FOLDER1 "
			"FOLDER2 ISO BEFORE AFTER");
	uint32_t* pixels = calloc((size_t)WIDTH * HEIGHT, sizeof(*pixels));
	require(pixels != NULL, "allocate framebuffer");
	MachineConfig config = {.pc = {.mem_size = 4 * 1024 * 1024,
								   .vga_mem_size = 2 * 1024 * 1024,
								   .width = WIDTH,
								   .height = HEIGHT,
								   .cpu_gen = 3,
								   .bios = argv[1],
								   .vga_bios = argv[2]}};
	config.pc.disks[2] = argv[3];
	config.pc.iscd[2] = 1;
	Machine* machine = machine_new(&config, redraw, NULL, pixels);
	require(machine != NULL, "construct Machine with folder CD-ROM");
	IDEIFState* ide = machine_pc(machine)->ide2;
	change_attention(ide);
	disc(ide, argv[3]);
	folder_lock(argv[3], true);
	machine_reset(machine);
	disc(ide, argv[3]);
	folder_lock(argv[3], true);
	require(machine_cdrom(machine, "/missing-package-c-medium") == -1,
			"missing medium was accepted");
	failed_insert(machine, ide, argv[5]);
	disc(ide, argv[3]);
	folder_lock(argv[3], true);
	require(machine_cdrom(machine, argv[4]) == 0, "insert second folder");
	change_attention(ide);
	disc(ide, argv[4]);
	folder_lock(argv[4], true);
	folder_lock(argv[3], false);
	require(machine_cdrom(machine, argv[5]) == 0, "replace folder with ISO");
	change_attention(ide);
	disc(ide, argv[5]);
	image_lock(argv[5], true);
	folder_lock(argv[4], false);
	failed_insert(machine, ide, argv[5]);
	disc(ide, argv[5]);
	image_lock(argv[5], true);
	require(machine_cdrom(machine, NULL) == 0, "eject ISO");
	change_attention(ide);
	empty(ide);
	image_lock(argv[5], false);
	require(machine_cdrom(machine, argv[3]) == 0, "insert folder after eject");
	change_attention(ide);
	disc(ide, argv[3]);
	folder_lock(argv[3], true);
	require(machine_cdrom(machine, "-") == 0, "eject folder");
	change_attention(ide);
	empty(ide);
	folder_lock(argv[3], false);
	require(machine_cdrom(machine, argv[6]) == 0, "insert folder for reads");
	change_attention(ide);
	disc_changed_in_read(machine, ide, argv[6], argv[7], IN_SECOND_SECTOR,
						 true);
	disc(ide, argv[7]);
	disc_changed_in_read(machine, ide, argv[7], argv[6], IN_LAST_SECTOR, false);
	disc(ide, argv[6]);
	disc_changed_in_read(machine, ide, argv[6], argv[5], IN_SECOND_SECTOR,
						 false);
	disc(ide, argv[5]);
	disc_changed_in_read(machine, ide, argv[5], NULL, IN_SECOND_SECTOR, false);
	empty(ide);
	image_lock(argv[5], false);
	floppy_changed_in_request(machine, argv[5]);
	(void)puts(
		"PASS folder CD-ROM: every ATAPI sector, reset, failed insert, "
		"folder/folder/ISO/empty/folder changes and released holds.");
	(void)puts(
		"PASS change during a request: a CD-ROM read ends with NOT READY "
		"after the sector the drive held, every announced byte from the "
		"first disc, to a folder, an ISO and no disc. A read changed in its "
		"last sector ends with good status. Unit attention follows once. A "
		"floppy read and write end at the change with an error.");
	return 0;
}
