#include "clets-test.h"

static char* clets;

static void expect_bytes(const char* name, size_t at, const void* expected,
						 size_t size) {
	uint8_t data[4096];
	size_t have = read_bytes(name, data, sizeof data);
	if (have < at + size) {
		fail("%s: %zu bytes, expected at least %zu", name, have, at + size);
	}
	for (size_t i = 0; i < size; i++) {
		if (data[at + i] != ((const uint8_t*)expected)[i]) {
			fail("%s: byte %zu is %02x, expected %02x", name, at + i,
				 data[at + i], ((const uint8_t*)expected)[i]);
		}
	}
}

static void expect_refusal(const char* program, const char* reason) {
	char text[256];
	snprintf(text, sizeof text, "clets: %s: %s\n", program, reason);
	expect_text("stderr", text);
	expect_text("stdout", "");
	snprintf(text, sizeof text, "%s.cle", program);
	if (!access(text, F_OK)) {
		fail("%s: left after a refusal", text);
	}
}

static const uint8_t kernel[] = {0xe9, 5,    0,    0x30, 0x12,
								 0x90, 0x90, 0x90, 0xfa, 0xf4};
static void convert_kernel(int status, const uint8_t* data, size_t size) {
	add_bytes("kernel.sys", data, size);
	run(status, (char*[]){clets, "--format", "kernel", "kernel.sys", NULL});
}

static void kernel_reads(void) {
	convert_kernel(0, kernel, sizeof kernel);
	expect_text("stdout", "");
	expect_text("stderr", "");
	const struct {
		uint32_t origin, size, fixups, entries;
	} header = {0x1230, sizeof kernel, 0, 1};
	const uint32_t entry = 0x1238;
	expect_bytes("kernel.sys.cle", 0, &header, sizeof header);
	expect_bytes("kernel.sys.cle", sizeof header, kernel, sizeof kernel);
	expect_bytes("kernel.sys.cle", sizeof header + sizeof kernel, &entry,
				 sizeof entry);
}

static const uint8_t unpacked[16] = {0xb8, 0, 0, 0x8e, 0xd8, 0xb8, 0, 0,
									 0x8e, 0xd8, 0xb4, 0x4c, 0xcd, 0x21, 0x90, 0x90};

static void write_packed(const char mark[4], uint16_t cs, uint16_t ip,
						 const uint8_t* body, size_t size) {
	struct {
		char signature[2];
		uint16_t bytes_in_last_page, pages, relocations, header_paragraphs,
			memory_and_stack[5], ip, cs, relocations_at, overlay;
		char mark[4];
	} header = {.signature = {'M', 'Z'},
				.header_paragraphs = sizeof header / 16,
				.ip = ip,
				.cs = cs,
				.relocations_at = offsetof(__typeof__(header), mark)};
	_Static_assert(sizeof header == 32, "MZ layout");
	header.bytes_in_last_page = (sizeof header + size) % 512;
	header.pages = (sizeof header + size + 511) / 512;
	memcpy(header.mark, mark, sizeof header.mark);
	add_bytes("program.exe", &header, sizeof header);
	add_bytes("program.exe", body, size);
}

static void expect_unpacked(void) {
	run(0, (char*[]){clets, "program.exe", NULL});
	expect_text("stdout", "");
	expect_text("stderr", "");
	struct {
		uint32_t origin, size, fixups, entries;
		uint8_t image[sizeof unpacked];
		uint32_t fixup[2];
		uint16_t ip, cs;
	} cle = {.size = sizeof unpacked,
			 .fixups = 2,
			 .entries = 1,
			 .fixup = {1, 6},
			 .ip = 5};
	memcpy(cle.image, unpacked, sizeof unpacked);
	expect_bytes("program.exe.cle", 0, &cle, sizeof cle);
}

static const char unmarked[4];

