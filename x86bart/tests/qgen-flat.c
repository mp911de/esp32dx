#include "clets-test.h"

enum { CODE = 0x10000, DATA = 0x20000 };

typedef struct {
	LeHeader header;
	LeObject object[2];
	uint8_t page_map[2][4];
	uint32_t fixup_page[3];
	uint8_t record[3][7];
} Start;

typedef struct {
	const char *name, *cle, *ir;
	uint8_t code[32], code_size, data[16];
	uint8_t code_sites, from[3], object[3], to[3];
} Program;

static const Program program[] = {
	{"offset.386", "offset.386.cle", "offset.386.ir",
	 {0xc7, 0x04, 0xcd, 12, 0, 0, 0, 1, 0, 0, 0, 0xe9, 5, 0, 0, 0, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0x40, 0xa1, 4, 0, 0, 0, 0xc3}, 28, {0},
	 2, {3, 23, 0}, {2, 2, 1}, {12, 4, 0}},
	{"named.386", "named.386.cle", "named.386.ir",
	 {0xb8, 11, 0, 0, 0, 0xff, 0xd0, 0xc3, 0x90, 0x90, 0xb8, 0x1e, 0x0e, 0x1f, 0xc3, 0xc3}, 16, {0, 0, 0, 0, 10},
	 1, {1, 0, 4}, {1, 1, 1}, {11, 0, 10}},
	{"word.386", "word.386.cle", "word.386.ir",
	 {0xa3, 14, 0, 0, 0, 0x03, 0x05, 14, 0, 0, 0, 0xc3, 0x90, 0x90, 0x40, 0x41, 0x42, 0xc3}, 18, {0},
	 2, {1, 7, 0}, {1, 1, 1}, {14, 14, 0}},
};

static void write_program(const Program* p) {
	const uint32_t first = p->code_sites * 7;
	Start start = {
		.header =
			{
				.signature = {'L', 'E'},
				.cpu = 3,
				.pages = 2,
				.start_and_stack = {1, 0, 2, sizeof p->data},
				.page_size = 4096,
				.last_page_size = sizeof p->data,
				.object_table_at = offsetof(Start, object),
				.objects = 2,
				.page_map_at = offsetof(Start, page_map),
				.fixup_pages_at = offsetof(Start, fixup_page),
				.fixup_records_at = offsetof(Start, record),
				.pages_at = sizeof start,
			},
		.object = {{.size = p->code_size, .base = CODE, .flags = LE_READABLE | LE_EXECUTABLE | LE_32BIT, .first_page = 1, .pages = 1},
				   {.size = sizeof p->data, .base = DATA, .flags = LE_READABLE | LE_WRITABLE | LE_32BIT, .first_page = 2, .pages = 1}},
		.page_map = {{0, 0, 1, 0}, {0, 0, 2, 0}},
		.fixup_page = {0, first, sizeof start.record},
	};
	for (int i = 0; i < 3; i++) {
		memcpy(start.record[i], (const uint8_t[]){7, 0, p->from[i], 0, p->object[i], p->to[i], 0}, 7);
	}
	uint8_t page[4096] = {0};
	memcpy(page, p->code, p->code_size);
	add_bytes(p->name, &start, sizeof start);
	add_bytes(p->name, page, sizeof page);
	add_bytes(p->name, p->data, sizeof p->data);
}

int main(int argc, char** argv) {
	if (argc != 4) {
		fail("Usage: qgen-flat CLETS QGEN EXPECTED");
	}
	FILE* expected = open_file(argv[3], "r");
	enter_work();
	for (const Program* p = program; p < program + sizeof program / sizeof *program; p++) {
		static uint8_t text[1 << 16];
		write_program(p);
		run(0, (char*[]){argv[1], "--format", "le", (char*)p->name, NULL});
		run(0, (char*[]){argv[2], (char*)p->cle, NULL});
		add_bytes("programs.ir", text, read_bytes(p->ir, text, sizeof text));
	}
	expect_blocks("programs.ir", expected);
}
