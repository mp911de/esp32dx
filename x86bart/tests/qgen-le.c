#include "clets-test.h"

enum { PAGE = 4096, PAGES = 17, ZERO_PAGE = 3 };

static const uint8_t first_page[PAGE] = {
	0xb8, 0x78, 0x56, 0x34, 0x12, 0xbb, 0,    0,    0,    0, 0xcd, 0x20,
	0x0f, 0x00, 0x01, 0x00, 0x41, 0xfa, 0xe9, 0xe9, 0xff, 0, 0,
};
static const uint8_t last_page[] = {0x42, 0xc3};

typedef struct {
	LeHeader header;
	LeObject object;
	uint8_t page_map[PAGES][4];
	uint32_t fixup_page[3];
	uint8_t record[7], end;
} Start;

static void write_driver(void) {
	Start start = {
		.header =
			{
				.signature = {'L', 'E'},
				.cpu = 3,
				.pages = 2,
				.page_size = PAGE,
				.last_page_size = sizeof last_page,
				.object_table_at = offsetof(Start, object),
				.objects = 1,
				.page_map_at = offsetof(Start, page_map),
				.fixup_pages_at = offsetof(Start, fixup_page),
				.fixup_records_at = offsetof(Start, record),
				.pages_at = sizeof start,
			},
		.object = {.size = (PAGES - 1) * PAGE + sizeof last_page,
				   .flags = LE_READABLE | LE_EXECUTABLE | LE_32BIT,
				   .first_page = 1,
				   .pages = PAGES},
		.fixup_page = {0, sizeof start.record, sizeof start.record},
		.record = {7, 0, 6, 0, 1, 0, 0},
	};
	for (int i = 1; i < PAGES - 1; i++) {
		start.page_map[i][3] = ZERO_PAGE;
	}
	start.page_map[0][2] = 1;
	start.page_map[PAGES - 1][2] = 2;
	add_bytes("driver.386", &start, sizeof start);
	add_bytes("driver.386", first_page, sizeof first_page);
	add_bytes("driver.386", last_page, sizeof last_page);
}

int main(int argc, char** argv) {
	if (argc != 4) {
		fail("Usage: qgen-le CLETS QGEN EXPECTED");
	}
	FILE* expected = open_file(argv[3], "r");
	enter_work();
	write_driver();
	run(0, (char*[]){argv[1], "--format", "le", "driver.386", NULL});
	run(0, (char*[]){argv[2], "driver.386.cle", NULL});
	expect_blocks("driver.386.ir", expected);
}