static const uint8_t diet[] = {
	0xad, 0x8b, 0xe8, 0xb2, 0x10, 0xcb, 0x64, 0x6c, 0x7a, [0x11] = 0xdf, 0xf9,
	0xb8, 0, 0, 0x8e, 0xd8, 0xfb, 0xb4, 0x4c, 0xcd, 0xff, 0xef, 0x21, 0x90,
	0x90, 0x4d, 0x5a, 0x30, 0, 1, 0, 2, 0, 2, 0, 0xff, 0xf8, 0xdf, 0, 0, 0, 0,
	5, 0, 0, 0, 0x1c, 0xf6, 0xf9, 0, 1, 0, 5, 0x80, 0xff, [0x5f] = 1};

static void diet_unpacks(void) {
	write_packed("diet", 0, 0, diet, sizeof diet);
	expect_unpacked();
}

static const uint8_t upx[] = {
	[0x06] = 0x89, 0xf7, 0x1e, 0xa9, 0xb5, 0x80, [0x35] = 0x55, 0x50, 0x58,
	0x21, 0x0d, 3, 3, 1, 0x5f, 7, 0xe8, 0x91, 0x5a, 8, 0xb3, 0xbf, 0x1c, 0, 0,
	0x20, [0x50] = 0xfb, 0xb8, 0, 0, 0x8e, 0xd8, 4, 0x1f, 0xb4, 0x4c, 0xcd,
	0x21, 0xff, 0x90, 0x90, 1, 0, 0, 0, 1, 0, 0xfc, 0, 0, 5, 1, 0x0c, 0, 0, 0,
	0, 0, 0x81, 0xc5, 0, 0, 0x55, 0xb8, 5, 0, 0x50, 0xcb, 0};

static void upx_unpacks(void) {
	write_packed(unmarked, 0, 0, upx, sizeof upx);
	expect_unpacked();
}

static const uint8_t upx_of_lzexe[] = {
	[0x06] = 0x89, 0xf7, 0x1e, 0xa9, 0xb5, 0x80, [0x35] = 0x55, 0x50, 0x58,
	0x21, 0x0d, 3, 3, 1, 0x3e, 0x13, 0xb1, 0x86, 0x0a, 0x1d, 0x78, 0xeb, 0x7d,
	1, 0, 0x4d, [0x50] = 0xff, 0x9f, 0x7f, 0xb8, 0, 0, 0x8e, 0xd8, 0xfb, 0xff,
	0xb4, 0x4c, 0xcd, 0x21, 0x90, 0x90, 1, 0, 0x64, 0, 0x7f, 5, 0, 0, 0, 0,
	0x64, 0x16, 0xff, 6, 0x0e, 0x1f, 0x8b, 0x0e, 0x0c, 0, 0xff, 0x8b, 0xf1,
	0x4e, 0x89, 0xf7, 0x8c, 0xdb, 3, 0xff, 0x1e, 0x0a, 0, 0x8e, 0xc3, 0xfd,
	0xf3, 0xa4, 0xfd, 0x53, 0xb8, 0x2b, 0, 0x50, 0xcb, 0x94, 0x3b, 0xb0, 0,
	0x0a, 0x0f, 1, 5, 0xe0, 0, 1, 0, 0, 0, 0, 0, 0x81, 0xc5, 2, 0, 0x55, 0xb8,
	0x0e, 0, 0x50, 0xcb, 1};

static void upx_lzexe(void) {
	write_packed(unmarked, 0, 0, upx_of_lzexe, sizeof upx_of_lzexe);
	expect_unpacked();
}

