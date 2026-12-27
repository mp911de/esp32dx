#include "clets-test.h"

static const uint8_t code[] = {
	0x40, 0xb8, 0xff, 0xff, 0x43, 0x8e, 0xd8, 0x41, 0xfa, 0x42, 0x9d, 0xcb,
};

static void write_program(void) {
	const NeStart start = {
		.stub = {.signature = {'M', 'Z'}, .ne_header_at = sizeof(NeStub)},
		.header =
			{
				.signature = {'N', 'E'},
				.entry_table_at = sizeof(NeHeader) + sizeof(NeSegment),
				.entry_table_size = 9,
				.segments = 1,
				.segment_table_at = sizeof(NeHeader),
				.sector_shift = 4,
			},
		.segment = {.sector = sizeof start >> 4,
					.size = sizeof code,
					.flags = NE_HAS_RELOCATIONS,
					.memory = sizeof code},
		.entry_table = {2, 1, 1, 0, 0, 1, 4, 0, 0},
	};
	const NeRelocations selector = {
		.count = 1, .kind = NE_SELECTOR, .offset = 2, .target_segment = 1};
	add_bytes("program.exe", &start, sizeof start);
	add_bytes("program.exe", code, sizeof code);
	add_bytes("program.exe", &selector, sizeof selector);
}

int main(int argc, char** argv) {
	if (argc != 4) {
		fail("Usage: qgen-ne CLETS QGEN EXPECTED");
	}
	FILE* expected = open_file(argv[3], "r");
	enter_work();
	write_program();
	run(0, (char*[]){argv[1], "program.exe", NULL});
	run(0, (char*[]){argv[2], "program.exe.cle", NULL});
	expect_blocks("program.exe.ir", expected);
}
