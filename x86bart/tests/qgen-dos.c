#include "clets-test.h"

typedef struct {
	char signature[2];
	uint16_t last_page_size, pages, relocations, header_size, least, most, ss, sp,
		checksum, ip, cs, relocations_at, overlay;
	uint16_t relocation[2];
} MzStart;

_Static_assert(sizeof(MzStart) == 32, "MZ layout");

static const uint8_t segment_word_behind_call[] = {
	0x2e, 0x8c, 0x1e, 0x08, 0x01, 0xe8, 0x02, 0x00, 0x01, 0x00, 0x2e,
	0x8e, 0x1e, 0x08, 0x01, 0xb8, 0x00, 0x4c, 0xcd, 0x21,
};

static const uint8_t table_in_data_segment[] = {
	0xb8, 0x02, 0x00, 0x8e, 0xd8, 0x8b, 0x1e, 0x00, 0x00, 0xff,
	0x97, 0x02, 0x00, 0xb8, 0x00, 0x4c, 0xcd, 0x21, 0x55, 0x8b,
	0xec, 0x5d, 0xc3, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x12, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static void write_programs(void) {
	const MzStart start = {
		.signature = {'M', 'Z'},
		.last_page_size = sizeof start + sizeof table_in_data_segment,
		.pages = 1,
		.relocations = 1,
		.header_size = sizeof start >> 4,
		.least = 16,
		.most = 0xffff,
		.ss = 3,
		.sp = 0x100,
		.relocations_at = offsetof(MzStart, relocation),
		.relocation = {1, 0},
	};
	add_bytes("word.com", segment_word_behind_call,
			  sizeof segment_word_behind_call);
	add_bytes("table.exe", &start, sizeof start);
	add_bytes("table.exe", table_in_data_segment, sizeof table_in_data_segment);
}

static void translate(char** argv, char* program, char* cle, const char* ir) {
	static uint8_t text[1 << 16];
	run(0, (char*[]){argv[1], program, NULL});
	run(0, (char*[]){argv[2], cle, NULL});
	add_bytes("programs.ir", text, read_bytes(ir, text, sizeof text));
}

int main(int argc, char** argv) {
	if (argc != 4) {
		fail("Usage: qgen-dos CLETS QGEN EXPECTED");
	}
	FILE* expected = open_file(argv[3], "r");
	enter_work();
	write_programs();
	translate(argv, "word.com", "word.com.cle", "word.com.ir");
	translate(argv, "table.exe", "table.exe.cle", "table.exe.ir");
	expect_blocks("programs.ir", expected);
}