static const uint8_t upx_of_pklite[] = {
	[0x06] = 0x89, 0xf7, 0x1e, 0xa9, 0xb5, 0x80, [0x35] = 0x55, 0x50, 0x58,
	0x21, 0x0d, 3, 3, 1, 0xab, 5, 0xa2, 0x56, 0xb6, 9, 0x3c, 0xb0, 0xa8, 0, 0,
	0x1b, [0x50] = 0xd9, 0xb8, 0, 0, 0x55, 0xff, 0xfd, 0x8c, 0xdb, 0x53, 0x81,
	0xc3, 0x1a, 0xec, 0, 3, 0xda, 0x4c, 0, 0x16, 0, 0x10, 0x80, 0, 0, 0, 0,
	0x81, 0xc5, 0xf0, 0xff, 0x55, 0xb8, 0, 1, 0x50, 0xcb, 1};

static void upx_pklite(void) {
	write_packed(unmarked, 0, 0, upx_of_pklite, sizeof upx_of_pklite);
	run(1, (char*[]){clets, "program.exe", NULL});
	expect_refusal("program.exe",
				   "PKLITE program inside another packer is unsupported");
}

static const uint8_t apack[] = {
	0x8c, 0xc8, 0x8e, 0xd8, 5, 0x10, 0, 0x8e, 0xc0, 0x50, 0xbe, 0x94, 0, 0x33,
	0xff, 0xfc, 0x8c, 0xc8, 0x2e, 1, 6, 0, 0, 0xb2, 0x80, 0xbd, 0x72, 0, 0x50,
	0xa4, 0xbb, 0x10, 0, 0xff, 0xd5, 0x73, 0, 0xff, 0xd5, 0x41, 0x73, 0, 0xff,
	0xd5, 0xbb, 0x10, 0, 0x72, 0, 0xff, 0xd5, 0x12, 0xdb, 0x73, 0xfa, 0x75, 0,
	0x93, 0xeb, 0, 0xb7, 1, 0xff, 0xd5, 0x12, 0xff, 0x72, 0, 0xff, 0xd5, 0x72,
	0xf6, 0xff, 0xd5, 0x13, 0xc9, 0xff, 0xd5, 0x72, 0xf8, 0x80, 0xef, 3, 0x72,
	0, 0x8a, 0x1c, 0x46, 0x73, 4, 0xd0, 0xeb, 0x1a, 0xcf, 0x80, 0xff, 1, 0x73,
	2, 0x41, 0x41, 0x58, 0xa8, 0x5b, 0x53, 0xf7, 0xdb, 0x8a, 1, 0xaa, 0xe2,
	0xfb, 0xeb, 0, 2, 0xd2, 0x75, 4, 0xac, 0x92, 0x12, 0xd2, 0xc3, 0x8d, 0xb5,
	0xfe, 0xff, 0xb9, 2, 0, 0xac, 0x25, 0xff, 0, 0x75, 1, 0xad, 3, 0xf8, 1,
	0x1d, 0xe2, 0xf3, 0xea, 5, 0, 0x10, 0, 0xb8, 0x0a, 0, 0, 0x8e, 0xd8, 0x80,
	5, 0xb4, 0x4c, 0xcd, 0x21, 0x90, 0x90, 0x25, 1, 5, 0x55, 0x40};

static void apack_unpacks(void) {
	write_packed(unmarked, 0, 0, apack, sizeof apack);
	expect_unpacked();
}

static const uint8_t wwpack[] = {
	0xb8, 0, 0, 0x8c, 0xca, 3, 0xd0, 0x8c, 0xc9, 0x81, 0xc1, 1, 0, 0x51, 0xb2,
	1, [0x3c] = 0xbe, 0, 0, 0xcb, 8, 8, 0xb8, 0, 0, 0x8e, 0xd8, 0, 0x80, 0xb4,
	0x4c, 0xcd, 0x21, 0x90, 0x90, 0, 0xbe, 0x1c, 0, 0xbf, 1, 0, 0xb9, 0, 1, 2,
	0, 0, 0, 0x81, 0xed, 1, 0, 0x0f, 0x10, 0, 5, 0, 0, 0, 0, 0xcb, 5, 0xc0,
	0xff};

static void wwpack_unpacks(void) {
	write_packed("WWP ", 0, 0, wwpack, sizeof wwpack);
	expect_unpacked();
}

static const uint8_t ainexe[] = {
	0x41, 0x49, 0x4e, 0x32, [0x0a] = 5, 0, 0, 0, 0, 0, 0x0f, 0, 9,
	[0x79] = 0xc7, 6, 6, 0xbe, 0x7f, 0, 0x98, 0x24, 0x60, 3, 0x70, 0x18, 0x1c,
	0x0b, 0xa7, 0xc5, 0x3b, 0x0f, 0x26, 0x0c, 0, 0xf3, 0x86, 0x85, 0x89, 0x73,
	0, 0x92, 0x7d, 0xb9, 0x84, 0xd3, 0xf4, 0x5a, 3, 0xf5, 0xff, 7, 1, 0x1c,
	0x22, 8, 0x40, 0x89, 0xa6, 0x97, 3, 0x90, 0xf0, 0xbb, 0xdf, 0x9f, 0xff,
	0x3f};

static void ainexe_unpacks(void) {
	write_packed(unmarked, 0, 0x14, ainexe, sizeof ainexe);
	expect_unpacked();
}

static const uint8_t ucexe[] = {
	0, 0, 0x10, 0, 0, 0, 1, [0x13] = 3, [0x23] = 0x10, 0, 0, 4, 0xa8, 0xf0,
	0xf0, 0x7e, 0xc8, 5, 0xa4, 0x3c, 0xbd, 0x11, 0x80, 0, 0x80, 0x80, 2, 0, 0,
	0, 0, 2, [0x4b] = 0x10, 2, 0, 0, 0, 1, [0x68] = 5, 0, 0, 0};

static void ucexe_unpacks(void) {
	write_packed("UC2X", 6, 12, ucexe, sizeof ucexe);
	expect_unpacked();
}

static const uint8_t boot[] = {
	0xe9, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf4, 0x90, 0xe9, 0x4d, 0x00, 0x00, 0x00, 0xea,
	0x40, 0x00, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x22, 0x00, 0x70, 0x00, 0x00, 0x80,
	0x36, 0x00, 0x37, 0x00, 0x43, 0x4f, 0x4e, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x01, 0x70, 0x00,
	0x00, 0x08, 0x36, 0x00, 0x37, 0x00, 0x44, 0x49, 0x53, 0x4b, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00,
	0xcb, 0xe8, 0x0a, 0x00, 0x20, 0x00, 0xe8, 0x05, 0x00, 0x20, 0xcf, 0xcf, 0x00, 0x00, 0x2e, 0xff,
	0x2e, 0x4a, 0x00, 0x00, 0x10, 0x00, 0x78, 0x00, 0x00, 0x00, 0xb8, 0x7c, 0x00, 0x8e, 0xd8, 0xc7,
	0x06, 0x4c, 0x00, 0x41, 0x00, 0x8c, 0x0e, 0x4e, 0x00, 0xf4, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xcb, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0xcb, 0x00, 0xcb, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x18, 0x00, 0x1a, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xeb, 0x10, 0x00, 0x00,
	0x00, 0x00, 0x4b, 0x42, 0x00, 0xeb, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xe8, 0x09,
	0x00, 0x00, 0x00, 0x00, 0xe8, 0x03, 0x00, 0x00, 0x00, 0x00, 0xcf, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
enum { BOOT_LOADER = 10 };
static const uint32_t boot_entry[] = {0x0, 0x36, 0x37, 0x3c, 0x40, 0x41, 0x80010, 0x80018, 0x8001a, 0xc0002, 0xc0014, 0xc001a};

static void read_boot(int status, size_t size) {
	add_bytes("io.sys", boot, size);
	run(status, (char*[]){clets, "--format", "boot", "io.sys", NULL});
}

static void boot_reads(void) {
	read_boot(0, sizeof boot);
	const struct {
		uint32_t origin, size, fixups, entries;
	} header = {0, sizeof boot - BOOT_LOADER, 0, sizeof boot_entry / sizeof *boot_entry};
	expect_bytes("io.sys.cle", 0, &header, sizeof header);
	expect_bytes("io.sys.cle", sizeof header, boot + BOOT_LOADER, sizeof boot - BOOT_LOADER);
	expect_bytes("io.sys.cle", sizeof header + sizeof boot - BOOT_LOADER, boot_entry, sizeof boot_entry);
}

static void boot_cut(void) {
	read_boot(1, BOOT_LOADER);
	expect_refusal("io.sys", "expected a DOS boot file: a loader, then an image that starts with a near and a far jump");
}

static const uint8_t ne_code[] = {0xb8, 0xff, 0xff, 0xcb};

static void write_ne(uint16_t segment_flags) {
	const NeStart start = {
		.stub = {.signature = {'M', 'Z'}, .ne_header_at = sizeof(NeStub)},
		.header =
			{
				.signature = {'N', 'E'},
				.entry_table_at = sizeof(NeHeader) + sizeof(NeSegment),
				.entry_table_size = 6,
				.ip = 1,
				.cs = 1,
				.segments = 1,
				.segment_table_at = sizeof(NeHeader),
				.sector_shift = 4,
			},
		.segment = {.sector = sizeof start >> 4,
					.size = sizeof ne_code,
					.flags = segment_flags,
					.memory = sizeof ne_code},
		.entry_table = {1, 1, 1, 2, 0, 0},
	};
	const NeRelocations selector = {
		.count = 1, .kind = NE_SELECTOR, .offset = 1, .target_segment = 1};
	add_bytes("program.exe", &start, sizeof start);
	add_bytes("program.exe", ne_code, sizeof ne_code);
	add_bytes("program.exe", &selector, sizeof selector);
}

static void ne_reads(void) {
	write_ne(NE_HAS_RELOCATIONS);
	run(0, (char*[]){clets, "program.exe", NULL});
	expect_text("stdout", "");
	expect_text("stderr", "");
	const struct {
		uint32_t segments, size, fixups, entries, segment_size;
		uint8_t code[4];
		uint32_t fixup[2], entry[2];
	} cle = {0x80000001,        4, 2, 2, 4, {0xb8, 0xff, 0xff, 0xcb}, {1, 2},
			 {0x10001, 0x10002}};
	expect_bytes("program.exe.cle", 0, &cle, sizeof cle);
}

static void ne_rejects_data_segment(void) {
	write_ne(NE_HAS_RELOCATIONS | NE_IS_DATA);
	run(1, (char*[]){clets, "program.exe", NULL});
	expect_refusal("program.exe",
				   "NE program has no code segment that can be read");
}

static const uint8_t le_code[] = {0xb8, 0, 0, 0, 0, 0xc3};

static void write_le(uint32_t object_flags, uint8_t fixup, uint32_t header_at) {
	const LeStart start = {
		.header =
			{
				.signature = {'L', 'E'},
				.cpu = 3,
				.pages = 1,
				.page_size = 4096,
				.last_page_size = sizeof le_code,
				.object_table_at = offsetof(LeStart, object),
				.objects = 1,
				.page_map_at = offsetof(LeStart, page_map),
				.fixup_pages_at = offsetof(LeStart, fixup_page),
				.fixup_records_at = offsetof(LeStart, record),
				.pages_at = header_at + sizeof start,
			},
		.object = {.size = sizeof le_code + 2,
				   .flags = object_flags,
				   .first_page = 1,
				   .pages = 1},
		.page_map = {0, 0, 1, 0},
		.fixup_page = {0, sizeof start.record},
		.record = {fixup, 0, 1, 0, 1, 5, 0},
	};
	add_bytes("driver.386", &start, sizeof start);
	add_bytes("driver.386", le_code, sizeof le_code);
}

static void expect_le(void) {
	run(0, (char*[]){clets, "--format", "le", "driver.386", NULL});
	expect_text("stdout", "");
	expect_text("stderr", "");
	const struct {
		uint32_t segments, size, fixups, entries, segment_size;
		uint8_t code[8];
		uint32_t fixup[2], entry[2];
	} cle = {0xc0000001,   8,     1, 1, 8, {0xb8, 0x05, 0, 0, 0, 0xc3, 0, 0},
			 {1, 0x40000}, {1, 5}};
	expect_bytes("driver.386.cle", 0, &cle, sizeof cle);
}

static void le_reads(void) {
	write_le(LE_READABLE | LE_EXECUTABLE | LE_32BIT, LE_OFFSET32, 0);
	expect_le();
}

static void le_bound(void) {
	const struct {
		char extender[2];
		uint16_t bytes_in_last_page, pages;
		uint8_t rest[26];
		char module[2];
		uint8_t fields[26];
		uint32_t next;
		NeStub program;
	} bound = {
		.extender = {'M', 'Z'},
		.bytes_in_last_page = offsetof(__typeof__(bound), module),
		.pages = 1,
		.module = {'B', 'W'},
		.next = offsetof(__typeof__(bound), program),
		.program = {.signature = {'M', 'Z'}, .ne_header_at = sizeof(NeStub)}};
	add_bytes("driver.386", &bound, sizeof bound);
	write_le(LE_READABLE | LE_EXECUTABLE | LE_32BIT, LE_OFFSET32,
			 sizeof(NeStub));
	expect_le();
}

static void le_offset16(void) {
	write_le(LE_READABLE | LE_EXECUTABLE | LE_32BIT, LE_OFFSET16, 0);
	run(1, (char*[]){clets, "--format", "le", "driver.386", NULL});
	expect_refusal("driver.386",
				   "LE program has no entry in a 32-bit code object");
}

static void le_reads_object_without_pages(void) {
	write_le(LE_READABLE | LE_EXECUTABLE | LE_32BIT, LE_OFFSET32, 0);
	FILE* f = open_file("driver.386", "r+b");
	const uint32_t objects = 2, at = sizeof(LeStart) + sizeof le_code;
	const LeObject object[] = {{.size = sizeof le_code + 2,
								.flags = LE_READABLE | LE_EXECUTABLE | LE_32BIT,
								.first_page = 1,
								.pages = 1},
							   {.size = 0x2000, .flags = LE_READABLE | LE_32BIT}};
	if (fseek(f, offsetof(LeHeader, objects), SEEK_SET) ||
		fwrite(&objects, sizeof objects, 1, f) != 1 ||
		fseek(f, offsetof(LeHeader, object_table_at), SEEK_SET) ||
		fwrite(&at, sizeof at, 1, f) != 1 || fclose(f)) {
		fail("driver.386: cannot write");
	}
	add_bytes("driver.386", object, sizeof object);
	expect_le();
}

static void le_rejects_data_object(void) {
	write_le(LE_READABLE | LE_32BIT, LE_OFFSET32, 0);
	run(1, (char*[]){clets, "--format", "le", "driver.386", NULL});
	expect_refusal("driver.386", "LE program has no 32-bit code object");
}

static void write_pmw1(uint32_t unpacked) {
	const Pmw1Start start = {
		.header =
			{
				.signature = {'P', 'M', 'W', '1'},
				.flags = 1,
				.start_object = 1,
				.object_table_at = offsetof(Pmw1Start, object),
				.objects = 1,
				.fixups_at = offsetof(Pmw1Start, fixups),
				.data_at = offsetof(Pmw1Start, code),
			},
		.object = {.size = sizeof le_code + 2,
				   .stored = sizeof start.code,
				   .flags = LE_READABLE | LE_EXECUTABLE | LE_32BIT,
				   .fixup_blocks = 1,
				   .unpacked = unpacked},
		.fixups = {.stored = sizeof start.fixups.data,
				   .unpacked = 10,
				   .data = {7, 0, 0, 0x40, 0, 1, 0, 0, 0, 1, 5}},
		.code = {0xb8, 0, 0, 0, 0x22, 5, 0, 1, 0xc3},
	};
	add_bytes("program.exe", &start, offsetof(Pmw1Start, code));
	add_bytes("program.exe", start.code, sizeof start.code);
}

static void pmw1_reads(void) {
	write_pmw1(sizeof le_code);
	run(0, (char*[]){clets, "--format", "le", "program.exe", NULL});
	expect_text("stdout", "");
	expect_text("stderr", "");
	const struct {
		uint32_t segments, size, fixups, entries, segment_size;
		uint8_t code[8];
		uint32_t fixup[2], entry[4];
	} cle = {0xc0000001,   8,          1, 2, 8, {0xb8, 0x05, 0, 0, 0, 0xc3, 0, 0},
			 {1, 0x40000}, {1, 0, 1, 5}};
	expect_bytes("program.exe.cle", 0, &cle, sizeof cle);
}

static void pmw1_rejects_wrong_size(void) {
	write_pmw1(sizeof le_code + 1);
	run(1, (char*[]){clets, "--format", "le", "program.exe", NULL});
	expect_refusal("program.exe", "PMW1 data does not unpack");
}

static void le_start(void) {
	write_le(LE_READABLE | LE_EXECUTABLE | LE_32BIT, LE_OFFSET32, 0);
	const uint32_t start[] = {1, 2};
	FILE* f = open_file("driver.386", "r+b");
	if (fseek(f, offsetof(LeHeader, start_and_stack), SEEK_SET) ||
		fwrite(start, sizeof start, 1, f) != 1 || fclose(f)) {
		fail("driver.386: cannot write");
	}
	run(0, (char*[]){clets, "--format", "le", "driver.386", NULL});
	const uint32_t entries = 2, entry[] = {1, 2, 1, 5};
	expect_bytes("driver.386.cle", 12, &entries, sizeof entries);
	expect_bytes("driver.386.cle", 36, entry, sizeof entry);
}

enum { CAUSEWAY_LENGTH = 8 };
static const uint32_t CAUSEWAY_COMPRESSED = 0x80000000;

static const uint8_t causeway_plain[] = {
	0, 0, 0, 0, 8, 0, 0, 0x0c, 1, 0, 0, 0x10, 0xb8, 5, 0, 0, 0, 0xc3, 0xb8, 5};
static const uint8_t causeway_packed[] = {
	'C',  'W', 'C', 12, 8, 0, 0, 0, 15,   0,   0, 0, 0, 0, 0,    0xff,
	0,    0,   0,   0,  8, 0, 0, 0x0c, 0, 0,   0,
	'C',  'W', 'C', 12, 4, 0, 0, 0, 11,   0,   0, 0, 0, 0, 0,    0xf0,
	1,    0,   0,   0x10, 0, 0, 0,
	'C',  'W', 'C', 12, 8, 0, 0, 0, 13,   0,   0, 0, 0, 0, 0x80, 0xd2,
	0xb8, 5,   0,   0,  0xc3, 5, 0, 0, 0};

static void write_causeway(uint32_t flags, const uint8_t* tables, size_t size) {
	const struct __attribute__((packed)) {
		char stub[2];
		uint16_t bytes_in_last_page, pages;
		uint8_t rest[26];
		char signature[2];
		uint32_t size, length, memory;
		uint16_t segments;
		uint32_t fixups, eip;
		uint16_t cs;
		uint32_t esp;
		uint16_t ss;
		uint32_t flags;
		uint8_t other[28];
	} start = {.stub = {'M', 'Z'},
			   .bytes_in_last_page = 32,
			   .pages = 1,
			   .signature = {'3', 'P'},
			   .length = CAUSEWAY_LENGTH,
			   .memory = CAUSEWAY_LENGTH,
			   .segments = 1,
			   .fixups = 1,
			   .flags = flags};
	_Static_assert(sizeof start == 32 + 64, "CauseWay layout");
	add_bytes("program.exe", &start, sizeof start);
	add_bytes("program.exe", tables, size);
}

static void expect_causeway(void) {
	run(0, (char*[]){clets, "--format", "le", "program.exe", NULL});
	expect_text("stdout", "");
	expect_text("stderr", "");
	const struct {
		uint32_t segments, size, fixups, entries, segment_size;
		uint8_t code[8];
		uint32_t fixup[2], entry[4];
	} cle = {0xc0000001,   8,          1, 2, 8, {0xb8, 5, 0, 0, 0, 0xc3, 0xb8, 5},
			 {1, 0x40000}, {1, 0, 1, 5}};
	expect_bytes("program.exe.cle", 0, &cle, sizeof cle);
}

static void causeway_reads(void) {
	write_causeway(0, causeway_plain, sizeof causeway_plain);
	expect_causeway();
}

static void causeway_unpacks(void) {
	write_causeway(CAUSEWAY_COMPRESSED, causeway_packed, sizeof causeway_packed);
	expect_causeway();
}

static void convert_mz(void) {
	const struct {
		char signature[2];
		uint16_t bytes_in_last_page, pages, relocations, header_paragraphs;
		uint8_t zero[22], exit_to_dos[4];
	} program = {.signature = {'M', 'Z'},
				 .bytes_in_last_page = sizeof program,
				 .pages = 1,
				 .header_paragraphs = 2,
				 .exit_to_dos = {0xb4, 0x4c, 0xcd, 0x21}};
	add_bytes("program.exe", &program, sizeof program);
	run(0, (char*[]){clets, "program.exe", NULL});
}

static void crc_program(void) {
	convert_mz();
	uint8_t data[4096];
	size_t size = read_bytes("program.exe.cle", data, sizeof data);
	if (size < 8) {
		fail("program.exe.cle: %zu bytes", size);
	}
	const uint32_t program_crc = 0x53c24dc3;
	expect_bytes("program.exe.cle", size - 8, &program_crc, sizeof program_crc);
}

static const struct {
	const char* name;
	void (*check)(void);
} cases[] = {
	{"kernel.reads", kernel_reads},
	{"boot.reads", boot_reads},
	{"boot.cut", boot_cut},
	{"diet.unpacks", diet_unpacks},
	{"upx.unpacks", upx_unpacks},
	{"upx.lzexe", upx_lzexe},
	{"upx.pklite", upx_pklite},
	{"apack.unpacks", apack_unpacks},
	{"wwpack.unpacks", wwpack_unpacks},
	{"ainexe.unpacks", ainexe_unpacks},
	{"ucexe.unpacks", ucexe_unpacks},
	{"ne.reads", ne_reads},
	{"ne.rejects-data-segment", ne_rejects_data_segment},
	{"le.reads", le_reads},
	{"le.bound", le_bound},
	{"le.offset16", le_offset16},
	{"le.reads-object-without-pages", le_reads_object_without_pages},
	{"le.rejects-data-object", le_rejects_data_object},
	{"le.start", le_start},
	{"pmw1.reads", pmw1_reads},
	{"pmw1.rejects-wrong-size", pmw1_rejects_wrong_size},
	{"causeway.reads", causeway_reads},
	{"causeway.unpacks", causeway_unpacks},
	{"crc.program", crc_program},
};

int main(int argc, char** argv) {
	if (argc != 3) {
		fail("Usage: check-clets CLETS CASE");
	}
	clets = argv[1];
	for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
		if (!strcmp(cases[i].name, argv[2])) {
			enter_work();
			cases[i].check();
			return 0;
		}
	}
	fail("%s: no such case", argv[2]);
}
