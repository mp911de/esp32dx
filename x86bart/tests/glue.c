#include <sys/mman.h>
#include "clets-test.h"
#include "bartfile-dos.h"
static uint32_t ranges_read;
static BartfileRanges counted_ranges(const BartfileProgram* p, uint32_t function) {
	ranges_read++;
	return bartfile_dos_ranges(p, function);
}
#define bartfile_dos_ranges counted_ranges
#include "fast/fast.c"
#undef fast_exec

enum { RAM = 0x200000, SIZE = 0xab, FLAT_SIZE = 0x148, BOUNDS_SIZE = 0x1000, BUILT_SIZE = 0xb5, PATCHES = 40, PAUSE = 20, REAL_VECTOR = 8, FLAT_VECTOR = 0x20, SLICE = 4000, LONGEST = 300, HELD = 3, AWAY = 3, ENTRIES = 5, STRING_CLOCKS = 18, FAR_CELL = 0x50300 };
enum { DIRECTORY = 0x1000, PAGES = 0x2000, DESCRIPTORS = 0x3000, GATES = 0x3800, CODE = 0x28, DATA = 0x30, OWN_STACK = 0x38, ISR = 0xb2, POINTER = 0x140, POINTER_STACK = 0x11a, POINTER_DATA = 0x11e, SPLIT = 0x170, ASKED = 4096 };
enum { SERVE_SIZE = 0x3f, SERVE_SEGMENT = 0x2000, BUILT_PLACE = 0x3000, FLAT_PLACE = 0x300c0, PLACES = 64, APART = 0x101, LONG = 100 * SLICE, BUILD_SIZE = 0xa6, PORTS_SIZE = 0xa6, SWITCH_SIZE = 0xf4, THIRD = 0xd8, MOVED_SIZE = 0x5a, MOVED_SEGMENT = 0x2222 };
enum { WINDOWS_SIZE = 0x68, WINDOWS_ISR = 0x30, WINDOWS_CODE = 0x43, WINDOWS_HELD = 0x40, WINDOWS_CUT = 0x30, WINDOWS_ROUNDED = 0x89, WINDOWS_DATA = 0x4b, SYSTEM_CODE = 0x50, SYSTEM_DATA = 0x58, TASK = 0x3c00, TASK_STACK = 0x5f000, USER_SELECTOR = 7 };

static const u8 code_bytes[SIZE] = {
	0x31, 0xc0, 0x8e, 0xc0, 0x26, 0xc7, 0x06, 0x20, 0x00, 0x92, 0x01, 0x26, 0x8c, 0x0e, 0x22, 0x00, 0x31, 0xdb, 0x31, 0xf6, 0xb9, 0x0c, 0x00, 0xfb,
	0x51, 0xb9, 0x03, 0x00, 0x01, 0xcb, 0xe8, 0x29, 0x00, 0xe8, 0x40, 0x00, 0xe2, 0xf6, 0x2e, 0x88, 0x0e, 0x63, 0x01, 0x83, 0xc3, 0x03, 0x11, 0xde,
	0xd1, 0xc6, 0x31, 0xf3, 0x83, 0xee, 0x07, 0xe8, 0x36, 0x00, 0x59, 0x49, 0x75, 0xda, 0x2e, 0x89, 0x1e, 0xa5, 0x01, 0x2e, 0x89, 0x36, 0xa7, 0x01,
	0xeb, 0xfe, 0x53, 0xfa, 0x89, 0xd8, 0xf7, 0xe3, 0x01, 0xc6, 0x5b, 0xf7, 0xc6, 0x08, 0x00, 0x74, 0x05, 0x81, 0xf6, 0x34, 0x12, 0x43, 0xfb, 0x83,
	0xc3, 0x11, 0xc3, 0x00, 0x51, 0xb9, 0x03, 0x00, 0xd1, 0xc3, 0x01, 0xce, 0xe2, 0xfa, 0x59, 0xc3, 0x2e, 0x8a, 0x16, 0x8d, 0x01, 0x80, 0xc2, 0x05,
	0x2e, 0x88, 0x16, 0x8d, 0x01, 0x01, 0xde, 0x83, 0xf3, 0x55, 0xc1, 0xc3, 0x03, 0x01, 0xde, 0x81, 0xf3, 0xaa, 0x00, 0xc3, 0xba, 0x05, 0x00, 0x01,
	0xd3, 0xc3, 0x50, 0x2e, 0xff, 0x06, 0xa3, 0x01, 0x2e, 0xa1, 0xa3, 0x01, 0x2e, 0x01, 0x06, 0xa9, 0x01, 0x58, 0xcf,
};

static const u8 built_bytes[BUILT_SIZE] = {
	0x31, 0xc0, 0x8e, 0xc0, 0x26, 0xc7, 0x06, 0x20, 0x00, 0x97, 0x01, 0x26, 0x8c, 0x0e, 0x22, 0x00, 0xb8, 0x00, 0x20, 0x8e, 0xc0, 0xfb, 0xfc, 0xb9,
	0x06, 0x00, 0x89, 0xcf, 0xbb, 0x34, 0x12, 0xb8, 0x03, 0x47, 0xab, 0x88, 0xc8, 0xaa, 0xb8, 0x81, 0xf2, 0xab, 0x89, 0xd8, 0xab, 0xc1, 0xcb, 0x03,
	0xb0, 0x88, 0xaa, 0xb0, 0x87, 0xaa, 0x89, 0xc8, 0xab, 0xe2, 0xe4, 0xb0, 0xcb, 0xaa, 0xbb, 0xa5, 0x01, 0x89, 0xca, 0xb8, 0x05, 0x00, 0xb1, 0x0c,
	0x83, 0xc6, 0x01, 0x51, 0x9a, 0x06, 0x00, 0x00, 0x20, 0x59, 0xe2, 0xf4, 0xeb, 0xfe, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50, 0x2e, 0xa1, 0xa3, 0x01, 0x40, 0x2e, 0xa3, 0xa3, 0x01, 0x58, 0xcf, 0x00, 0x00, 0x11, 0x11, 0x11,
	0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11,
};

static const u8 flat_bytes[FLAT_SIZE] = {
	0x31, 0xdb, 0x31, 0xf6, 0xb9, 0x0c, 0x00, 0x00, 0x00, 0x51, 0xb9, 0x03, 0x00, 0x00, 0x00, 0x01, 0xcb, 0xe8, 0x4b, 0x00, 0x00, 0x00, 0xe8, 0x61,
	0x00, 0x00, 0x00, 0xe2, 0xf2, 0x88, 0x8d, 0x24, 0x01, 0x00, 0x00, 0x83, 0xc3, 0x03, 0x11, 0xde, 0xd1, 0xc6, 0x31, 0xf3, 0x83, 0xee, 0x07, 0xe8,
	0x56, 0x00, 0x00, 0x00, 0x59, 0x49, 0x75, 0xd1, 0xe8, 0x1d, 0x00, 0x00, 0x00, 0x26, 0x89, 0x1d, 0x00, 0x03, 0x00, 0x00, 0x1e, 0x07, 0x03, 0xb5,
	0x00, 0x03, 0x03, 0x00, 0x89, 0x9d, 0x34, 0x01, 0x00, 0x00, 0x89, 0xb5, 0x38, 0x01, 0x00, 0x00, 0xeb, 0xfe, 0x8e, 0x85, 0x1a, 0x01, 0x00, 0x00,
	0xc3, 0x53, 0x89, 0xd8, 0xf7, 0xe3, 0x01, 0xc6, 0x5b, 0xf7, 0xc6, 0x08, 0x00, 0x00, 0x00, 0x74, 0x07, 0x81, 0xf6, 0x34, 0x12, 0x00, 0x00, 0x43,
	0x83, 0xc3, 0x11, 0xc3, 0x51, 0xb9, 0x03, 0x00, 0x00, 0x00, 0xd1, 0xc3, 0x01, 0xce, 0xe2, 0xfa, 0x59, 0xc3, 0x8a, 0x95, 0xab, 0x00, 0x00, 0x00,
	0x80, 0xc2, 0x05, 0x88, 0x95, 0xab, 0x00, 0x00, 0x00, 0x01, 0xde, 0x83, 0xf3, 0x55, 0xc1, 0xc3, 0x03, 0x01, 0xde, 0x81, 0xf3, 0xaa, 0x00, 0x00,
	0x00, 0xc3, 0xba, 0x05, 0x00, 0x00, 0x00, 0x01, 0xd3, 0xc3, 0x50, 0x51, 0x1e, 0x06, 0x2e, 0x8b, 0x85, 0x1e, 0x01, 0x00, 0x00, 0x8e, 0xd8, 0x8e,
	0xc0, 0x3e, 0x89, 0xa5, 0x2c, 0x01, 0x00, 0x00, 0x3e, 0x8c, 0x95, 0x30, 0x01, 0x00, 0x00, 0x3e, 0x0f, 0xb2, 0xa5, 0x16, 0x01, 0x00, 0x00, 0xb9,
	0x14, 0x00, 0x00, 0x00, 0x51, 0xe8, 0x18, 0x00, 0x00, 0x00, 0x59, 0x49, 0x75, 0xf6, 0x3e, 0x0f, 0xb2, 0xa5, 0x2c, 0x01, 0x00, 0x00, 0x83, 0xa5,
	0x2c, 0x01, 0x00, 0x00, 0x00, 0x07, 0x1f, 0x59, 0x58, 0xcf, 0x53, 0x3e, 0x8b, 0x85, 0x28, 0x01, 0x00, 0x00, 0x8b, 0x5c, 0x24, 0x08, 0x3e, 0x01,
	0x9d, 0x28, 0x01, 0x00, 0x00, 0x3e, 0x01, 0x85, 0x3c, 0x01, 0x00, 0x00, 0x5b, 0xc3, 0x00, 0x02, 0x00, 0x00, 0x38, 0x00, 0x00, 0x00, 0x30, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xb2, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const u8 build_bytes[BUILD_SIZE] = {
	0xb8, 0x00, 0x30, 0x8e, 0xc0, 0xe8, 0x21, 0x00, 0x31, 0xc0, 0x31, 0xdb, 0xfb, 0xba, 0x03, 0x00, 0x9a, 0x00, 0x00, 0x00, 0x30, 0xbd, 0x80, 0x01,
	0xff, 0xd5, 0xe8, 0x63, 0x00, 0xc1, 0xc0, 0x03, 0x4a, 0x75, 0xed, 0x2e, 0xa3, 0xa4, 0x01, 0xeb, 0xfe, 0x31, 0xff, 0xb9, 0x06, 0x00, 0x26, 0xc7,
	0x05, 0x05, 0x11, 0x26, 0xc6, 0x45, 0x02, 0x22, 0x83, 0xc7, 0x03, 0x83, 0xf9, 0x01, 0x75, 0x05, 0x26, 0xc6, 0x05, 0xcb, 0x47, 0xe2, 0xe7, 0xc3,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x51, 0xb9, 0x03, 0x00, 0x50, 0x53, 0x01, 0xc3, 0x11, 0xd8, 0x01, 0xd8, 0x11, 0xc3, 0xf7, 0xc3,
	0x08, 0x00, 0x74, 0x04, 0x81, 0xf3, 0x34, 0x12, 0x5e, 0x01, 0xde, 0x11, 0xc6, 0x5d, 0x01, 0xeb, 0xe2, 0xe2, 0x59, 0xc3, 0x00, 0x00,
};

static const u8 serve_bytes[SERVE_SIZE] = {
	0x50, 0x53, 0x56, 0x55, 0x2e, 0xa1, 0x3d, 0x01, 0x89, 0xc3, 0x83, 0xc0, 0x07, 0xe8, 0x09, 0x00, 0x2e, 0xa3, 0x3d, 0x01, 0x5d, 0x5e, 0x5b, 0x58,
	0xcf, 0x51, 0xb9, 0x03, 0x00, 0x50, 0x53, 0x01, 0xc3, 0x11, 0xd8, 0x01, 0xd8, 0x11, 0xc3, 0xf7, 0xc3, 0x08, 0x00, 0x74, 0x04, 0x81, 0xf3, 0x34,
	0x12, 0x5e, 0x01, 0xde, 0x11, 0xc6, 0x5d, 0x01, 0xeb, 0xe2, 0xe2, 0x59, 0xc3, 0x00, 0x00,
};

static const u8 ports_bytes[PORTS_SIZE] = {
	0x31, 0xc0, 0x8e, 0xc0, 0x26, 0xc7, 0x06, 0x20, 0x00, 0x9a, 0x01, 0x26, 0x8c, 0x0e, 0x22, 0x00, 0xb8, 0x00, 0x20, 0x8e, 0xc0, 0xfc, 0x31, 0xc0,
	0x31, 0xff, 0xb9, 0x00, 0x01, 0xf3, 0xab, 0x31, 0xdb, 0xfb, 0xb9, 0x04, 0x00, 0x51, 0xe8, 0x0a, 0x00, 0x59, 0xe2, 0xf9, 0x2e, 0x89, 0x1e, 0xa4,
	0x01, 0xeb, 0xfe, 0xba, 0x00, 0x03, 0xbf, 0x10, 0x00, 0xb9, 0x05, 0x00, 0xf3, 0x6c, 0xb9, 0x07, 0x00, 0xbf, 0x21, 0x00, 0xf3, 0x6d, 0xb9, 0x06,
	0x00, 0x66, 0xf3, 0x6d, 0x66, 0xb9, 0x05, 0x00, 0x00, 0x00, 0x66, 0xbf, 0x80, 0x00, 0x00, 0x00, 0x67, 0x66, 0xf3, 0x6d, 0xfd, 0xb9, 0x03, 0x00,
	0xbf, 0x90, 0x00, 0xf3, 0x6d, 0xfc, 0x1e, 0x06, 0x1f, 0xbe, 0x10, 0x00, 0xb9, 0x30, 0x00, 0xf3, 0x6e, 0xb9, 0x09, 0x00, 0xbe, 0x21, 0x00, 0x26,
	0xf3, 0x6f, 0xb9, 0x04, 0x00, 0x66, 0xf3, 0x6f, 0x66, 0xb9, 0x0c, 0x00, 0x00, 0x00, 0x66, 0xbe, 0x10, 0x00, 0x00, 0x00, 0x66, 0xbf, 0xa0, 0x00,
	0x00, 0x00, 0x67, 0xf3, 0xa4, 0x1f, 0xed, 0x01, 0xc3, 0xc3, 0x50, 0x2e, 0xff, 0x06, 0xa2, 0x01, 0x58, 0xcf, 0x00, 0x00, 0x00, 0x00,
};

static const u8 switch_bytes[SWITCH_SIZE] = {
	0x31, 0xdb, 0x31, 0xf6, 0x31, 0xc0, 0xb9, 0x0c, 0x00, 0x00, 0x00, 0x89, 0xcf, 0x83, 0xe7, 0x03, 0x8b, 0x14, 0xbd, 0xc8, 0x00, 0x00, 0x00, 0xc6,
	0x02, 0xc3, 0x51, 0xe8, 0x4d, 0x00, 0x00, 0x00, 0x59, 0x8b, 0x14, 0xbd, 0xc8, 0x00, 0x00, 0x00, 0xc6, 0x02, 0x40, 0x51, 0xe8, 0x3c, 0x00, 0x00,
	0x00, 0x59, 0x8a, 0x85, 0xd8, 0x00, 0x00, 0x00, 0x24, 0x03, 0x04, 0x40, 0x8b, 0x14, 0xbd, 0xc8, 0x00, 0x00, 0x00, 0x88, 0x02, 0x51, 0xe8, 0x22,
	0x00, 0x00, 0x00, 0x59, 0x8b, 0x14, 0xbd, 0xc8, 0x00, 0x00, 0x00, 0xc6, 0x02, 0x40, 0x89, 0x1d, 0x8e, 0x00, 0x00, 0x00, 0x49, 0x75, 0xac, 0x89,
	0x9d, 0xdc, 0x00, 0x00, 0x00, 0x89, 0xb5, 0xe0, 0x00, 0x00, 0x00, 0xeb, 0xfe, 0x40, 0x01, 0xc3, 0xc1, 0xc3, 0x03, 0x01, 0xde, 0x40, 0x01, 0xc3,
	0xc1, 0xc3, 0x03, 0x01, 0xde, 0x40, 0x01, 0xc3, 0xc1, 0xc3, 0x03, 0x01, 0xde, 0x40, 0x01, 0xc3, 0xc1, 0xc3, 0x03, 0x01, 0xde, 0xc3, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50, 0xff, 0x85, 0xe4, 0x00, 0x00, 0x00, 0x8b, 0x85, 0xe4, 0x00, 0x00, 0x00, 0x01,
	0x85, 0xe8, 0x00, 0x00, 0x00, 0x58, 0xcf, 0x00, 0x6d, 0x00, 0x00, 0x00, 0x75, 0x00, 0x00, 0x00, 0x7d, 0x00, 0x00, 0x00, 0x85, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0xb2, 0x00, 0x00, 0x00,
};

static const u8 windows_bytes[WINDOWS_SIZE] = {
	0x31, 0xdb, 0x31, 0xf6, 0xb9, 0x0c, 0x00, 0xfa, 0xb8, 0x11, 0x11, 0x01, 0xc3, 0xfb, 0xc1, 0xc3, 0x03, 0x01, 0xde, 0x51, 0xe8, 0x14, 0x00, 0x59,
	0xfa, 0x31, 0xce, 0xfb, 0x01, 0xf3, 0x49, 0x75, 0xe6, 0x89, 0x1e, 0x60, 0x00, 0x89, 0x36, 0x62, 0x00, 0xeb, 0xfe, 0xfa, 0x11, 0xcb, 0xfb, 0xc3,
	0x50, 0xff, 0x06, 0x64, 0x00, 0xa1, 0x64, 0x00, 0x01, 0x06, 0x66, 0x00, 0x58, 0xcf, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const u8 cut_bytes[WINDOWS_SIZE] = {
	0x31, 0xdb, 0x31, 0xf6, 0xb9, 0x0c, 0x00, 0x81, 0xc3, 0x11, 0x11, 0x01, 0xde, 0xc1, 0xc3, 0x03, 0x31, 0xf3, 0x49, 0x75, 0xf2, 0x89, 0x1e, 0x60,
	0x00, 0x89, 0x36, 0x62, 0x00, 0xeb, 0xfe, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x31, 0xc0, 0x40, 0x40, 0xc3,
};

static const u8 moved_bytes[MOVED_SIZE] = {
	0x31, 0xc0, 0x8e, 0xc0, 0x26, 0xc7, 0x06, 0x20, 0x00, 0x41, 0x00, 0x26, 0x8c, 0x0e, 0x22, 0x00, 0x31, 0xdb, 0x31, 0xf6, 0xb9, 0x0c, 0x00, 0xfb,
	0xb8, 0x00, 0x00, 0x83, 0xc3, 0x11, 0x68, 0x00, 0x00, 0x5a, 0x01, 0xd6, 0x01, 0xc3, 0xc1, 0xc3, 0x03, 0x31, 0xde, 0xe8, 0x0e, 0x00, 0xe2, 0xe8,
	0x2e, 0x89, 0x1e, 0x52, 0x00, 0x2e, 0x89, 0x36, 0x54, 0x00, 0xeb, 0xfe, 0x01, 0xce, 0x11, 0xf3, 0xc3, 0x50, 0x2e, 0xff, 0x06, 0x56, 0x00, 0x2e,
	0xa1, 0x56, 0x00, 0x2e, 0x01, 0x06, 0x58, 0x00, 0x58, 0xcf, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const u16 flat_site[] = {POINTER, POINTER + 4, 0}, switch_site[] = {0x13, 0x24, 0x3f, 0x4f, 0x58, 0xc8, 0xcc, 0xd0, 0xd4, 0xec, 0xf0, 0}, moved_site[] = {0x19, 0x1f, 0};

static const u8 edge_bytes[0x24] = {
	0x40, 0x90, 0x90, 0x85, 0xf6, 0x75, 0x0c, 0x66, 0xba, 0x00, 0x43, 0x90, 0x90, 0x66, 0xbf, 0x00, 0x03, 0x00,
	0x00, 0x66, 0x2e, 0x89, 0x16, 0xff, 0x00, 0x66, 0x31, 0xfa, 0x46, 0x83, 0xfe, 0x40, 0x72, 0xde, 0xeb, 0xfe,
};

enum { TWO_OBJECTS = 4, TWO_CODE = 2, TWO_WORDS = 5, TWO_ROUNDS = 2, TWO_ENTRIES = 10, TWO_COPY = 0x60000, TWO_CHANGED = 0x1c, TWO_MIDDLE = 20, TWO_WARM = 8, TWO_APART = 7, SUBTRACT = 0x2b };
enum { TWO_PLAIN, TWO_PATCHED, TWO_MAPPED, TWO_RETURNS, TWO_DROPPED, TWO_COVERED, TWO_EVENTS };

static const u8 caller_bytes[] = {
	0xb9, 0x28, 0x00, 0x00, 0x00, 0xa1, 0x00, 0x00, 0x00, 0x00, 0xe8, 0x47, 0x00, 0x00, 0x00, 0xa3,
	0x00, 0x00, 0x00, 0x00, 0xba, 0x00, 0x00, 0x00, 0x00, 0xff, 0xd2, 0x43, 0x43, 0x83, 0xf9, 0x14,
	0x75, 0x2b, 0x50, 0xa1, 0x00, 0x00, 0x00, 0x00, 0x48, 0x74, 0x18, 0x48, 0x75, 0x1e, 0xa1, 0x00,
	0x00, 0x00, 0x00, 0xff, 0x35, 0x00, 0x00, 0x00, 0x00, 0x8f, 0x00, 0x0f, 0x20, 0xd8, 0x0f, 0x22,
	0xd8, 0xeb, 0x09, 0xb8, 0x00, 0x00, 0x00, 0x00, 0x80, 0x70, 0x1c, 0x55, 0x58, 0x49, 0x0f, 0x85,
	0xb1, 0xff, 0xff, 0xff, 0xeb, 0xfe, 0x01, 0xc8, 0x8d, 0x5c, 0x49, 0x07, 0xc3,
};

static const u8 called_bytes[] = {
	0x03, 0x1d, 0x04, 0x00, 0x00, 0x00, 0xe8, 0x0f, 0x00, 0x00, 0x00, 0x89, 0x1d, 0x04, 0x00, 0x00,
	0x00, 0x01, 0x1d, 0x08, 0x00, 0x00, 0x00, 0xeb, 0x0b, 0x90, 0x81, 0xf3, 0x34, 0x12, 0x00, 0x00,
	0xc1, 0xc3, 0x03, 0xc3, 0x3b, 0x0d, 0x0c, 0x00, 0x00, 0x00, 0x75, 0x03, 0xff, 0x04, 0x24, 0xc3,
};

enum { STARVED_VALUES = 12, STARVED_LOOP = 5, STARVED_EACH = 11, STARVED_END = STARVED_LOOP + STARVED_EACH * STARVED_VALUES, STARVED_FINISH = STARVED_END + 7, STARVED_PLAIN = STARVED_FINISH + 2, STARVED_DATA = STARVED_PLAIN + 8, STARVED_LEAST = 8, STARVED_SIZE = STARVED_DATA + STARVED_VALUES * (STARVED_LEAST + STARVED_VALUES - 1) };

static u8 starved_bytes[STARVED_SIZE];
static u16 starved_site[STARVED_VALUES + 1];
static bool starved_filled;

static u32 starved_value(u32 i) { return STARVED_DATA + i * (STARVED_LEAST + i - 1); }

enum { CROSS_ROUNDS = 40, CROSS_POINTER = 0x8d, CROSS_ADDS = 2, CROSS_VALUE = 0x300, CROSS_ENTRIES = 8 };

static const u8 cross_bytes[] = {
	0xb9, 0x28, 0x00, 0x2e, 0xff, 0x1e, 0x8d, 0x01, 0x01, 0xc8, 0x85, 0xd2, 0x0f, 0x84, 0x6f, 0x00, 0x60, 0x2e, 0x8e, 0x06, 0x8f, 0x01, 0xbf, 0x02,
	0x01, 0xbe, 0x00, 0x03, 0xb9, 0x01, 0x00, 0x26, 0x8a, 0x05, 0xfe, 0xc0, 0x88, 0x04, 0x4a, 0x74, 0x18, 0x4a, 0x74, 0x1c, 0x4a, 0x74, 0x1d, 0x4a,
	0x74, 0x1e, 0x4a, 0x74, 0x22, 0x4a, 0x74, 0x36, 0x4a, 0x74, 0x00, 0xfd, 0xf3, 0xa4, 0xfc, 0xeb, 0x3d, 0x26, 0xfe, 0x06, 0x02, 0x01, 0xeb, 0x36,
	0xf3, 0xa4, 0xeb, 0x32, 0xf3, 0xaa, 0xeb, 0x2e, 0xba, 0x00, 0x03, 0xf3, 0x6c, 0xeb, 0x27, 0x26, 0x8a, 0x26, 0x03, 0x01, 0x8c, 0xd1, 0x89, 0xe5,
	0x8c, 0xc3, 0x8e, 0xd3, 0xbc, 0x04, 0x01, 0x50, 0x8e, 0xd1, 0x89, 0xec, 0xeb, 0x10, 0x26, 0x66, 0xa1, 0xff, 0x00, 0x66, 0x05, 0x00, 0x00, 0x00,
	0x01, 0x26, 0x66, 0xa3, 0xff, 0x00, 0x61, 0x2e, 0xff, 0x1e, 0x8d, 0x01, 0x31, 0xc3, 0xe2, 0x02, 0xeb, 0xfe, 0xe9, 0x76, 0xff, 0x00, 0x00, 0x00,
	0x00,
};

static const u8 across_bytes[] = {0x83, 0xc3, 0x07, 0x56, 0x57, 0x89, 0xc6, 0x89, 0xdf, 0xe8, 0x03, 0x00, 0x5f, 0x5e, 0xcb, 0xc1, 0xc3, 0x03, 0x01, 0xd8, 0xc3};

enum { SPREAD_FUNCTIONS = 8, SPREAD_ROUNDS = 40, SPREAD_TABLE = 0x40, SPREAD_FIRST = 0x80, SPREAD_APART = 128 };

static u8 spread_bytes[SPREAD_FIRST + (SPREAD_FUNCTIONS - 1) * SPREAD_APART + 4] = {
	0x85, 0xd2, 0x74, 3 * SPREAD_FUNCTIONS, [28] = 0xb9, SPREAD_ROUNDS, 0x00, 0x31, 0xdb, 0x2e, 0xff, 0x97, SPREAD_TABLE, 0x01,
	0x83, 0xc3, 0x02, 0x83, 0xfb, 2 * SPREAD_FUNCTIONS, 0x75, 0xf3, 0x49, 0x75, 0xee, 0xeb, 0xfe,
};

enum { TIMER_EVENT = 200 };

static const u8 timer_bytes[] = {0x90, 0x81, 0xc3, 0x34, 0x12, 0xba, 0x00, 0x03, 0xb0, 0x01, 0xed, 0xb9, 0x00, 0x10, 0xe2, 0xfe, 0xeb, 0xfe};

static const u8 card_bytes[] = {0xbb, 0x34, 0x12, 0xbe, 0x05, 0x00, 0xbf, 0x06, 0x00, 0x01, 0xf7, 0xba, 0xc4, 0x03, 0xb9, 0x00, 0x02, 0xb0, 0x02, 0x43, 0x43, 0x43, 0x43, 0x43, 0xee, 0x43, 0x43, 0x43, 0xee, 0x49, 0x75, 0xf1, 0xeb, 0xfe};

enum { STATUS_FINISH = 0x32, STATUS_HANDLER = 0x34, STATUS_EVENT = 0x18000, STATUS_STEPS = 3000, STATUS_SLICES = 40, STATUS_WARM = 8, STATUS_MOST = 18000, STATUS_CALLS = 66, DENY_FINISH = 0x1a, DENY_HANDLER = 0x54800, DENY_FAULT = 0x54820, DENY_LOG = 0x55000, DENY_MOST = 14000, DENY_CALLS = 3 };

static const u8 status_bytes[] = {
	0xfb, 0xb9, 0x60, 0x00, 0x31, 0xdb, 0xbf, 0x62, 0x00, 0xbe, 0xd9, 0x03, 0xba, 0xda, 0x03, 0xec, 0xd1, 0xc3, 0x00, 0xc3, 0x87, 0xd6, 0xec, 0x87,
	0xd6, 0xd1, 0xc3, 0x00, 0xc3, 0xf6, 0xc1, 0x1f, 0x75, 0x0e, 0x52, 0xba, 0xc2, 0x03, 0x89, 0xf8, 0x83, 0xf7, 0x01, 0xee, 0xb2, 0xc0, 0xee, 0x5a,
	0xe2, 0xdd, 0xeb, 0xfe, 0x50, 0x52, 0x2e, 0x8b, 0x16, 0x00, 0x80, 0x2e, 0xa0, 0x02, 0x80, 0xee, 0x5a, 0x58, 0xcf,
};

static const u8 deny_bytes[] = {
	0xb9, 0x60, 0x00, 0x00, 0x00, 0x31, 0xdb, 0xba, 0xda, 0x03, 0x00, 0x00, 0xec, 0xd1, 0xc3, 0x00, 0xc3, 0xb2, 0xc5, 0x88, 0xc8, 0xee, 0xb2, 0xda,
	0xe2, 0xf2, 0xeb, 0xfe,
};
static const u8 deny_handler[] = {0x80, 0x64, 0x24, 0x09, 0xcf, 0xcf}, deny_fault[] = {0x83, 0xc4, 0x04, 0xff, 0x04, 0x24, 0xff, 0x05, 0x00, 0x50, 0x05, 0x00, 0xcf};

static const u8 rotate_bytes[] = {0xbb, 0x34, 0x12, 0xba, 0x21, 0x43, 0x83, 0xfa, 0x01, 0x74, 0x01, 0x90, 0x31, 0xc9, 0xb1, 0x03, 0xd3, 0xd3, 0x89, 0xde, 0xbb, 0x34, 0x12, 0xba, 0x21, 0x43, 0x83, 0xfa, 0x01, 0x74, 0x01, 0x90, 0x31, 0xc9, 0xb1, 0x03, 0xd3, 0xdb, 0x89, 0xdf, 0xbb, 0x34, 0x12, 0xba, 0x21, 0x43, 0x83, 0xfa, 0x01, 0x74, 0x01, 0x90, 0x31, 0xc9, 0xb1, 0x03, 0xc1, 0xd3, 0x03, 0x89, 0xdd, 0xbb, 0x34, 0x12, 0xba, 0x21, 0x43, 0x83, 0xfa, 0x01, 0x74, 0x01, 0x90, 0x31, 0xc9, 0xb1, 0x03, 0xc0, 0xda, 0x02, 0x83, 0xc1, 0x01, 0xeb, 0xfe};
static const u8 little_bytes[] = {0xfc, 0xfc, 0xfc, 0xfc, 0xb8, 0x01, 0x00, 0xb9, 0x02, 0x00, 0xba, 0x03, 0x00, 0xbb, 0x04, 0x00, 0xbe, 0x05, 0x00, 0xeb, 0xfe};
static const u8 borrow_bytes[] = {0xbb, 0x80, 0x00, 0xc1, 0xcb, 0x09, 0xa3, 0x00, 0x70, 0xbb, 0xff, 0xff, 0x30, 0xc9, 0x1b, 0x1e, 0x02, 0x70, 0x9f, 0x89, 0xc6, 0xeb, 0xfe};
static const u8 selector_bytes[] = {0x39, 0xfe, 0x9c, 0x58, 0x1e, 0x0f, 0xa9, 0x9c, 0x5b, 0xeb, 0xfe};
static const u8 absent_bytes[] = {
	0x8b, 0x1d, 0x10, 0x00, 0x30, 0x00, 0x31, 0xd2, 0x8a, 0x15, 0x10, 0x00, 0x30, 0x00, 0x66, 0x8b, 0x0d, 0x10, 0x00, 0x30, 0x00, 0xa1, 0xfe, 0xff,
	0x1f, 0x00, 0x01, 0xc3, 0xbe, 0xff, 0xff, 0x1f, 0x00, 0x03, 0x1e, 0x66, 0x8b, 0x06, 0x01, 0xc3, 0xc7, 0x05, 0x10, 0x00, 0x30, 0x00, 0x78, 0x56,
	0x34, 0x12, 0xc6, 0x05, 0x20, 0x00, 0x30, 0x00, 0x55, 0x66, 0xc7, 0x05, 0x30, 0x00, 0x30, 0x00, 0x55, 0x55, 0x03, 0x1d, 0x10, 0x00, 0x30, 0x00,
	0x02, 0x15, 0x20, 0x00, 0x30, 0x00, 0x66, 0x03, 0x15, 0x30, 0x00, 0x30, 0x00, 0x81, 0x05, 0x10, 0x00, 0x30, 0x00, 0x01, 0x01, 0x01, 0x01, 0xbe,
	0x10, 0x00, 0x30, 0x00, 0xad, 0x01, 0xc3, 0xac, 0x00, 0xc3, 0xc7, 0x05, 0xfe, 0xff, 0x1f, 0x00, 0x78, 0x56, 0x34, 0x12, 0x8b, 0x0d, 0xfc, 0xff,
	0x1f, 0x00, 0x66, 0xc7, 0x05, 0xfe, 0xff, 0x1f, 0x00, 0x00, 0x00, 0xeb, 0xfe,
};
static const u8 bounds_bytes[BOUNDS_SIZE] = {
	0x31, 0xff, 0xb9, 0x40, 0x00, 0x00, 0x00, 0xbe, 0x00, 0x00, 0x06, 0x00, 0xb8, 0xff, 0xff, 0xff, 0x00, 0x89, 0xc3, 0x81, 0xe3, 0x00, 0xff, 0x00,
	0x00, 0x88, 0xc3, 0x89, 0xca, 0x81, 0xca, 0xf0, 0x00, 0x00, 0x00, 0x81, 0xe2, 0xf0, 0x00, 0x00, 0x00, 0x01, 0xd3, 0x0f, 0xb7, 0xdb, 0x01, 0xdf,
	0x03, 0x3e, 0x03, 0x7e, 0x04, 0x03, 0x7e, 0x08, 0x03, 0x7e, 0x0c, 0x89, 0xc3, 0x81, 0xe3, 0x00, 0x00, 0x01, 0x00, 0x66, 0x89, 0xc3, 0x89, 0xc2,
	0x81, 0xe2, 0xff, 0xff, 0x00, 0x00, 0x01, 0xd3, 0xc1, 0xeb, 0x11, 0x8d, 0x3c, 0xdf, 0x49, 0x75, 0xb8, 0xb9, 0xfb, 0x00, 0x00, 0x00, 0xbe, 0x80,
	0xf0, 0x1f, 0x00, 0x31, 0xd2, 0xb8, 0x00, 0xff, 0x00, 0x00, 0x89, 0xc3, 0x81, 0xe3, 0x00, 0x0f, 0x00, 0x00, 0x88, 0xc3, 0x02, 0x14, 0x1e, 0x02,
	0x34, 0x1e, 0x02, 0x14, 0x1e, 0x02, 0x34, 0x1e, 0x40, 0x49, 0x75, 0xe6, 0x89, 0xfb, 0xeb, 0xfe,
};
static const u8 shift_bytes[] = {
	0xba, 0x30, 0x92, 0xb8, 0x01, 0x80, 0xc1, 0xe8, 0x04, 0x9c, 0x5b, 0x81, 0xe3, 0x00, 0x08, 0x01, 0xdf, 0xd1, 0xc7, 0xb8, 0x01, 0x80, 0xc1, 0xe8,
	0x01, 0x9c, 0x5b, 0x81, 0xe3, 0x00, 0x08, 0x01, 0xdf, 0xd1, 0xc7, 0xb8, 0x01, 0x80, 0xc0, 0xe8, 0x03, 0x9c, 0x5b, 0x81, 0xe3, 0x00, 0x08, 0x01,
	0xdf, 0xd1, 0xc7, 0x66, 0xb8, 0x01, 0x80, 0x00, 0x80, 0x66, 0xc1, 0xe8, 0x10, 0x9c, 0x5b, 0x81, 0xe3, 0x00, 0x08, 0x01, 0xdf, 0xd1, 0xc7, 0xb8,
	0x01, 0x80, 0x0f, 0xac, 0xd0, 0x04, 0x9c, 0x5b, 0x81, 0xe3, 0x00, 0x08, 0x01, 0xdf, 0xd1, 0xc7, 0xb8, 0x01, 0x80, 0x0f, 0xa4, 0xd0, 0x04, 0x9c,
	0x5b, 0x81, 0xe3, 0x00, 0x08, 0x01, 0xdf, 0xd1, 0xc7, 0xb8, 0x01, 0x80, 0xc1, 0xf8, 0x04, 0x9c, 0x5b, 0x81, 0xe3, 0x00, 0x08, 0x01, 0xdf, 0xd1,
	0xc7, 0xb8, 0x01, 0x80, 0xc1, 0xe0, 0x04, 0x9c, 0x5b, 0x81, 0xe3, 0x00, 0x08, 0x01, 0xdf, 0xd1, 0xc7, 0xeb, 0xfe};

static const u8 fused_bytes[] = {0xb8, 0x00, 0xb8, 0x8e, 0xc0, 0xb9, 0x04, 0x00, 0x26, 0x80, 0x3e, 0x00, 0x00, 0x00, 0x74, 0x01, 0x90, 0x26, 0xf6, 0x06, 0x00, 0x00, 0xff, 0x74, 0x01, 0x90, 0xe2, 0xec, 0xeb, 0xfe};
static const u8 stack_bytes[] = {
	0xb9, 0x0c, 0x00, 0x00, 0x00, 0xba, 0x38, 0x00, 0x00, 0x00, 0x8c, 0xdf, 0xbb, 0x02, 0x00, 0x00, 0x00, 0x8e, 0xd2, 0xbc, 0x00, 0x02, 0x00, 0x00,
	0x01, 0xc8, 0x4b, 0x75, 0xf6, 0x50, 0x5e, 0x8e, 0xd7, 0xbc, 0x00, 0x00, 0x04, 0x00, 0x49, 0x75, 0xe3, 0x85, 0xd2, 0x74, 0x0a, 0x9c, 0x0e, 0x8d,
	0x85, 0x37, 0x00, 0x00, 0x00, 0x50, 0xcf, 0xeb, 0xfe, 0xb2, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50, 0x3e, 0xff, 0x85, 0xbc, 0x00, 0x00, 0x00, 0x58, 0xcf, 0x00, 0x00, 0x00, 0x00,
};

static const u8 pad_bytes[] = {
	0xb9, 0x0c, 0x00, 0x00, 0x00, 0xe8, 0x0a, 0x00, 0x00, 0x00, 0xe8, 0x06, 0x00, 0x00, 0x00, 0x49, 0x75, 0xf3, 0xeb, 0xfe, 0x90, 0x8c, 0xd0, 0x8e, 0xd8, 0x8e, 0xc0, 0x83, 0xc3, 0x03, 0xc3,
	[0xb2] = 0x50, 0x3e, 0xff, 0x85, 0xbc, 0x00, 0x00, 0x00, 0x58, 0xcf, 0x00, 0x00, 0x00, 0x00,
};

static const u8 constant_bytes[] = {0x66, 0xb9, 0xf5, 0xb1, 0x65, 0x23, 0x66, 0xba, 0x4b, 0x59, 0xb7, 0x91, 0x29, 0xca, 0xa3, 0x00, 0x71, 0x9c, 0x58, 0x66, 0xb9, 0xdf, 0x6b, 0xf1, 0xd9, 0x66, 0xba, 0x31, 0x3f, 0x61, 0xcd, 0x01, 0xca, 0xa3, 0x00, 0x71, 0x9c, 0x58, 0x66, 0xb9, 0xc5, 0xbb, 0x87, 0xc3, 0x66, 0xba, 0xd1, 0xc5, 0x27, 0x11, 0x29, 0xca, 0xa3, 0x00, 0x71, 0x9c, 0x58, 0x66, 0xb9, 0x3d, 0x35, 0x4d, 0x41, 0x66, 0xba, 0x89, 0xeb, 0x2f, 0x1f, 0x01, 0xca, 0xa3, 0x00, 0x71, 0x9c, 0x58, 0xeb, 0xfe};

enum { VIDEO_TIMES = 4, VIDEO_SIZE = 73 + 6 * (VIDEO_TIMES - 1), VIDEO_FINISH = 0x127, VIDEO_BYTES = 0x40000, VIDEO_OPS = 2000, VIDEO_SCRIPT = 0x2000, VIDEO_READS = 0x8000, VIDEO_ROUNDS = 750, VIDEO_OPENS = 16 };

static const u8 video_bytes[VIDEO_SIZE] = {
	0xb8, 0x00, 0xa0, 0x8e, 0xc0, 0xfc, 0x8b, 0x0c, 0x8b, 0x7c, 0x02, 0x89, 0xfa, 0x8b, 0x44, 0x04, 0x83, 0xc6, 0x06, 0xe3, 0x14, 0x49, 0x74, 0x14,
	0x49, 0x74, 0x14, 0x49, 0x74, 0x16, 0x49, 0x74, 0x18, 0x49, 0x74, 0x18, 0x49, 0x74, 0x26, 0xeb, 0xfe, 0xee, 0xeb, 0xda, 0xef, 0xeb, 0xd7, 0x26,
	0x88, 0x05, 0xeb, 0xd2, 0x26, 0x89, 0x05, 0xeb, 0xcd, 0xaa, 0xeb, 0xca, 0x26, 0x8a, 0x05, 0x26, 0x8a, 0x05, 0x26, 0x8a, 0x05, 0x26, 0x8a, 0x05,
	0x88, 0x07, 0x43, 0xeb, 0xb9, 0x26, 0x08, 0x05, 0x26, 0x08, 0x05, 0x26, 0x08, 0x05, 0x26, 0x08, 0x05, 0xeb, 0xab,
};

enum { HELD_SIZE = 0x1000, HELD_FINISH = 0x68, HELD_POINTER = 0x6c, HELD_HANDLER = 0x80, HELD_PAGE = 0x60000, HELD_TABLE = 0x61000, HELD_OTHER = 0x80000, HELD_LATER = 0x70000, HELD_DIRECTORY = 0x4000, HELD_PAGES = 0x6000, HELD_STEPS = 4000, HELD_WARM = 8, HELD_LONGEST = 200, HELD_PASSES = 360, HELD_MOST = 22000, HELD_OPEN_MOST = 18000, HELD_UP = 0xd0000, HELD_STORE = 0x3b, HELD_AWAY = 10, HELD_STOP = 0x1800, HELD_FAULT = 14, HELD_ALONE = 20, HELD_VIDEO = 1024 };

static const u8 held_bytes[HELD_SIZE] = {
	0xbe, 0x00, 0x00, 0x06, 0x00, 0xbb, 0x00, 0x10, 0x06, 0x00, 0x31, 0xc0, 0x31, 0xed, 0xba, 0x04, 0x00, 0x00, 0x00, 0xb9, 0x3c, 0x00, 0x00, 0x00,
	0x03, 0x06, 0x0f, 0xb6, 0xf8, 0x03, 0x2c, 0xbb, 0xff, 0x46, 0x08, 0x49, 0x75, 0xf2, 0x0f, 0x20, 0xdf, 0x81, 0xf7, 0x00, 0x50, 0x00, 0x00, 0x0f,
	0x22, 0xdf, 0x4a, 0x75, 0xde, 0xb9, 0x3c, 0x00, 0x00, 0x00, 0xbb, 0x80, 0x21, 0x00, 0x00, 0xbf, 0x67, 0x00, 0x07, 0x00, 0x03, 0x06, 0x89, 0x3b,
	0x31, 0xc5, 0x49, 0x75, 0xf7, 0x0f, 0x20, 0xdf, 0x0f, 0x22, 0xdf, 0xb9, 0x3c, 0x00, 0x00, 0x00, 0xbf, 0x00, 0x00, 0x0a, 0x00, 0x03, 0x06, 0x88,
	0x07, 0x47, 0x03, 0x6e, 0x04, 0x49, 0x75, 0xf5, 0xeb, 0xfe, [HELD_POINTER] = HELD_HANDLER, [HELD_HANDLER] = 0x57, 0x0f, 0x20, 0xdf, 0x81, 0xf7, 0x00, 0x50, 0x00, 0x00, 0x0f,
	0x22, 0xdf, 0x5f, 0xcf,
};

enum { USER_SIZE = 0x558, USER_FINISH = 0x549, USER_MEMORY = 0x50000, USER_SYSTEM = 0x51, USER_FIXED, USER_GONE, USER_STUB = 0x54800, USER_SERVICE = 0x20, USER_FAULTS = 0x40, USER_LOG = 0x55000, USER_BYTES = 0x7000, USER_STEPS = 6000, USER_LONGEST = 200 };

static const u8 user_bytes[USER_SIZE] = {
	0xba, 0x03, 0x00, 0x00, 0x00, 0x52, 0xbe, 0x00, 0x00, 0x05, 0x00, 0x31, 0xc0, 0xb9, 0x14, 0x00, 0x00, 0x00, 0x03, 0x04, 0x8e, 0x89, 0x84, 0x8e,
	0x00, 0x01, 0x00, 0x00, 0x49, 0x75, 0xf3, 0xcd, 0x30, 0x8d, 0x9d, 0x3b, 0x00, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00,
	0x00, 0x00, 0xeb, 0x07, 0x8b, 0x0d, 0x08, 0x10, 0x05, 0x00, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x8d, 0x9d, 0x5c, 0x00, 0x00,
	0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x06, 0xa3, 0x0c, 0x10, 0x05, 0x00, 0xc3, 0x8b, 0x25, 0x20, 0x40,
	0x05, 0x00, 0x8d, 0x9d, 0x7c, 0x00, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x07, 0x01, 0x05, 0x10,
	0x10, 0x05, 0x00, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x9c, 0x00, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02,
	0x00, 0x00, 0x00, 0xeb, 0x07, 0x8a, 0x0d, 0x03, 0x10, 0x05, 0x00, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0xbb, 0x00, 0x00, 0x00,
	0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x06, 0xa3, 0x04, 0x20, 0x05, 0x00, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05,
	0x00, 0x8d, 0x9d, 0xdb, 0x00, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x07, 0xff, 0x05, 0x08, 0x20,
	0x05, 0x00, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x03, 0x05, 0x08, 0x20, 0x05, 0x00, 0x8d, 0x9d, 0x01, 0x01, 0x00, 0x00, 0x89, 0x25, 0x20,
	0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x07, 0x8b, 0x0d, 0x04, 0x30, 0x05, 0x00, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d,
	0x9d, 0x21, 0x01, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x07, 0x89, 0x0d, 0x08, 0x30, 0x05, 0x00,
	0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x41, 0x01, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00,
	0xeb, 0x07, 0x8b, 0x0d, 0xfe, 0x0f, 0x05, 0x00, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x61, 0x01, 0x00, 0x00, 0x89, 0x25, 0x20,
	0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x07, 0x89, 0x0d, 0xfe, 0x0f, 0x05, 0x00, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d,
	0x9d, 0x7c, 0x01, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x02, 0xfa, 0xc3, 0x8b, 0x25, 0x20, 0x40,
	0x05, 0x00, 0x9c, 0x59, 0x89, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x01, 0xc8, 0x8d, 0x9d, 0xa1, 0x01, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00,
	0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x02, 0xfb, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x9c, 0x59, 0x01, 0xc8, 0x68, 0xd7, 0x3e, 0x00, 0x00,
	0x9d, 0x9c, 0x59, 0x89, 0x0d, 0x44, 0x00, 0x05, 0x00, 0x6a, 0x02, 0x9d, 0x9c, 0x59, 0x89, 0x0d, 0x48, 0x00, 0x05, 0x00, 0x68, 0x02, 0x02, 0x00,
	0x00, 0x9d, 0xfc, 0xba, 0xa4, 0x03, 0x00, 0x00, 0x8d, 0x9d, 0xe5, 0x01, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00,
	0x00, 0xeb, 0x02, 0xec, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x00, 0x02, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8,
	0x02, 0x00, 0x00, 0x00, 0xeb, 0x02, 0xee, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x1c, 0x02, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40,
	0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x03, 0xe5, 0x60, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x39, 0x02, 0x00, 0x00,
	0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x04, 0x66, 0xe7, 0x61, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0xbf,
	0x00, 0x02, 0x05, 0x00, 0xb9, 0x05, 0x00, 0x00, 0x00, 0x8d, 0x9d, 0x5f, 0x02, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00,
	0x00, 0x00, 0xeb, 0x03, 0xf3, 0x6d, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0xbe, 0x00, 0x02, 0x05, 0x00, 0xb9, 0x05, 0x00, 0x00, 0x00, 0x8d,
	0x9d, 0x85, 0x02, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x03, 0xf3, 0x6e, 0xc3, 0x8b, 0x25, 0x20,
	0x40, 0x05, 0x00, 0x8d, 0x9d, 0xa0, 0x02, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x02, 0xf4, 0xc3,
	0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0xbd, 0x02, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb,
	0x04, 0x0f, 0x20, 0xc1, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0xda, 0x02, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8,
	0x02, 0x00, 0x00, 0x00, 0xeb, 0x04, 0x0f, 0x22, 0xd8, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0xf6, 0x02, 0x00, 0x00, 0x89, 0x25,
	0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x03, 0x0f, 0x06, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x17, 0x03,
	0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x08, 0x0f, 0x01, 0x15, 0x00, 0x00, 0x05, 0x00, 0xc3, 0x8b,
	0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x34, 0x03, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x04,
	0x0f, 0x01, 0xf0, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x50, 0x03, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02,
	0x00, 0x00, 0x00, 0xeb, 0x03, 0xcd, 0x31, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0xb9, 0x58, 0x00, 0x00, 0x00, 0x8d, 0x9d, 0x71, 0x03, 0x00,
	0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x03, 0x8e, 0xd9, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d,
	0x9d, 0x8d, 0x03, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x03, 0x8e, 0xc1, 0xc3, 0x8b, 0x25, 0x20,
	0x40, 0x05, 0x00, 0x8d, 0x9d, 0xa9, 0x03, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x03, 0x8e, 0xd1,
	0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0xbe, 0x00, 0x01, 0x05, 0x00, 0xbf, 0xf4, 0x0f, 0x05, 0x00, 0xb9, 0x08, 0x00, 0x00, 0x00, 0x8d, 0x9d,
	0xd4, 0x03, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x03, 0xf3, 0xa5, 0xc3, 0x8b, 0x25, 0x20, 0x40,
	0x05, 0x00, 0x01, 0xc8, 0xbf, 0xf6, 0x0f, 0x05, 0x00, 0xb9, 0x1e, 0x00, 0x00, 0x00, 0x8d, 0x9d, 0xfc, 0x03, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40,
	0x05, 0x00, 0xe8, 0x02, 0x00, 0x00, 0x00, 0xeb, 0x03, 0xf3, 0xaa, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xf8, 0xbe, 0xf8, 0x0f, 0x05,
	0x00, 0xbf, 0x00, 0x03, 0x05, 0x00, 0xb9, 0x06, 0x00, 0x00, 0x00, 0x8d, 0x9d, 0x29, 0x04, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8,
	0x02, 0x00, 0x00, 0x00, 0xeb, 0x03, 0xf3, 0xa5, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x46, 0x04, 0x00, 0x00, 0x89, 0x25, 0x20,
	0x40, 0x05, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0xbc, 0x20, 0x10, 0x05, 0x00, 0x50, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x63, 0x04,
	0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0xbc, 0x20, 0x10, 0x05, 0x00, 0x59, 0x8b, 0x25, 0x20, 0x40, 0x05,
	0x00, 0x8d, 0x9d, 0x80, 0x04, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0xbc, 0x20, 0x10, 0x05, 0x00, 0x60,
	0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0xa1, 0x04, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0xbc,
	0x20, 0x10, 0x05, 0x00, 0xe8, 0xaa, 0x00, 0x00, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0xbe, 0x04, 0x00, 0x00, 0x89, 0x25, 0x20,
	0x40, 0x05, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0xbc, 0x20, 0x10, 0x05, 0x00, 0xc3, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0xdb, 0x04,
	0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0xbc, 0x20, 0x10, 0x05, 0x00, 0xcb, 0x8b, 0x25, 0x20, 0x40, 0x05,
	0x00, 0x8d, 0x9d, 0xf8, 0x04, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0xbc, 0x20, 0x10, 0x05, 0x00, 0xcf,
	0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x8d, 0x9d, 0x15, 0x05, 0x00, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0xbc,
	0x20, 0x10, 0x05, 0x00, 0x9d, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x50, 0xe8, 0x2a, 0x00, 0x00, 0x00, 0x59, 0x01, 0xc8, 0x0e, 0xe8, 0x28, 0x00,
	0x00, 0x00, 0x01, 0xc8, 0x9c, 0x0e, 0x8d, 0x8d, 0x36, 0x05, 0x00, 0x00, 0x51, 0xcf, 0x03, 0x05, 0x04, 0x40, 0x05, 0x00, 0xa3, 0x08, 0x40, 0x05,
	0x00, 0x5a, 0x4a, 0x0f, 0x85, 0xbc, 0xfa, 0xff, 0xff, 0xeb, 0xfe, 0xc1, 0xc0, 0x03, 0x83, 0xc0, 0x07, 0xc3, 0x35, 0x34, 0x12, 0x00, 0x00, 0xcb,
};

static const u8 stub_bytes[] = {
	0x50, 0x36, 0xff, 0x05, 0x10, 0x40, 0x05, 0x00, 0x36, 0xa1, 0x20, 0x10, 0x05, 0x00, 0x58, 0xcf, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x1e, 0x50, 0xb8, 0x58, 0x00, 0x00, 0x00, 0x8e, 0xd8, 0xa1, 0x00, 0x10, 0x05, 0x00, 0xff, 0x05,
	0x00, 0x10, 0x05, 0x00, 0xff, 0x05, 0x08, 0x20, 0x05, 0x00, 0x58, 0x1f, 0xcf, 0x90, 0x90, 0x90, 0x6a, 0x0d, 0xe9, 0x79, 0x00, 0x00, 0x00, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x6a, 0x0e, 0xe9, 0x59, 0x00, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x6a, 0x0b, 0xe9, 0x39, 0x00, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x6a, 0x0c, 0xe9, 0x19, 0x00, 0x00, 0x00, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x50, 0x56, 0x1e, 0xb8, 0x58, 0x00, 0x00, 0x00, 0x8e, 0xd8, 0x8b, 0x35, 0x00, 0x50, 0x05, 0x00, 0xff, 0x05, 0x00, 0x50, 0x05, 0x00, 0xc1, 0xe6,
	0x05, 0x81, 0xc6, 0x20, 0x50, 0x05, 0x00, 0x8b, 0x44, 0x24, 0x0c, 0x89, 0x06, 0x8b, 0x44, 0x24, 0x10, 0x89, 0x46, 0x04, 0x8b, 0x44, 0x24, 0x14,
	0x89, 0x46, 0x08, 0x8b, 0x44, 0x24, 0x18, 0x89, 0x46, 0x0c, 0x8b, 0x44, 0x24, 0x1c, 0x83, 0xe0, 0xef, 0x89, 0x46, 0x10, 0x8b, 0x44, 0x24, 0x20,
	0x89, 0x46, 0x14, 0x0f, 0x20, 0xd0, 0x89, 0x46, 0x18, 0x89, 0x4e, 0x1c, 0x89, 0x5c, 0x24, 0x14, 0x1f, 0x5e, 0x58, 0x83, 0xc4, 0x08, 0xcf,
};

enum { GROUP_SIZE = 0x51c, GROUP_FINISH = 0x4d5, GROUP_HANDLER = 0x4fc, GROUP_VECTOR = 0x31 };

static const u8 group_bytes[GROUP_SIZE] = {
	0xc7, 0x05, 0x28, 0x40, 0x05, 0x00, 0x03, 0x00, 0x00, 0x00, 0xbe, 0x44, 0x33, 0x22, 0x11, 0xbf, 0x88, 0x77, 0x66, 0x55, 0xb9, 0xcc, 0xbb, 0xaa,
	0x99, 0xb8, 0x78, 0x56, 0x34, 0x12, 0x8d, 0x9d, 0x43, 0x00, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00,
	0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0x00, 0x02, 0x05, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x60, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05,
	0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14,
	0x48, 0x8d, 0x9d, 0x86, 0x00, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05,
	0x00, 0xe0, 0x01, 0x05, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x61, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40,
	0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0xc9, 0x00,
	0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0x10, 0x40, 0x05, 0x00,
	0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x60, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01,
	0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0x0c, 0x01, 0x00, 0x00, 0x89, 0x2d, 0x24,
	0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0x10, 0x30, 0x05, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05,
	0x00, 0x60, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0,
	0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0x4f, 0x01, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25,
	0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0x00, 0x30, 0x05, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x60, 0xeb, 0x00, 0x8b,
	0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00,
	0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0x92, 0x01, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7,
	0x05, 0x2c, 0x40, 0x05, 0x00, 0xe0, 0x2f, 0x05, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x61, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00,
	0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48,
	0x8d, 0x9d, 0xd5, 0x01, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00,
	0xf0, 0x2f, 0x05, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x61, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05,
	0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0x18, 0x02, 0x00,
	0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0x10, 0x10, 0x05, 0x00, 0x8b,
	0x25, 0x2c, 0x40, 0x05, 0x00, 0x60, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8,
	0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0x5b, 0x02, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40,
	0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0xf0, 0x0f, 0x05, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00,
	0x61, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03,
	0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0x9e, 0x02, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20,
	0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0x00, 0x10, 0x05, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x60, 0xeb, 0x00, 0x8b, 0x2d,
	0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05,
	0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0xe1, 0x02, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05,
	0x2c, 0x40, 0x05, 0x00, 0x02, 0x02, 0x05, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x60, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b,
	0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d,
	0x9d, 0x24, 0x03, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0x0c,
	0x10, 0x02, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x60, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00,
	0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0x67, 0x03, 0x00, 0x00,
	0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0xec, 0x0f, 0x02, 0x00, 0x8b, 0x25,
	0x2c, 0x40, 0x05, 0x00, 0x61, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31,
	0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0xaa, 0x03, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05,
	0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0x10, 0x00, 0x0a, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x60,
	0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b,
	0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d, 0xed, 0x03, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40,
	0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0xf0, 0xff, 0x09, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x61, 0xeb, 0x00, 0x8b, 0x2d, 0x24,
	0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00,
	0x8d, 0x14, 0x48, 0x8d, 0x9d, 0x30, 0x04, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c,
	0x40, 0x05, 0x00, 0x60, 0x00, 0x0a, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x60, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25,
	0x20, 0x40, 0x05, 0x00, 0x01, 0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x8d, 0x9d,
	0x73, 0x04, 0x00, 0x00, 0x89, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0x40, 0x00,
	0x0a, 0x00, 0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x61, 0xeb, 0x00, 0x8b, 0x2d, 0x24, 0x40, 0x05, 0x00, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0x01,
	0xc8, 0x01, 0xf8, 0x31, 0xf0, 0xc1, 0xc0, 0x03, 0x8b, 0x0d, 0x40, 0x00, 0x05, 0x00, 0x8d, 0x14, 0x48, 0x89, 0x25, 0x20, 0x40, 0x05, 0x00, 0x89,
	0x2d, 0x24, 0x40, 0x05, 0x00, 0x8d, 0xa5, 0xf8, 0x04, 0x00, 0x00, 0xb9, 0x90, 0x90, 0x90, 0xb8, 0x60, 0x8b, 0x25, 0x20, 0x40, 0x05, 0x00, 0xe8,
	0x3c, 0x00, 0x00, 0x00, 0x01, 0x05, 0x44, 0x00, 0x05, 0x00, 0xbe, 0x00, 0x03, 0x05, 0x00, 0x89, 0x06, 0x89, 0x4e, 0x04, 0x89, 0x7e, 0x0c, 0xcd,
	0x31, 0xff, 0x0d, 0x28, 0x40, 0x05, 0x00, 0x0f, 0x85, 0x49, 0xfb, 0xff, 0xff, 0xeb, 0xfe, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0xb8, 0x04, 0x03, 0x02, 0x01,
	0x83, 0xc0, 0x07, 0xc3, 0x60, 0x8d, 0x9c, 0x24, 0x00, 0xf0, 0xff, 0xff, 0x89, 0xe6, 0xc7, 0x05, 0x2c, 0x40, 0x05, 0x00, 0x10, 0xe0, 0x05, 0x00,
	0x8b, 0x25, 0x2c, 0x40, 0x05, 0x00, 0x60, 0x61, 0x89, 0xf4, 0x61, 0xcf,
};

enum { DRAW_SIZE = 0x10000, DRAW_FINISH = 0xd6, DRAW_HANDLER = 0x180, DRAW_EVENT = 0x50400, DRAW_TEXTURE = 0x120000, DRAW_STEPS = 4000, DRAW_SLICES = 40, DRAW_WARM = 8, DRAW_MOST = 6300 };

static const u8 draw_bytes[DRAW_SIZE] = {
	0xbe, 0x00, 0x00, 0x12, 0x00, 0x31, 0xc0, 0xbb, 0x09, 0x00, 0x00, 0x00, 0x31, 0xd2, 0xbf, 0x00, 0x01, 0x0a, 0x00, 0xb9, 0x0e, 0x00, 0x00, 0x00,
	0x8a, 0x14, 0x06, 0x88, 0x17, 0x83, 0xc0, 0x07, 0x25, 0xff, 0x00, 0x00, 0x00, 0x8a, 0x34, 0x06, 0x88, 0x77, 0x50, 0x01, 0xc3, 0x81, 0xe3, 0xff,
	0x00, 0x00, 0x00, 0x8a, 0x14, 0x1e, 0x88, 0x57, 0x01, 0x83, 0xc7, 0x4f, 0x49, 0x75, 0xd9, 0xbf, 0x60, 0x00, 0x0a, 0x00, 0xb9, 0x0e, 0x00, 0x00,
	0x00, 0x8a, 0x14, 0x06, 0x8a, 0x34, 0x1e, 0x66, 0x89, 0x17, 0x83, 0xc0, 0x05, 0x25, 0xff, 0x00, 0x00, 0x00, 0x01, 0xc3, 0x81, 0xe3, 0xff, 0x00,
	0x00, 0x00, 0x8a, 0x14, 0x1e, 0x88, 0x57, 0x02, 0x66, 0x89, 0x57, 0x51, 0x83, 0xc7, 0xef, 0x49, 0x75, 0xd7, 0xbf, 0xa8, 0xff, 0x0a, 0x00, 0xb9,
	0x0e, 0x00, 0x00, 0x00, 0x8a, 0x14, 0x06, 0x88, 0x17, 0x83, 0xc0, 0x07, 0x25, 0xff, 0x00, 0x00, 0x00, 0x8a, 0x34, 0x06, 0x88, 0x77, 0x50, 0x01,
	0xc3, 0x81, 0xe3, 0xff, 0x00, 0x00, 0x00, 0x8a, 0x14, 0x1e, 0x88, 0x57, 0x01, 0x83, 0xc7, 0x01, 0x49, 0x75, 0xd9, 0xbf, 0x90, 0xff, 0x09, 0x00,
	0xb9, 0x0e, 0x00, 0x00, 0x00, 0x8a, 0x14, 0x06, 0x8a, 0x34, 0x1e, 0x66, 0x89, 0x17, 0x83, 0xc0, 0x05, 0x25, 0xff, 0x00, 0x00, 0x00, 0x01, 0xc3,
	0x81, 0xe3, 0xff, 0x00, 0x00, 0x00, 0x8a, 0x14, 0x1e, 0x88, 0x57, 0x02, 0x66, 0x89, 0x57, 0x51, 0x83, 0xc7, 0x11, 0x49, 0x75, 0xd7, 0xeb, 0xfe,
	[DRAW_HANDLER] = 0x50, 0x52, 0x8b, 0x15, 0x00, 0x04, 0x05, 0x00, 0xa1, 0x04, 0x04, 0x05, 0x00, 0x66, 0xef, 0x5a, 0x58, 0xcf,
};

enum { COLUMN_SIZE = 148 };

static const u8 column_bytes[COLUMN_SIZE] = {
	0x31, 0xc0, 0x8e, 0xc0, 0x26, 0xc7, 0x06, 0x20, 0x00, 0x80, 0x01, 0x26, 0x8c, 0x0e, 0x22, 0x00, 0xb8, 0x00, 0x20, 0x8e, 0xc0, 0xfc, 0x31, 0xff,
	0x31, 0xdb, 0x31, 0xd2, 0xb9, 0x04, 0x00, 0xb8, 0x8a, 0x44, 0xab, 0x88, 0xd0, 0xaa, 0x42, 0xbe, 0x05, 0x00, 0xb0, 0x26, 0xaa, 0xb8, 0x88, 0x85,
	0xab, 0x89, 0xd8, 0xab, 0x83, 0xc3, 0x50, 0x4e, 0x75, 0xf0, 0x49, 0x75, 0xe2, 0xb0, 0xcb, 0xaa, 0xfb, 0xb8, 0x00, 0xa0, 0x8e, 0xc0, 0xb9, 0x04,
	0x00, 0x31, 0xff, 0xbe, 0x00, 0x01, 0x51, 0x9a, 0x00, 0x00, 0x00, 0x20, 0x59, 0x47, 0x83, 0xc6, 0x10, 0xe2, 0xf3, 0xeb, 0xfe,
	[0x80] = 0x50, 0x52, 0x1e, 0xb8, 0x00, 0x50, 0x8e, 0xd8, 0x8b, 0x16, 0x00, 0x04, 0xa1, 0x04, 0x04, 0xef, 0x1f, 0x5a, 0x58, 0xcf,
};

static const struct Case {
	const char *name, *file;
	const u8* code;
	u32 size, segment, base, ip, finish, changed, stack, held, away, entries;
	bool flat, serve, paged, two, freed, windows, user, open;
	const u16* site;
	char *most, *marks;
} edge = {"a store over the first byte of code", "edge.com", edge_bytes, sizeof edge_bytes, 0x1000, 0x10100, 0x100, 0x122, 0x24, 0xf0, 0, 0, 0, false},
  cross = {"calls between two programs", "cross.com", cross_bytes, sizeof cross_bytes, 0x1000, 0x10100, 0x100, 0x188, 0, 0xff00, 0, 0, 0, false},
  spread = {"a table of entries with more than one set", "spread.com", spread_bytes, sizeof spread_bytes, 0x1000, 0x10100, 0x100, 0x131, 0, 0xff00, 0, 0, 0, false},
  timer = {"a port write that moves a timer", "timer.com", timer_bytes, sizeof timer_bytes, 0x1000, 0x10100, 0x100, 0x110, 10, 0xff00, 0, 0, 0, false},
  card_port = {"a port write after the card is due", "card.com", card_bytes, sizeof card_bytes, 0x1000, 0x10100, 0x100, 0x120, 0, 0xff00, 0, 0, 0, false},
  polling = {"a loop that polls the retrace status", "status.com", status_bytes, sizeof status_bytes, 0x1000, 0x10100, 0x100, 0x100 + STATUS_FINISH, 0, 0xff00, 0, 0, 0, false},
  denied = {"a loop that polls while an interrupt takes the ports away", "deny.386", deny_bytes, sizeof deny_bytes, 0, 0x20000, 0x20000, 0x20000 + DENY_FINISH, 0, 0x40000, 0, 0, 0, true, .site = (const u16[]){0}, .user = true},
  rotate = {"rotates through a carry that XOR cleared", "rotate.com", rotate_bytes, sizeof rotate_bytes, 0x1000, 0x10100, 0x100, 0x153, 0, 0xff00, 0, 0, 0, false},
  constant = {"a shared routine with many constants", "constant.com", constant_bytes, sizeof constant_bytes, 0x1000, 0x10100, 0x100, 0x14c, 0, 0xff00, 0, 0, 0, false},
  borrow = {"SBB with a carry that XOR cleared", "borrow.com", borrow_bytes, sizeof borrow_bytes, 0x1000, 0x10100, 0x100, 0x115, 0, 0xff00, 0, 0, 0, false},
  selector = {"flags kept over POP GS", "selector.386", selector_bytes, sizeof selector_bytes, 0, 0x20000, 0x20000, 0x20009, 0, 0x40000, 0, 0, 0, true, .site = (const u16[]){0}},
  no_memory = {"accesses past the end of RAM", "absent.386", absent_bytes, sizeof absent_bytes, 0, 0x20000, 0x20000, 0x20000 + sizeof absent_bytes - 2, 0, 0x40000, 0, 0, 0, true, .open = true, .site = (const u16[]){0}},
  bounds = {"the largest value of a register whose low part was set", "bounds.386", bounds_bytes, sizeof bounds_bytes, 0, 0x20000, 0x20000, 0x20086, 0, 0x40000, 0, 0, 0, true, .open = true, .site = (const u16[]){0}, .most = "--most=8"},
  bound_pages = {"the same over two pages", "bounds.386", bounds_bytes, sizeof bounds_bytes, 0, 0x20000, 0x20000, 0x20086, 0, 0x40000, 0, 0, 0, true, .site = (const u16[]){0}, .most = "--most=8"},
  stack = {"an interrupt due behind MOV SS", "stack.386", stack_bytes, sizeof stack_bytes, 0, 0x20000, 0x20000, 0x20037, 0, 0x40000, 0, 0, 0, true, .site = (const u16[]){0x39, 0}},
  pad = {"a NOP that runs into a jump target", "pad.386", pad_bytes, sizeof pad_bytes, 0, 0x20000, 0x20000, 0x20012, 0, 0x40000, 1, 0, 0, true, .site = (const u16[]){0}},
  starved = {"an object whose samples are mostly data", "starved.386", starved_bytes, STARVED_SIZE, 0, 0x20000, 0x20000, 0x20000 + STARVED_FINISH, STARVED_PLAIN + 2, 0x40000, 0, 0, 0, true, .site = starved_site},
  little = {"one shared routine of 6 bytes", "little.com", little_bytes, sizeof little_bytes, 0x1000, 0x10100, 0x100, 0x113, 0, 0xff00, 0, 0, 0, false},
  shifts = {"the overflow flag of a shift", "shift.com", shift_bytes, sizeof shift_bytes, 0x1000, 0x10100, 0x100, 0x189, 0, 0xff00, 0, 0, 0, false},
  fused = {"a jump after a compare with video memory", "fused.com", fused_bytes, sizeof fused_bytes, 0x1000, 0x10100, 0x100, 0x11c, 0, 0xff00, 0, 0, 0, false},
  video = {"writes to planar video memory", "video.com", video_bytes, VIDEO_SIZE, 0x1000, 0x10100, 0x100, VIDEO_FINISH, 0, 0xff00, 0, 0, 0, false},
  drawing = {"loops that draw while an interrupt changes the card", "draw.386", draw_bytes, DRAW_SIZE, 0, 0x20000, 0x20000, 0x20000 + DRAW_FINISH, 0, 0x40000, 0, 0, 0, true, .site = (const u16[]){0}, .most = "--most=8"},
  holding = {"a loop that holds its pages", "held.386", held_bytes, HELD_SIZE, 0, 0x20000, 0x20000, 0x20000 + HELD_FINISH, 0, 0x40000, 0, 0, 0, true, .site = (const u16[]){HELD_POINTER, HELD_POINTER + 4, 0}, .most = "--most=8"},
  column = {"built code that draws a column", "column.com", column_bytes, COLUMN_SIZE, 0x1000, 0x10100, 0x100, 0x15b, 0, 0xff00, 0, 0, 0, false, .marks = "  built 0 5 8 85882600 3 16s %eax %edi %es_base\n  built 1 3 16 448a0000 2 8s %eax %esi %ds_base\n"},
  faulting = {"faults at level 3", "user.386", user_bytes, USER_SIZE, 0, 0x20000, 0x20000, 0x20000 + USER_FINISH, 0, 0x40000, 0, 0, 0, true, .site = (const u16[]){0}, .user = true},
  grouped = {"groups of accesses at level 3", "group.386", group_bytes, GROUP_SIZE, 0, 0x20000, 0x20000, 0x20000 + GROUP_FINISH, 0, 0x40000, 0, 0, 0, true, .site = (const u16[]){0}, .user = true},
  shortened = {"a code segment", "windows.exe", cut_bytes, WINDOWS_SIZE, WINDOWS_CODE, 0x20000, 0, 0x1d, 0x9, 0xff00, HELD, AWAY, ENTRIES, .windows = true},
  cases[] = {
	{"paragraph", "glue.com", code_bytes, SIZE, 0x1000, 0x10100, 0x100, 0x148, 0x61, 0xff00, HELD, 0, ENTRIES, false},
	{"high memory", "glue.com", code_bytes, SIZE, 0xfff0, 0x100000, 0x100, 0x148, 0x61, 0xff00, HELD, 0, ENTRIES, false},
	{"upper memory", "glue.com", code_bytes, SIZE, 0xd000, 0xd0100, 0x100, 0x148, 0x61, 0xff00, HELD, 0, ENTRIES, false},
	{"rebuilt code", "build.com", build_bytes, BUILD_SIZE, 0x1000, 0x10100, 0x100, 0x127, 0x96, 0xff00, HELD, 0, 4, false, .serve = true},
	{"rebuilt code in upper memory", "build.com", build_bytes, BUILD_SIZE, 0xd000, 0xd0100, 0x100, 0x127, 0x96, 0xff00, HELD, 0, 4, false, .serve = true},
	{"virtual 8086", "glue.com", code_bytes, SIZE, 0xd0e8, 0xd0f80, 0x100, 0x148, 0x61, 0xff00, HELD, 0, ENTRIES, false, .paged = true},
	{"built code", "built.com", built_bytes, BUILT_SIZE, 0x1000, 0x10100, 0x100, 0x154, 0x4a, 0xff00, 5, 0, ENTRIES, false},
	{"string ports", "ports.com", ports_bytes, PORTS_SIZE, 0x1000, 0x10100, 0x100, 0x131, 0x3a, 0xff00, HELD, 0, ENTRIES, false},
	{"flat", "glue.386", flat_bytes, FLAT_SIZE, 0, 0x20000, 0x20000, 0x20058, 0xab, 0x40000, HELD, AWAY, ENTRIES, true, .site = flat_site},
	{"flat at level 3", "glue.386", flat_bytes, FLAT_SIZE, 0, 0x20000, 0x20000, 0x20058, 0xab, 0x40000, HELD, AWAY, ENTRIES, true, .site = flat_site, .user = true},
	{"two versions", "switch.386", switch_bytes, SWITCH_SIZE, 0, 0x20000, 0x20000, 0x2006b, THIRD, 0x40000, HELD, 0, ENTRIES, true, .site = switch_site},
	{"moved code", "moved.exe", moved_bytes, MOVED_SIZE, 0x1000, 0x10000, 0, 0x3a, 0x1d, 0xff00, HELD, 0, ENTRIES, false, .site = moved_site},
	{"16-bit protected mode", "windows.exe", windows_bytes, WINDOWS_SIZE, WINDOWS_CODE, 0x20000, 0, 0x29, 0x9, 0xff00, 8, AWAY, ENTRIES, .windows = true},
	{"two code segments", "two.386", caller_bytes, sizeof caller_bytes, 0, 0x20000, 0x20000, 0x20054, 0, 0x40000, .flat = true, .two = true},
	{"a program in memory that another one gave back", "glue.com", code_bytes, SIZE, 0x1200, 0x12100, 0x100, 0x148, 0x61, 0xff00, HELD, 0, ENTRIES, .freed = true},
}, *the;

typedef struct {
	u32 r[8], flags;
	u8 program[BOUNDS_SIZE];
	u32 instructions, interpreted, entries, delivered, raised;
	int saved_ip;
	bool finished;
} Result;

static bool timer_clock;

static void build_module(char* const command[]) {
	char* with[16] = {command[0], timer_clock ? "--clock=timer" : "--clock=counted"};
	const char* bart = NULL;
	int n = 2;
	for (int i = 1; command[i]; i++) {
		with[n++] = command[i];
		if (!strcmp(command[i], "-o")) bart = command[i + 1];
	}
	run(0, with);
	if (!timer_clock) return;
	BartfileHeader head;
	char name[24];
	FILE* f = open_file(bart, "rb");
	if (fread(&head, sizeof head, 1, f) != 1) fail("%s: cannot read", bart);
	fclose(f);
	snprintf(name, sizeof name, "%08x.clock", head.crc);
	if (rename("frinc.clock", name)) fail("%s: no list of instruction counts", bart);
}

static u8 *memory;
static CPUI386* cpu;
static bool taken[0x10000];
static int saved_ip;
static u32 delivered, late_limit, latest;
static u8 change;
static u32 device;

static int next_interrupt(void* pic) {
	saved_ip = (int)cpu->next_ip;
	delivered = (u32)cpu->cycle;
	return the->flat || the->windows ? FLAT_VECTOR : REAL_VECTOR;
}

static u32 device_read(void) { return device = device * 1103515245 + 12345; }
static void device_write(u32 v) { device = (device << 5 | device >> 27) ^ v; }
static u8 device_read8(void* o, int port) { return device_read() >> 16; }
static u16 device_read16(void* o, int port) { return device_read() >> 16; }
static u32 device_read32(void* o, int port) { return device_read(); }
static void device_write8(void* o, int port, u8 v) { device_write(v); }
static void device_write16(void* o, int port, u16 v) { device_write(v); }
static void device_write32(void* o, int port, u32 v) { device_write(v); }

static int device_read_string(void* o, int port, u8* to, int size, int count) {
	if (count > REAL_VECTOR) count = REAL_VECTOR;
	for (int i = 0; i < count; i++) {
		const u32 v = size == 4 ? device_read() : device_read() >> 16;
		memcpy(to + i * size, &v, size);
	}
	return count;
}

static u8* reserve(void) {
	u8* const room = mmap(NULL, 0x100000000 + PROGRAM_NEAR_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
	u8* const from = (u8*)(((uintptr_t)room + 0xffffffff - PROGRAM_NEAR & ~0xffffffffull) + PROGRAM_NEAR);
	if (room == MAP_FAILED || mprotect(from, PROGRAM_NEAR_BYTES, PROT_READ | PROT_WRITE)) fail("no memory");
	return from;
}

static CPU_CB* new_cpu(void) {
	CPU_CB* cb;
	cpu = cpui386_new(3, (char*)memory, RAM, &cb);
	cb->pic_read_irq = next_interrupt;
	cb->io_read8 = device_read8;
	cb->io_read16 = device_read16;
	cb->io_read32 = device_read32;
	cb->io_write8 = device_write8;
	cb->io_write16 = device_write16;
	cb->io_write32 = device_write32;
	cb->io_read_string = device_read_string;
	cpui386_reset(cpu);
	return cb;
}

static void find_programs(void) {
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
}

static void limit_lateness(const char* translation) {
	static struct {
		u32 key, clocks, path, to[16], targets;
	} block[256];
	char line[512], kind[16];
	u32 blocks = 0, to, longest = 0;
	bool paged = false;
	FILE* f = open_file(translation, "r");
	while (fgets(line, sizeof line, f)) {
		if (!strncmp(line, "segments ", 9)) paged = !strstr(line, " flat32\n");
		if (sscanf(line, "block %x %15s", &to, kind) == 2) {
			if (blocks == sizeof block / sizeof *block) fail("%s: too many blocks", translation);
			memset(&block[blocks], 0, sizeof *block);
			block[blocks++].key = to;
			if (!strcmp(kind, "interp")) block[blocks - 1].clocks = LONG;
		} else if (blocks && !strncmp(line, "  insn ", 7)) block[blocks - 1].clocks++;
		else if (blocks && !strncmp(line, "  rep ", 6)) block[blocks - 1].clocks += STRING_CLOCKS;
		else if (blocks && sscanf(line, " jump %x", &to) == 1) {
			if (block[blocks - 1].targets == 16) fail("%s: too many jumps", translation);
			block[blocks - 1].to[block[blocks - 1].targets++] = to;
		}
	}
	fclose(f);
	for (bool again = true; again && !paged;) {
		again = false;
		for (u32 i = 0; i < blocks; i++) {
			u32 next = 0;
			for (u32 t = 0; t < block[i].targets; t++)
				for (u32 k = 0; k < blocks; k++) if (block[k].key == block[i].to[t] && block[k].key > block[i].key && block[k].path > next) next = block[k].path;
			const u32 path = block[i].clocks >= LONG ? 0 : block[i].clocks + next;
			again |= path != block[i].path;
			block[i].path = path;
			if (path > longest) longest = path;
		}
	}
	if (longest + STRING_CLOCKS > late_limit) late_limit = longest + STRING_CLOCKS;
}

static void note_lateness(u32 raised, int wanted) {
	if (raised - (u32)wanted > latest) latest = raised - (u32)wanted;
}

static void descriptor(int selector, u32 low, u32 high) {
	AOT_M32(memory + DESCRIPTORS + selector) = low;
	AOT_M32(memory + DESCRIPTORS + selector + 4) = high;
}

static void size_windows(u32 size) { descriptor(WINDOWS_CODE & ~7, the->base << 16 | (size - 1), the->base >> 16 | 0xfb00); }

static void protect(void) {
	AOT_M32(memory + DIRECTORY) = PAGES | 0x27;
	for (u32 page = 0; page < 1024; page++) AOT_M32(memory + PAGES + page * 4) = page << 12 | 0x67;
	descriptor(CODE, 0xffff, 0xcf9b00);
	descriptor(DATA, 0xffff, 0xcf9300);
	descriptor(OWN_STACK, 0x3ff, the->user ? 0x40f305 : 0x409305);
	size_windows(WINDOWS_SIZE);
	descriptor(WINDOWS_DATA & ~7, the->base << 16 | 0xffff, the->base >> 16 | 0xf300);
	if (the->user) {
		descriptor(CODE, 0xffff, 0xcffb00);
		descriptor(DATA, 0xffff, 0xcff300);
		descriptor(SYSTEM_CODE, 0xffff, 0xcf9b00);
		descriptor(SYSTEM_DATA, 0xffff, 0xcf9300);
		AOT_M32(memory + TASK + 4) = TASK_STACK;
		AOT_M32(memory + TASK + 8) = SYSTEM_DATA;
		cpu->seg[SEG_TR] = (struct I386Segment){.base = TASK, .limit = 0x67, .flags = 0x8b};
		cpu->seg[SEG_LDT] = (struct I386Segment){.base = DESCRIPTORS, .limit = 0x7ff, .flags = 0x82};
	}
	const u32 isr = the->windows ? WINDOWS_ISR : the->base + ISR;
	AOT_M32(memory + GATES + FLAT_VECTOR * 8) = (the->windows ? WINDOWS_CODE : CODE) << 16 | (isr & 0xffff);
	AOT_M32(memory + GATES + FLAT_VECTOR * 8 + 4) = (isr & 0xffff0000) | (the->windows ? 0x8600 : 0x8e00);
	cpu->gdt.base = DESCRIPTORS;
	cpu->idt.base = GATES;
	cpu->gdt.limit = cpu->idt.limit = 0x7ff;
	cpu->cr3 = DIRECTORY;
	cpu->cr0 = CR0_PG | 1;
	direct_bounds(cpu);
	tlb_clear(cpu);
}

static void start(void) {
	if (!the->flat) memset(memory, 0, 0x400);
	if (the->serve) {
		memcpy(memory + SERVE_SEGMENT * 16 + 0x100, serve_bytes, SERVE_SIZE);
		AOT_M32(memory + REAL_VECTOR * 4) = SERVE_SEGMENT << 16 | 0x100;
	}
	if (the->paged) {
		cpu->flags = VM | 0x3002;
		cpu->cpl = 3;
	}
	device = 1;
	const u32 at = the->base;
	const u8 old = memory[at + the->changed];
	memcpy(memory + at, the->code, the->size);
	for (const u16* s = the->site; s && *s; s++) {
		if (the->flat) AOT_M32(memory + at + *s) += at;
		else AOT_M16(memory + at + *s) += s == the->site ? MOVED_SEGMENT : the->segment;
	}
	if (the->flat) AOT_M32(memory + FAR_CELL) = 0;
	for (u32 i = 0; the->user && the->code == flat_bytes && i < 2; i++) memory[at + (i ? POINTER_DATA : POINTER_STACK)] |= USER_SELECTOR;
	for (u32 i = 0; starved_filled && i < STARVED_VALUES; i++) memory[at + starved_value(i)] = (u8)(i + 1);
	memory[at + the->changed] += change;
	if (memory[at + the->changed] != old) bart_note_write(at + the->changed, 1);
	memset(cpu->gprx, 0, sizeof cpu->gprx);
	if (the->user) cpu->cpl = 3;
	for (int i = 0; i < 6; i++) set_seg(cpu, i, the->windows && i != SEG_CS ? WINDOWS_DATA : !the->flat ? the->segment : (i == SEG_CS ? CODE : DATA) | (the->user ? USER_SELECTOR : 0));
	cpu->gprx[4].r32 = the->stack;
	cpu->gprx[5].r32 = the->flat ? at : 0;
	cpu->flags = the->flat ? 2 | IF | (the->user ? 0x3000 : 0) : the->paged ? VM | 0x3002 : the->windows ? 0x3002 | IF : 2;
	if (the->windows) cpu->cpl = 3;
	cpu->cc.mask = 0;
	cpu->intr = false;
	cpu->next_ip = the->ip;
	saved_ip = -1;
}

static Result run_program(int slice, int interrupt) {
	Result r = {0};
	start();
	const unsigned long from = (unsigned long)cpu->cycle;
	const u64 before = insns_interp;
	const u32 calls = bart_calls;
	int left = interrupt;
	for (int i = 0; i < 1 << 16 && !r.finished; i++) {
		const unsigned long at = (unsigned long)cpu->cycle;
		cpui386_step(cpu, interrupt >= 0 && left > 0 && left < slice ? left : slice);
		left -= (int)((unsigned long)cpu->cycle - at);
		if (interrupt >= 0 && left <= 0 && saved_ip < 0 && !cpu->intr) {
			r.raised = (u32)((unsigned long)cpu->cycle - from);
			cpu->intr = true;
		}
		r.finished = cpu->next_ip == the->finish && (interrupt < 0 || saved_ip >= 0);
	}
	if (cpu->shutdown) fail("%s: the program stops at %x", the->name, cpu->ip);
	refresh_flags(cpu);
	for (int i = 0; i < 8; i++) r.r[i] = cpu->gprx[i].r32;
	r.flags = cpu->flags;
	memcpy(r.program, memory + the->base, the->size);
	r.instructions = (u32)((unsigned long)cpu->cycle - from);
	r.interpreted = (u32)(insns_interp - before);
	r.entries = bart_calls - calls;
	r.saved_ip = saved_ip;
	if (saved_ip >= 0) r.delivered = delivered - (u32)from;
	if (!programs && saved_ip >= 0) taken[saved_ip & 0xffff] = true;
	return r;
}

static bool same(const Result* a, const Result* b) {
	return a->finished && b->finished && !memcmp(a->r, b->r, sizeof a->r) && a->flags == b->flags && !memcmp(a->program, b->program, the->size);
}

static u32 due[2 * SLICE];
static int due_ip[2 * SLICE];

static int compare(const char* name, const Result* want, bool interrupted, int cases, u32 most) {
	int differ = 0, elsewhere = 0, worst = 0, moved = 0;
	u32 interpreted = 0;
	for (int n = 1; n <= cases; n++) {
		const Result r = interrupted ? run_program(cases, n) : run_program(n, -1);
		differ += !same(&r, want);
		elsewhere += interrupted && !taken[r.saved_ip & 0xffff];
		if (interrupted) note_lateness(r.raised, n);
		if (interrupted && !change) moved += r.raised >= sizeof due / sizeof *due || r.delivered != due[r.raised] || r.saved_ip != due_ip[r.raised];
		if (r.interpreted > interpreted) worst = n, interpreted = r.interpreted;
	}
	const bool good = !differ && !elsewhere && !moved && interpreted <= most && latest <= late_limit;
	printf("%s: %s, %d positions, %d differ, %d interrupts where the interpreter takes none, %d at another clock or place, at most %u of %u clocks late, at most %u interpreted at position %d\n",
		   name, good ? "ok" : "wrong", cases, differ, elsewhere, moved, latest, late_limit, interpreted, worst);
	return !good;
}

enum { LEAVE_ANYWHERE = 1 << 30, LEAVE_WARM = 8, LEAVE_CARELESS = 5 };

static void raise_asked(void) { cpu->intr = true; }

static bool ask(bool (*one)(void), u32 at, bool careless) {
	program_ask = (ProgramAsk){.at = bart_rv_retired + at, .raise = raise_asked, .careless = careless, .every = program_ask.every};
	const bool good = one();
	program_ask.at = ~0ull;
	return good;
}

static u32 asked_late(void) {
	const s32 behind = (s32)(delivered - program_ask.clock);
	return program_ask.open && behind > 0 ? (u32)behind : 0;
}

static int asked_anywhere(const char* name, bool (*one)(void), u64 instructions, u32 apart) {
	u32 asked = 0, wrong = 0, refused = 0, spoiled = 0, late = 0, careless = 0, lost = 0, tried = 0;
	if (!timer_clock) return 0;
	for (int i = 0; i < LEAVE_WARM; i++) ask(one, 0, false);
	for (u32 at = 0; at < instructions; at += apart, asked++) {
		wrong += !ask(one, at, false);
		refused += program_ask.refused != 0;
		spoiled += program_ask.spoiled;
		if (asked_late() > late) late = asked_late();
	}
	for (u32 at = 0; at < instructions; at += LEAVE_CARELESS * apart, tried++) {
		const bool same_end = ask(one, at, true) && !program_ask.spoiled;
		careless += !same_end;
		lost += same_end && asked_late() > late_limit;
	}
	const bool good = !wrong && !spoiled && refused && careless && late <= late_limit;
	printf("%s, asked to leave at %u RISC-V instructions in turn: %s, %u wrong, %u later because s10 was no flag, %u spoil a register of the caller, at most %u of %u clocks late, with s10 cleared anywhere %u of %u wrong and %u lost\n",
		   name, asked, good ? "ok" : "wrong", wrong, refused, spoiled, late, late_limit, careless, tried, lost);
	return !good;
}

static const Result* asked_want;

static bool asked_program(void) {
	const Result r = run_program((int)asked_want->instructions, LEAVE_ANYWHERE);
	bool known = false;
	u32 last = 0;
	for (u32 i = 0; i < sizeof due / sizeof *due && !known; i++) {
		known = due[i] == r.delivered && due_ip[i] == r.saved_ip;
		if (due[i] > last) last = due[i];
	}
	return (known || r.delivered > last) && same(&r, asked_want);
}

static int asked_result(const Result* want) {
	const u64 before = bart_rv_retired;
	run_program((int)want->instructions, -1);
	asked_want = want;
	return asked_anywhere(the->name, asked_program, bart_rv_retired - before, 61);
}

static Result run_patched(int patch) {
	change = (u8)patch;
	const Result r = run_program(SLICE, -1);
	change = 0;
	return r;
}

static int restore(const Result* want, int patches) {
	int differ = 0;
	for (int i = 1; i <= patches; i++) {
		const Result r = run_patched(i);
		differ += !same(&r, &want[i]);
	}
	Result r;
	for (int i = 0; i < PAUSE; i++) r = run_patched(0);
	const bool good = !differ && same(&r, want) && r.interpreted <= the->away;
	printf("%d patches, then the original bytes: %s, %d differ, %u interpreted\n", patches, good ? "ok" : "wrong", differ, r.interpreted);
	return !good;
}

static int proven_once(u32 ip, u32 first, u32 inside, u32 last) {
	u32 bank, function, asked = 0;
	run_program(SLICE, -1);
	start();
	cpu->next_ip = ip;
	if (!program_owns(cpu) || !bartfile_dos_entry(&program->file, program_key(the->segment, cpu->next_ip), &bank, &function)) fail("no function at %x", cpu->next_ip);
	program_ready(cpu, function, cpu->next_ip);
	const u32 from = the->base + first, code = the->base + inside, to = the->base + last;
	for (int i = 0; i < SLICE / 10; i++) {
		const u32 before = bart_checks;
		memory[from] = memory[to] = (u8)i;
		bart_note_write(from, 1);
		bart_note_write(to, 1);
		if (!program_ready(cpu, function, cpu->next_ip)) fail("the function is refused after its operand changed");
		if (i > HELD) asked += bart_checks - before;
	}
	memory[code] ^= 1;
	bart_note_write(from, 1);
	bart_note_write(code, 1);
	bart_note_write(to, 1);
	const bool stale = program_ready(cpu, function, cpu->next_ip), good = !asked && !stale;
	memory[code] ^= 1;
	bart_note_write(code, 1);
	printf("two bytes %u apart rewritten %d times: %s, %u proofs, changed code between them is %s\n", to - from, SLICE / 10, good ? "ok" : "wrong", asked, stale ? "accepted" : "refused");
	return !good;
}

static void release_all(void) {
	for (ProgramSlot* s = program_slot; s < program_slot + PROGRAM_SLOTS; s++) program_release(s);
}

static u32 run_long(u32 cycles, int interrupt) {
	u32 interpreted = 0;
	for (const u32 from = (u32)cpu->cycle; (u32)cpu->cycle - from < cycles;) interpreted += run_program(SLICE, interrupt).interpreted;
	return interpreted;
}

static int more_proofs_than_fit(void) {
	enum { FUNCTIONS = 4096, STEPS = 100000, ROW = 0x12345 };
	static ProgramSlot slot;
	static u8 accepted[FUNCTIONS], want[FUNCTIONS];
	static ProgramProof proof[FUNCTIONS];
	slot.file.head.nfunction = FUNCTIONS;
	slot.accepted = accepted;
	slot.proof = proof;
	u32 seed = 0x2545f491, wrong = 0, lost = 0, most = 0, all = 0, open = 0;
	const u32 row = program_rows.row[0];
	program_rows.row[0] = ROW;
	for (int i = 0; i < STEPS; i++) {
		seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
		const u32 f = seed % FUNCTIONS;
		ProgramProof* const p = program_proof_new(&slot, f);
		p->first = 1 + f, p->last = f;
		accepted[f] = want[f] = seed >> 31;
		wrong += p->function != f || program_proof(&slot, f) != p;
		if (i % 1000) continue;
		u32 held = 0, use = 0;
		for (u32 k = 0; k < FUNCTIONS; k++) {
			const ProgramProof* const q = program_proof(&slot, k);
			held += q != NULL;
			use += accepted[k];
			lost += accepted[k] != want[k];
			wrong += q && q->first != 1 + k;
			u32 n = 0;
			while (!q && n < slot.losts && (k < slot.lost[n].from || k > slot.lost[n].to)) n++;
			open += accepted[k] && !q && n == slot.losts;
		}
		if (held > most) most = held;
		if (use > all) all = use;
	}
	const bool kept = program_rows.row[0] == ROW;
	program_rows.row[0] = row;
	const u32 room = program_proofs(&slot);
	const bool good = !wrong && !lost && !open && kept && slot.dropped && most <= room && all > room;
	printf("more proofs than fit: %s, %u wrong, %u accepted functions share %u places, %u places given up, %u functions lost, %u open to stores, jumps %s\n", good ? "ok" : "wrong", wrong, all, room, slot.dropped, lost, open, kept ? "kept" : "wiped");
	return !good;
}

enum { WINDOW_STEP = 64, WINDOWS = 0xa0000 / WINDOW_STEP };
static struct {
	u32 from, to;
} store_window[2][WINDOWS];

static void store_windows(int turn) {
	enum { WORD = BARTFILE_STORE_TO / 4 };
	static AotState s;
	const u32 to = program_word[WORD];
	for (u32 i = 0; i < WINDOWS; i++) {
		s.ram_end = 0xa0000 - 3;
		s.base[SEG_SS] = i * WINDOW_STEP;
		program_room_known = false;
		program_store_window(&s);
		store_window[turn][i].from = s.store_from;
		store_window[turn][i].to = program_word[WORD];
	}
	program_room_known = false;
	program_word[WORD] = to;
}

static u32 windows_changed(const u8* code) {
	static u32 below[0xa000 + 1];
	u32 bad = 0;
	for (u32 i = 0; i < 0xa000; i++) below[i + 1] = below[i] + code[i];
	for (u32 i = 0; i < WINDOWS; i++) {
		const u32 at = i * WINDOW_STEP, was = store_window[0][i].from, end = store_window[0][i].to, from = store_window[1][i].from, to = store_window[1][i].to;
		if (was <= at && at < end) bad += from != was || to != end;
		else bad += from < to && below[(to + 2) / 16 + 1] != below[from / 16];
	}
	return bad;
}

static int rewritten_after_a_drop(const Result* want) {
	u32 differ = 0, dropped = 0, window = 0, reads = 0;
	for (int i = 0; i <= PATCHES; i++) {
		for (int k = 0; k < HELD; k++) run_program(SLICE, -1);
		static u8 code[0xa000];
		memset(code, 0, sizeof code);
		if (!i) store_windows(0);
		for (ProgramSlot* s = program_slot; s < program_slot + PROGRAM_SLOTS; s++)
			for (ProgramProof* p = s->proof; s->owner && p && p < s->proof + program_proofs(s); p++) {
				if (!s->accepted[p->function] || !p->first) continue;
				for (u32 at = (s->origin >> 4) + p->first - 1; !program_system(s->file.dos.kind) && at <= (s->origin >> 4) + p->last && at < 0xa000; at++) code[at] = 1;
				program_lost(s, p->function);
				*p = (ProgramProof){0};
				s->dropped++;
				dropped++;
			}
		const u32 read = ranges_read;
		if (!i) store_windows(1), window = windows_changed(code);
		reads += ranges_read - read;
		const Result r = run_patched(i);
		differ += !same(&r, &want[i]);
	}
	const bool good = !differ && dropped && !window && !reads;
	printf("code rewritten after its proof was dropped: %s, %u of %d runs differ, %u proofs dropped, %u ranges read for a store window, %u windows wrong\n", good ? "ok" : "wrong", differ, PATCHES + 1, dropped, reads, window);
	return !good;
}

static bool sleeps_after_idling(ProgramSlot* s) {
	cpu->cycle += 2 * PROGRAM_SLEEP;
	program_check(cpu);
	return s->owner && !s->awake;
}

static void forgive(ProgramSlot* s) {
	program_written(cpu);
	program_besides_share();
	s->stored = false;
	s->beside = s->paid = 0;
}

static int idle_until_stored_into(const Result* want) {
	ProgramSlot* s = program_slot;
	for (int i = 0; i < HELD; i++) run_program(SLICE, -1);
	while (s < program_slot + PROGRAM_SLOTS && !(s->awake && s->lo == the->base)) s++;
	if (s == program_slot + PROGRAM_SLOTS) return 0;
	forgive(s);
	const bool wiped = sleeps_after_idling(s);
	const u32 before = bart_checks;
	Result r = run_program(SLICE, -1);
	const u32 checks = bart_checks - before;
	bool right = same(&r, &want[0]);
	forgive(s);
	cpu->cycle += 2 * PROGRAM_SLEEP;
	r = run_patched(1);
	right &= same(&r, &want[1]);
	const bool slept = sleeps_after_idling(s);
	r = run_program(SLICE, -1);
	right &= same(&r, &want[0]);
	const bool good = !wiped && !checks && right && slept;
	printf("a program that idles: %s, %s, %u checks when it runs again, %s after a store into it, results %s\n", good ? "ok" : "wrong", wiped ? "wiped" : "kept", checks, slept ? "asleep" : "awake", right ? "right" : "wrong");
	return !good;
}

static u32 beside_code(const ProgramSlot* s) {
	for (u32 at = s->lo; at < s->lo + s->n; at++)
		if (bart_page_is_watched(at) && !program_covered(cpu, at, at + 1)) return at;
	return 0;
}

static u32 stores_until_asleep(ProgramSlot* s, u32 at, u32 most) {
	for (u32 n = 0; n < most; n++) {
		bart_note_write(at, 1);
		program_written(cpu);
		if (sleeps_after_idling(s)) return n + 1;
	}
	return most;
}

static int idle_while_stored_beside(const Result* want) {
	enum { MOST = 4096 };
	ProgramSlot* s = program_slot;
	for (int i = 0; i < HELD; i++) run_program(SLICE, -1);
	while (s < program_slot + PROGRAM_SLOTS && !(s->awake && s->lo == the->base)) s++;
	if (s == program_slot + PROGRAM_SLOTS) return 0;
	u32 stores[2], price[2];
	bool right = true;
	forgive(s);
	for (int i = 0; i < 2; i++) {
		const u32 at = beside_code(s);
		program_besides_share();
		price[i] = s->proven + s->paid;
		stores[i] = s->beside;
		stores[i] += at ? stores_until_asleep(s, at, MOST) : 0;
		const Result r = run_program(SLICE, -1);
		right &= same(&r, &want[0]);
	}
	const bool good = stores[0] == price[0] + 1 && stores[1] == price[1] + 1 && price[1] > price[0] && right;
	printf("stores beside the code of a program that idles: %s, asleep after %u at a price of %u, then after %u at %u, results %s\n", good ? "ok" : "wrong", stores[0], price[0], stores[1], price[1], right ? "right" : "wrong");
	return !good;
}

static int two_share_a_row(void) {
	enum { FIRST = 0x47f, SECOND = 0x147f, REAL = 0xfdc8, THIRD = 0x1af };
	static const struct {
		u32 sel;
		bool real;
	} pairs[][2] = {{{FIRST, false}, {SECOND, false}}, {{REAL, true}, {THIRD, false}}, {{FIRST, true}, {FIRST, false}}};
	u32 wrong = 0;
	for (u32 i = 0; i < sizeof pairs / sizeof *pairs; i++) {
		memset(program_selector, 0, PROGRAM_SELECTORS * sizeof *program_selector);
		ProgramSelector* at[2];
		for (u32 k = 0; k < 2; k++) {
			at[k] = program_selector_of(pairs[i][k].sel, pairs[i][k].real);
			*at[k] = (ProgramSelector){.sel = (u16)pairs[i][k].sel, .limit = pairs[i][k].real ? 0 : 0xffff, .known = true};
		}
		for (u32 k = 0; k < 2; k++) wrong += at[0] == at[1] || program_selector_of(pairs[i][k].sel, pairs[i][k].real) != at[k];
	}
	memset(program_selector, 0, PROGRAM_SELECTORS * sizeof *program_selector);
	printf("two segments in one row of the table: %s, %u of 6 not found again\n", wrong ? "wrong" : "ok", wrong);
	return wrong != 0;
}

static int without_room(bool busy) {
	static DosProgram other[PROGRAM_SLOTS];
	const char *const name = busy ? "room when the others ran more" : "room when one of the others ran less";
	release_all();
	for (int i = 0; i < PROGRAM_SLOTS; i++) {
		other[i] = (DosProgram){.path = "other", .lately = i == HELD && !busy ? 1 : 1u << 31};
		program_slot[i].owner = &other[i];
	}
	const u32 before = run_long(busy ? PROGRAM_WAIT + LONG : LONG, -1);
	u32 left = 0;
	for (int i = 0; i < PROGRAM_SLOTS; i++) left += program_slot[i].owner == &other[i];
	const u32 after = run_program(SLICE, -1).interpreted;
	const bool good = busy ? left == PROGRAM_SLOTS && after == SLICE : left == PROGRAM_SLOTS - 1 && program_slot[HELD].owner != &other[HELD] && after <= the->away;
	printf("%s: %s, %u of %d others stay, %u interpreted before, %u after\n", name, good ? "ok" : "wrong", left, PROGRAM_SLOTS, before, after);
	release_all();
	return !good;
}

static int beside_copies(void) {
	enum { RESIDENTS = 13, COPIES = 4 };
	static DosProgram other[RESIDENTS];
	release_all();
	for (int i = 0; i < RESIDENTS + COPIES && i < PROGRAM_SLOTS; i++) {
		other[i % RESIDENTS] = (DosProgram){.path = "other"};
		program_slot[i].owner = &other[i % RESIDENTS];
		if (i >= RESIDENTS) program_slot[i].first_slot = &program_slot[i - RESIDENTS];
	}
	run_long(PROGRAM_WAIT + LONG, -1);
	const u32 after = run_program(SLICE, -1).interpreted;
	u32 left = 0;
	for (int i = 0; i < RESIDENTS; i++) left += program_slot[i].owner == &other[i] && !program_slot[i].first_slot;
	const bool good = left == RESIDENTS && after <= the->away;
	printf("a program beside %d others and %d copies of them: %s, %u stay, %u interpreted\n", RESIDENTS, COPIES, good ? "ok" : "wrong", left, after);
	release_all();
	return !good;
}

static int asked_without_room(void) {
	enum { STRANGERS = 20, TURNS = 32 };
	static DosProgram other[PROGRAM_SLOTS];
	DosProgram *mine = programs, *stranger = calloc(1, sizeof(DosProgram) + STRANGERS * sizeof(ProgramSign));
	release_all();
	for (int i = 0; i < PROGRAM_SLOTS; i++) {
		other[i] = (DosProgram){.path = "other", .lately = 1u << 31};
		program_slot[i].owner = &other[i];
	}
	stranger->kind = mine->kind;
	stranger->base = mine->base;
	stranger->size = mine->size;
	stranger->nsign = STRANGERS;
	for (int i = 0; i < STRANGERS; i++) stranger->sign[i] = mine->sign[0], stranger->sign[i].crc += 1 + i;
	stranger->next = mine;
	programs = stranger;
	program_ask_again();
	start();
	u32 owned = 0;
	const u32 before = bart_checks;
	for (int i = 0; i < TURNS; i++) {
		owned += program_owns(cpu);
		cpu->cycle += PROGRAM_WAIT + 1;
	}
	const u32 checks = bart_checks - before, most = STRANGERS + mine->nsign + 2 * TURNS;
	programs = mine;
	free(stranger);
	release_all();
	program_ask_again();
	const bool good = !owned && checks <= most;
	printf("a program without room asked %d times: %s, %u checks, at most %u\n", TURNS, good ? "ok" : "wrong", checks, most);
	return !good;
}

static DosProgram* twin_of(const DosProgram* c) {
	const size_t size = sizeof *c + c->nsign * sizeof *c->sign;
	DosProgram* const twin = memcpy(malloc(size), c, size);
	static DosProgram other[PROGRAM_SLOTS];
	twin->ran = twin->lately = 0;
	twin->met = NULL;
	release_all();
	for (int i = 0; i < PROGRAM_SLOTS; i++) {
		other[i] = (DosProgram){.path = "other", .lately = 1u << 31};
		if (i != HELD) program_slot[i].owner = &other[i];
	}
	return twin;
}

static int takes_turns(const Result* want) {
	enum { SOON = PROGRAM_WAIT + 2 * PROGRAM_AGAIN, TICKS = 3 };
	DosProgram* c = programs;
	while (!strstr(c->path, "glue")) c = c->next;
	DosProgram* const twin = twin_of(c);
	u32 differ = 0, loads = 0, soon[2] = {0};
	bool good = true;
	twin->ran = 2 * HELD * SLICE;
	program_open(cpu, twin);
	c->ran = c->lately = 0;
	for (int turn = 0; turn < 2; turn++) {
		for (int i = 0; i < HELD; i++) run_program(SLICE, -1);
		good &= twin->slot && !c->slot;
		for (const u32 from = (u32)cpu->cycle; (u32)cpu->cycle - from < TICKS * PROGRAM_LATELY;) {
			const Result r = run_program(SLICE, -1);
			differ += !same(&r, want);
			loads += !twin->slot || c->slot;
			twin->ran = c->ran;
			twin->lately = c->lately;
		}
		twin->ran = twin->lately = 0;
		for (const u32 from = (u32)cpu->cycle; !c->slot && soon[turn] < PROGRAM_LATELY; soon[turn] = (u32)cpu->cycle - from) {
			const Result r = run_program(SLICE, -1);
			differ += !same(&r, want);
		}
		good &= c->slot && !twin->slot && soon[turn] <= SOON && run_program(SLICE, -1).interpreted <= the->away;
		for (int i = 0; i < SLICE; i++) {
			const Result r = run_program(SLICE, -1);
			differ += !same(&r, want);
			twin->ran = c->ran;
			twin->lately = c->lately;
			program_open(cpu, twin);
			loads += !c->slot || twin->slot;
		}
		if (turn) break;
		twin->ran = 2 * program_worth(c) + 1;
		program_open(cpu, twin);
		c->ran = c->lately = 0;
	}
	release_all();
	free(twin);
	good &= !differ && !loads;
	printf("two programs take turns: %s, %u differ, %u swaps with equal work, the one that works comes in after %u and %u instructions, at most %d\n", good ? "ok" : "wrong", differ, loads, soon[0], soon[1], SOON);
	return !good;
}

static int claims_what_it_runs(const Result* want) {
	enum { BLIND = 1 << 20, TICKS = 3 };
	DosProgram* c = programs;
	while (!strstr(c->path, "glue")) c = c->next;
	DosProgram* const twin = twin_of(c);
	c->ran = c->lately = c->native = c->missed = 0;
	u32 differ = 0, lost = 0, asks = 0;
	for (; !c->slot && asks < SLICE; asks++) run_program(SLICE, -1);
	const bool came = c->slot;
	if (came) {
		ProgramSlot* const s = c->slot;
		u8* const crc = (u8*)s->file.crc;
		for (u32 i = 0; i < 4 * s->file.head.nfunction; i++) crc[i] ^= 0xff;
		memset(s->accepted, 0, s->file.head.nfunction);
		program_proofs_forget(s, 0, s->file.head.nfunction, true);
		program_rows_drop();
		program_places++;
	}
	for (const u32 from = (u32)cpu->cycle; (u32)cpu->cycle - from < BLIND;) {
		const Result r = run_program(SLICE, -1);
		differ += !same(&r, want);
	}
	const bool held = c->slot, blind = c->missed > 8 * c->native;
	twin->ran = 2 * program_worth(c) + twin->price + 1;
	program_open(cpu, twin);
	for (asks = 0; !twin->slot && asks < SLICE; asks++) run_program(SLICE, -1);
	c->ran = c->lately = 0;
	for (const u32 from = (u32)cpu->cycle; (u32)cpu->cycle - from < TICKS * PROGRAM_LATELY;) {
		const Result r = run_program(SLICE, -1);
		differ += !same(&r, want);
		lost += !twin->slot;
		twin->ran += r.interpreted / 2;
	}
	twin->ran = twin->lately = 0;
	for (asks = 0; !c->slot && asks < SLICE; asks++) run_program(SLICE, -1);
	const bool back = c->slot;
	twin->ran = program_worth(c) + program_worth(c) / 4 + twin->price;
	program_open(cpu, twin);
	const bool unpaid = twin->price && !program_loading;
	twin->ran = 2 * program_worth(c) + twin->price + 1;
	program_open(cpu, twin);
	for (asks = 0; !twin->slot && asks < SLICE; asks++) run_program(SLICE, -1);
	c->ran = c->lately = c->native = 0;
	c->missed = SLICE;
	const u32 from = (u32)cpu->cycle;
	do run_program(SLICE, -1), twin->ran = SLICE, twin->lately = 0;
	while (!c->slot && (u32)cpu->cycle - from < PROGRAM_LATELY);
	const bool brief = c->slot;
	c->ran = c->lately = c->native = c->missed = 0;
	release_all();
	free(twin);
	const bool good = came && held && blind && !differ && !lost && back && unpaid && brief;
	printf("a program that cannot run its code beside a busy one: %s, %u differ, the busy one was missing %u times, the other one %s when it stops, one that was loaded only briefly %s, one that did not run its price %s\n", good ? "ok" : "wrong", differ, lost, back ? "comes back" : "stays out", brief ? "comes in" : "stays out", unpaid ? "stays out" : "comes in");
	return !good;
}

static int more_than_fits(void) {
	DosProgram *const all = programs, *small = all, *large = all->next;
	if (strstr(small->path, "glue")) small = all->next, large = all;
	DosProgram *const last = small->next;
	const u32 room = small->room;
	release_all();
	large->next = NULL;
	programs = large;
	run_long(LONG, 100);
	const u32 alone = run_long(LONG, 100);
	release_all();
	small->room = program_limit() - ARENA_FROM - small->code;
	small->next = NULL;
	programs = small;
	program_ask_again();
	run_long(LONG, 100);
	const bool held = small->slot;
	large->next = small;
	programs = large;
	program_ask_again();
	run_long(PROGRAM_WAIT + LONG, 100);
	const u32 both = run_long(LONG, 100);
	const bool good = held && !small->slot && large->slot && both <= alone + alone / 8;
	printf("a program is added that does not fit beside the first: %s, %u interpreted with one, %u with both, the first was %s\n", good ? "ok" : "wrong", alone, both, held ? "loaded" : "not loaded");
	small->room = room;
	programs = all;
	small->next = last;
	large->next = all == large ? small : NULL;
	release_all();
	return !good;
}

static int gaps_of_two(void) {
	ProgramGap before[PROGRAM_GAPS];
	int wrong = 0;
	for (int round = 0; round < 3; round++) {
		for (int k = 0; k < 2 * PROGRAM_STORES; k++) wrong += program_patches(cpu, program_slot[k & 1].origin + program_slot[k & 1].file.high, 1);
		if (round) wrong += memcmp(before, program_gap, sizeof before) != 0;
		memcpy(before, program_gap, sizeof before);
	}
	printf("stores beside the code of two programs in turn: %s\n", wrong ? "wrong, asked again" : "ok, asked once");
	return !!wrong;
}

static int while_loading(const Result* want) {
	for (ProgramSlot* s = program_slot; s < program_slot + PROGRAM_SLOTS; s++) program_release(s);
	program_read_cycles = 24;
	u32 bytes = 0, ran = 0, differ = 0, stopped = 0;
	for (int i = 0; i < SLICE && !stopped; i++) {
		const Result r = run_program(SLICE, -1);
		differ += !same(&r, want);
		stopped = r.interpreted < r.instructions;
		if (!stopped) ran += r.instructions;
		if (program_loading) bytes = program_loading->file.rooms;
		if (i == HELD) for (ProgramSlot* s = program_slot; s < program_slot + PROGRAM_SLOTS; s++) program_release(s);
	}
	program_read_cycles = 0;
	const Result after = run_program(SLICE, -1);
	const bool good = !differ && stopped && bytes && ran >= bytes && after.interpreted <= the->away;
	printf("a program is read from the card: %s, %d differ, %u instructions run meanwhile, %u interpreted after\n", good ? "ok" : "wrong", differ, ran, after.interpreted);
	return !good;
}

static void unread(void) {
	for (u32 page = 0xc0; page < 1024; page++) memory[PAGES + page * 4] &= ~0x20;
	tlb_clear(cpu);
}

static int pages_read_later(void) {
	u32 bank, function, ready = 0;
	unread();
	const u32 first = run_program(SLICE, -1).interpreted, second = run_program(SLICE, -1).interpreted;
	unread();
	start();
	cpu->next_ip = SPLIT;
	ftlb_check(cpu);
	if (!program_owns(cpu) || !bartfile_dos_entry(&program->file, program_key(the->segment, SPLIT), &bank, &function)) fail("no function at %x", SPLIT);
	const u32 before = bart_checks;
	for (int i = 0; i < ASKED; i++) ready += program_ready(cpu, function, SPLIT);
	const u32 reads = bart_checks - before;
	const bool good = first && !second && !ready && reads <= ASKED / 8;
	printf("pages read later: %s, %u then %u interpreted, %u reads for %d entries while a page is unread\n", good ? "ok" : "wrong", first, second, reads, ASKED);
	return !good;
}

static bool asked(u32 segment) {
	set_seg(cpu, SEG_CS, segment);
	cpu->next_ip = the->ip;
	cpu->cycle += PAUSE * REAL_VECTOR;
	return program_owns(cpu);
}

static int asked_once(void) {
	u32 signs = 0, owned = 0;
	for (const DosProgram* c = programs; c; c = c->next) signs += c->nsign;
	start();
	for (u32 i = 0; i < PLACES; i++) memcpy(memory + ((BUILT_PLACE + i * APART) << 4) + the->ip, memory + (BUILT_PLACE << 4), LONGEST / 10);
	const u32 before = bart_checks;
	for (int round = 0; round < SLICE / 10; round++)
		for (u32 i = 0; i < PLACES; i++) owned += asked(BUILT_PLACE + i * APART);
	const u32 checks = bart_checks - before;
	const u32 last = BUILT_PLACE + (PLACES - 1) * APART;
	memcpy(memory + (last << 4) + the->ip, the->code, the->size);
	const bool found = asked(last), good = !owned && checks <= PLACES * signs && found;
	memset(memory + (last << 4) + the->ip, 0, the->size);
	printf("built code in %d paragraphs entered %d times each: %s, %u checks for %u signatures, a program loaded there is %s\n", PLACES, SLICE / 10, good ? "ok" : "wrong", checks, signs, found ? "found" : "not found");
	return !good;
}

static int apart_rows(void) {
	u32 key, held = 0;
	start();
	ftlb_check(cpu);
	if (!program_owns(cpu)) fail("%s is not recognised", the->name);
	program_table();
	for (u32 i = 0; i < PLACES; i++) program_know(BUILT_PLACE + i * APART, the->ip, 2 * i);
	for (u32 i = 0; i < PLACES; i++) {
		const u32* const known = program_known(BUILT_PLACE + i * APART, the->ip, &key);
		held += known[0] == key && known[1] == BARTFILE_ADDRESS + program->file.at + 2 * i;
	}
	program_rows_drop();
	printf("built code in %d paragraphs at one offset: %s, %u remembered\n", PLACES, held >= PLACES / 2 ? "ok" : "wrong", held);
	return held < PLACES / 2;
}

static int shared_rows(void) {
	enum { SHARERS = 3 * PROGRAM_APARTS, KEYS = 512, ROUNDS = 1 << 18 };
	static ProgramPlace place[SHARERS];
	static ProgramSlot slot[SHARERS];
	ProgramSlot *const was = program;
	u32 key, wrong = 0, lost = 0, hits = 0, random = 1;
	for (u32 i = 0; i < SHARERS; i++) slot[i] = (ProgramSlot){.place = &place[i], .segment = 1, .file = {.at = 0x100 * i}};
	for (u32 i = 0; i < ROUNDS; i++) {
		random = random * 1103515245 + 12345;
		const u32 n = (random >> 16) % KEYS, ip = the->ip + n;
		program = &slot[(i >> 12) + (random >> 24) % 8];
		program_table();
		const u32 to = BARTFILE_ADDRESS + program->file.at + 2 * n, *const known = program_known(the->segment, ip, &key);
		hits += known[0] == key;
		wrong += known[0] == key && known[1] != to;
		program_know(the->segment, ip, 2 * n);
		const u32 *const now = program_known(the->segment, ip, &key);
		lost += now[0] != key || now[1] != to;
	}
	program_rows_drop();
	program = was;
	const bool good = !wrong && !lost && hits;
	printf("%d addresses entered in %d programs that share the table: %s, %u hits, %u wrong, %u lost\n", KEYS, (ROUNDS >> 12) + 7, good ? "ok" : "wrong", hits, wrong, lost);
	return !good;
}

static u32 operand(void) { return the->base + (the->flat ? 0xab : 0x8d); }

static bool kept(u32 a) { return program_word[BARTFILE_PATCHED / 4 + (a & (BARTFILE_PATCHES - 1))] == a; }

static bool keep(u32 a) {
	start();
	ftlb_check(cpu);
	if (!program_owns(cpu)) fail("%s is not recognised", the->name);
	program_patched_words(cpu, program_word + BARTFILE_PATCHED / 4);
	for (int i = 0; i < PROGRAM_STORES; i++) program_learn(cpu, a, 1);
	return kept(a);
}

static int patched_operand(const Result* want) {
	Result r = run_program(SLICE, -1);
	const u32 changed = bart_changed, checks = bart_checks;
	const bool before = kept(operand());
	r = run_program(SLICE, -1);
	const bool good = before && kept(operand()) && same(&r, want) && r.interpreted <= the->away && bart_changed == changed && bart_checks == checks;
	printf("patched operand: %s, address %s, %u interpreted, %u functions read again\n", good ? "ok" : "wrong", before ? "kept" : "not kept", r.interpreted, bart_checks - checks);
	return !good;
}

static int addresses_are_shared(void) {
	const u32 a = the->base + 0x8000;
	const bool before = keep(a);
	const ProgramSlot* const from = program;
	ProgramSlot* other = NULL;
	for (ProgramSlot* s = program_slot; s < program_slot + PROGRAM_SLOTS; s++) if (s != from && s->patched && s->file.dos.kind == BARTFILE_PARAGRAPH) other = s;
	if (the->flat || !other) return 0;
	program = other;
	program_patched_words(cpu, program_word + BARTFILE_PATCHED / 4);
	const bool stays = kept(a);
	program_unpatch(a & ~4095u, (a | 4095) + 1);
	const bool dropped = !kept(a), good = before && stays && dropped;
	printf("addresses of two programs: %s, kept %d, stays %d, dropped with its page %d\n", good ? "ok" : "wrong", before, stays, dropped);
	return !good;
}

static bool walk_covers(CPUI386* cpu, ProgramPlace* place, u32 from, u32 to, const u8* bytes) {
	(void)cpu, (void)bytes;
	for (u32 f = place->function; f < place->function + place->functions; f++) if (program_touched(f, 0, ~0u) && program_covers(f, from, to)) return true;
	return false;
}

static int code_is_remembered(void) {
	u32 asked = 0, walks = 0, wrong = 0, covered = 0;
	run_program(SLICE, -1);
	start();
	ftlb_check(cpu);
	if (!program_owns(cpu)) fail("%s is not recognised", the->name);
	for (u32 n = 1; n <= 4; n *= 2)
		for (u32 a = the->base - 64; a < the->base + the->size + 64; a++) {
			walks += !program_gap_of(a, a + n);
			const bool code = program_covered(cpu, a, a + n);
			const u32 end = a + n, edge = (a | 4095) + 1;
			wrong += code != (program_visit(cpu, a, edge < end ? edge : end, walk_covers) || (edge < end && program_visit(cpu, edge, end, walk_covers)));
			covered += code;
			asked++;
		}
	for (u32 page = 0; page < 0x400; page++) {
		u32 homes = 0;
		for (const ProgramSlot* s = program_slot; s < program_slot + PROGRAM_SLOTS; s++)
			for (u32 k = 0; s->place && k < s->file.head.nsegment; k++)
				for (u32 i = 0; i < s->place[k].size / 4096 + 2; i++) homes += s->frame[s->place[k].frame + i] == page;
		wrong += program_homes_of(page)->n != homes;
	}
	const bool good = !wrong && covered && covered < asked && walks <= asked / 8;
	printf("code at an address: %s, %u addresses, %u in code, %u wrong, %u walks\n", good ? "ok" : "wrong", asked, covered, wrong, walks);
	return !good;
}

static int address_becomes_code(const Result* want, const Result* patched) {
	const struct Case *const here = the;
	struct Case there = *here;
	there.base += 0x800;
	if (here->flat) there.ip += 0x800, there.finish += 0x800;
	else there.segment += 0x80;
	const u32 loaded = there.base + 0x61, own = here->base + here->changed + 0x10;
	const bool before = keep(loaded);
	the = &there;
	bool placed = false;
	for (int i = 0; i < 64 && !placed; i++) placed = run_program(SLICE, -1).finished && program->lo == there.base;
	const bool dropped = !kept(loaded);
	const bool refused = !keep(loaded);
	the = here;
	run_patched(1);
	keep(own);
	program_clear();
	memset(program_gap, 0, sizeof program_gap);
	const bool lost = keep(own);
	Result r = run_program(SLICE, -1);
	const bool read = program_visit(cpu, own, own + 1, walk_covers), accepted = kept(own) != read && (read || here->flat) && same(&r, want);
	r = run_patched(1);
	const bool good = before && placed && dropped && refused && lost && accepted && same(&r, patched);
	printf("address becomes code: %s, kept %d, loaded %d, dropped %d, refused %d, kept while no function there is read %d, dropped when accepted %d\n", good ? "ok" : "wrong", before, placed, dropped, refused, lost, accepted);
	run_program(SLICE, -1);
	return !good;
}

static int built_bytes_kept(const Result* want, u32 from) {
	int differ = 0, held = 0;
	for (u32 a = from; a < from + BARTFILE_PATCHES; a++) held += keep(a);
	for (int i = 0; i < 4; i++) {
		const Result r = run_program(SLICE, -1);
		differ += !same(&r, want) || r.interpreted > the->away;
	}
	const bool good = held && !differ;
	printf("addresses in built code: %s, %d kept, %d differ\n", good ? "ok" : "wrong", held, differ);
	return !good;
}

static bool asked_at(u32 segment, u32 ip, u32* checks) {
	const u32 before = bart_checks;
	set_seg(cpu, SEG_CS, segment);
	cpu->next_ip = ip;
	cpu->cycle += PAUSE;
	const bool owned = program_owns(cpu);
	*checks += bart_checks - before;
	return owned;
}

static bool asked_inside(u32* checks) {
	return asked_at(the->flat ? CODE | (the->user ? USER_SELECTOR : 0) : the->segment + 1, the->ip + 1, checks);
}

static u32 asked_outside(void) {
	u32 checks = 0;
	for (u32 i = 0; i < PLACES; i++) {
		const u32 segment = the->flat ? CODE | (the->user ? USER_SELECTOR : 0) : BUILT_PLACE + i * APART, ip = the->flat ? FLAT_PLACE + i : the->ip;
		if (asked_at(segment, ip, &checks)) fail("a program is found at %x:%x", segment, ip);
	}
	return checks;
}

static int asked_where_it_loads(void) {
	u32 first = 0, loaded = 0, gone = 0;
	release_all();
	start();
	const u32 asked = asked_outside();
	asked_inside(&first);
	for (int i = 0; i < HELD; i++) run_program(SLICE, -1);
	const u32 after_load = asked_outside();
	const bool inside = asked_inside(&loaded) || loaded;
	release_all();
	const u32 after_unload = asked_outside();
	asked_inside(&gone);
	const bool good = asked && first && !after_load && inside && !after_unload && gone;
	printf("a program comes and goes: %s, %u checks at %d other places before, %u after it came, %u after it went, its own place is asked again %d %d\n", good ? "ok" : "wrong", asked, PLACES, after_load, after_unload, inside, gone > 0);
	return !good;
}

static int asked_while_it_loads(void) {
	u32 checks = 0;
	release_all();
	program_read_cycles = 24;
	for (int i = 0; i < SLICE && !program_loading; i++) run_program(SLICE, -1);
	for (u32 i = 1; i <= REAL_VECTOR; i++) asked_at(the->segment + i, the->ip, &checks);
	const bool good = program_loading && !checks;
	program_read_cycles = 0;
	printf("a program's paragraphs while it is read from the card: %s, %u checks\n", good ? "ok" : "wrong", checks);
	return !good;
}

static void write_flat(void) {
	u8 records[LONGEST];
	u32 bytes = 0;
	for (const u16* s = the->site; *s; s++, bytes += 7) memcpy(records + bytes, (const u8[]){7, 0, *s & 255, *s >> 8, 1, the->code[*s], the->code[*s + 1]}, 7);
	enum { LARGEST = 16 };
	const u32 pages = (the->size + 4095) / 4096;
	if (pages > LARGEST) fail("%s: too many pages", the->name);
	struct {
		LeHeader header;
		LeObject object;
		u8 page_map[LARGEST][4];
		u32 fixup_page[LARGEST + 1];
	} start = {
		.header =
			{
				.signature = {'L', 'E'},
				.cpu = 3,
				.pages = pages,
				.start_and_stack = {1, 0, 1, the->size},
				.page_size = 4096,
				.last_page_size = the->size - (pages - 1) * 4096,
				.object_table_at = offsetof(typeof(start), object),
				.objects = 1,
				.page_map_at = offsetof(typeof(start), page_map),
				.fixup_pages_at = offsetof(typeof(start), fixup_page),
				.fixup_records_at = sizeof start,
				.pages_at = sizeof start + bytes,
			},
		.object = {.size = the->size, .flags = LE_READABLE | LE_EXECUTABLE | LE_32BIT, .first_page = 1, .pages = pages},
	};
	for (u32 page = 0; page < pages; page++) start.page_map[page][2] = (u8)(page + 1), start.fixup_page[page + 1] = bytes;
	add_bytes(the->file, &start, sizeof start);
	add_bytes(the->file, records, bytes);
	add_bytes(the->file, the->code, the->size);
}

static void write_windows(void) {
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
		.segment = {.sector = sizeof start >> 4, .size = WINDOWS_SIZE, .memory = WINDOWS_SIZE},
		.entry_table = {2, 1, 1, 0, 0, 1, WINDOWS_ISR, 0, 0},
	};
	add_bytes(the->file, &start, sizeof start);
	add_bytes(the->file, the->code, the->size);
}

static void write_shortened(u32 size) {
	const struct {
		NeStub stub;
		NeHeader header;
		NeSegment segment[2];
		u8 entry_table[16], first[16];
	} file = {
		.stub = {.signature = {'M', 'Z'}, .ne_header_at = sizeof(NeStub)},
		.header =
			{
				.signature = {'N', 'E'},
				.entry_table_at = sizeof(NeHeader) + 2 * sizeof(NeSegment),
				.entry_table_size = 14,
				.segments = 2,
				.segment_table_at = sizeof(NeHeader),
				.sector_shift = 4,
			},
		.segment = {{.sector = 10, .size = 16, .memory = 16}, {.sector = sizeof file >> 4, .size = (u16)size, .memory = (u16)size}},
		.entry_table = {1, 1, 1, 0, 0, 2, 2, 1, 0, 0, 1, WINDOWS_ISR, 0, 0},
		.first = {0xb8, 0x34, 0x12, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0xc3},
	};
	_Static_assert(offsetof(__typeof__(file), first) == 10 << 4 && sizeof file % 16 == 0, "whole paragraphs");
	add_bytes(the->file, &file, sizeof file);
	add_bytes(the->file, the->code, size);
}

static void write_moved(void) {
	const u16 header[24] = {0x5a4d, 48 + the->size, 1, 2, 3, 0, 0xffff, 0, the->stack, 0, 0, 0, 28, 0, the->site[0], 0, the->site[1], 0};
	add_bytes(the->file, header, sizeof header);
	add_bytes(the->file, the->code, the->size);
}

static int arrives_by_jump(const Result* want) {
	const u32 from = 0x58000;
	run_program(SLICE, -1);
	start();
	memory[from] = 0xe9;
	AOT_M32(memory + from + 1) = the->ip - from - 5;
	cpu->next_ip = from;
	const u64 before = insns_interp;
	const u32 calls = bart_calls;
	cpui386_step(cpu, SLICE);
	const u32 interpreted = (u32)(insns_interp - before);
	const bool good = bart_calls != calls && cpu->next_ip == the->finish && !memcmp(memory + the->base, want->program, the->size) && interpreted <= the->away + 1;
	printf("%s, reached by a near jump: %s, %u interpreted\n", the->name, good ? "ok" : "wrong", interpreted);
	return !good;
}

static int other_base(void) {
	static u8 data[1 << 20];
	BartfileHeader h;
	BartfileDos dos;
	FILE* f = fopen("glue.bart", "r+b");
	const size_t size = f ? fread(data, 1, sizeof data, f) : 0, at = sizeof h + sizeof dos, added = size + sizeof(BartfileRow);
	if (size < at || added > sizeof data) fail("cannot read glue.bart");
	memmove(data + at + sizeof(BartfileRow), data + at, size - at);
	memset(data + at, 0, sizeof(BartfileRow));
	memcpy(&h, data, sizeof h);
	memcpy(&dos, data + sizeof h, sizeof dos);
	h.nsegment++;
	h.size = (u32)added;
	dos.base = 0;
	memcpy(data + sizeof h, &dos, sizeof dos);
	memcpy(data, &h, sizeof h);
	h.crc = cle_crc32(0, data + BARTFILE_CRC_START, added - BARTFILE_CRC_START);
	memcpy(data, &h, sizeof h);
	rewind(f);
	if (fwrite(data, 1, added, f) != added || fclose(f)) fail("cannot write glue.bart");
	program_scan();
	printf("a Bartfile whose segments start at 0: %s\n", programs ? "wrong, taken" : "ok, refused");
	return programs != NULL;
}

static int check(char** argv) {
	char cle[32];
	enter_work();
	snprintf(cle, sizeof cle, "%s.cle", the->file);
	const bool moved = the->site && !the->flat, whole = !the->site || the->code == flat_bytes;
	if (the->flat) write_flat();
	else if (moved) write_moved();
	else if (the->windows) write_windows();
	else add_bytes(the->file, the->code, the->size);
	run(0, the->flat ? (char*[]){argv[1], "--format", "le", (char*)the->file, NULL} : (char*[]){argv[1], (char*)the->file, NULL});
	run(0, the->serve || moved ? (char*[]){argv[2], "--resident", cle, "-o", "p.ir", NULL} : (char*[]){argv[2], cle, "-o", "p.ir", NULL});
	limit_lateness("p.ir");
	new_cpu();
	if (the->flat || the->paged || the->windows) protect();
	const int length = run_program(1, -1).instructions;
	const int at = the->paged ? -1 : 100;
	const Result plain = run_program(SLICE, -1), interrupted = run_program(SLICE, at);
	for (int n = 1; !the->paged && n <= length + (int)late_limit; n++) {
		const Result r = run_program(length, n);
		if (r.raised < sizeof due / sizeof *due) due[r.raised] = r.delivered, due_ip[r.raised] = r.saved_ip;
	}
	change = 1;
	const Result interrupted_patch = run_program(SLICE, at);
	change = 0;
	static Result want[PATCHES + 1];
	for (int i = 0; i <= PATCHES; i++) want[i] = run_patched(i);
	if (programs || !same(&plain, &plain)) fail("the interpreter does not finish");
	build_module((char*[]){argv[3], "--backend=direct", cle, "p.ir", "-o", "glue.bart", NULL});
	if (the->serve) {
		add_bytes("serve.com", serve_bytes, SERVE_SIZE);
		run(0, (char*[]){argv[1], "serve.com", NULL});
		run(0, (char*[]){argv[2], "serve.com.cle", "-o", "p.ir", NULL});
		build_module((char*[]){argv[3], "--backend=direct", "serve.com.cle", "p.ir", "-o", "serve.bart", NULL});
		limit_lateness("p.ir");
	}
	find_programs();
	for (int i = 0; i < 64 && !(the->flat || the->windows ? bart_calls > 0 : program_active != NULL); i++) run_program(SLICE, -1);
	if (!(the->flat || the->windows ? bart_calls > 0 : program_active != NULL)) fail("glue.bart is not recognised");
	const Result native = run_program(SLICE, -1);
	printf("%s: %d instructions, interpreter %u interpreted, translated %u interpreted, %u entries\n", the->name, length, plain.interpreted, native.interpreted, native.entries);
	if (native.entries > the->entries) printf("wrong, at most %u entries expected\n", the->entries);
	int bad = (native.entries > the->entries) + restore(want, 1) + restore(want, PATCHES) + compare("steps run out", &plain, false, LONGEST, the->windows ? (u32)length : the->away);
	if (the->code == ports_bytes || the->windows || !whole) {
		bad += compare("interrupt", &interrupted, true, length, the->held + the->away) + asked_result(&interrupted);
		return bad + (the->windows && other_base()) != 0;
	}
	if (!the->paged) bad += asked_result(&interrupted);
	bad += rewritten_after_a_drop(want) + idle_until_stored_into(want) + idle_while_stored_beside(want);
	bad += while_loading(&plain);
	if (the->paged) return bad + pages_read_later() + without_room(true) + without_room(false) + beside_copies() + takes_turns(&plain) + claims_what_it_runs(&plain) != 0;
	bad += compare("interrupt", &interrupted, true, length, the->held + the->away);
	if (the->base < 0xa0000 && (the->flat || the->code == code_bytes)) bad += patched_operand(&plain) + address_becomes_code(&plain, &want[1]) + addresses_are_shared() + code_is_remembered();
	if (the->base < 0xa0000 && !the->flat && the->code != code_bytes) bad += built_bytes_kept(&plain, the->serve ? 0x30000 : 0x20000);
	change = 1;
	bad += compare("interrupt in a patched program", &interrupted_patch, true, length, the->serve ? (u32)length : the->size);
	change = 0;
	if (the->code == code_bytes) bad += proven_once(SPLIT, 0x63, 0x85, 0x8d);
	if (the->flat) bad += proven_once(the->base + ISR, 0xab, ISR + 1, POINTER + 7);
	if (the->serve) bad += asked_once() + apart_rows() + shared_rows() + more_than_fits();
	if (the->flat && whole) bad += arrives_by_jump(&plain);
	bad += asked_where_it_loads();
	if (!the->flat) bad += asked_while_it_loads();
	if (the->serve) bad += gaps_of_two();
	if (the->code == code_bytes) bad += asked_without_room();
	bad += without_room(true) + without_room(false) + beside_copies() + takes_turns(&plain) + claims_what_it_runs(&plain);
	return bad + (the->flat && other_base()) != 0;
}

static bool runs_translated(u32 ip) {
	u32 bank, function;
	set_seg(cpu, SEG_CS, WINDOWS_CODE);
	cpu->next_ip = ip;
	return program_owns(cpu) && program_entry(WINDOWS_CODE, ip, &bank, &function) && program_ready(cpu, function, ip);
}

static int resized(char** argv) {
	static const struct {
		const char* name;
		u32 file, memory;
		bool whole;
	} sizes[] = {{"as in the file", WINDOWS_SIZE, WINDOWS_SIZE, true}, {"rounded up", WINDOWS_SIZE, WINDOWS_ROUNDED, true}, {"cut", WINDOWS_HELD, WINDOWS_CUT, false}};
	int bad = 0;
	the = &shortened;
	for (u32 i = 0; i < sizeof sizes / sizeof *sizes; i++) {
		enter_work();
		write_shortened(sizes[i].file);
		run(0, (char*[]){argv[1], (char*)the->file, "-o", "p.cle", NULL});
		run(0, (char*[]){argv[2], "p.cle", "-o", "p.ir", NULL});
		new_cpu();
		protect();
		size_windows(sizes[i].memory);
		const Result plain = run_program(SLICE, -1);
		build_module((char*[]){argv[3], "--backend=direct", "p.cle", "p.ir", "-o", "glue.bart", NULL});
		find_programs();
		for (int n = 0; n < LEAVE_WARM; n++) run_program(SLICE, -1);
		const Result now = run_program(SLICE, -1);
		const bool near = runs_translated(0), far = runs_translated(WINDOWS_ISR);
		const bool good = same(&now, &plain) && now.interpreted <= the->held && near && far == sizes[i].whole;
		printf("a code segment that is %s: %s, %u of %u interpreted, its start runs %s, its end %s\n", sizes[i].name, good ? "ok" : "wrong", now.interpreted, plain.interpreted, near ? "translated" : "interpreted", far ? "translated" : "interpreted");
		bad += !good;
	}
	enter_work();
	write_shortened(WINDOWS_HELD);
	run(0, (char*[]){argv[1], (char*)the->file, "-o", "p.cle", NULL});
	run(0, (char*[]){argv[2], "p.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "p.cle", "p.ir", "-o", "glue.bart", NULL});
	new_cpu();
	protect();
	size_windows(WINDOWS_HELD);
	find_programs();
	for (int n = 0; n < LEAVE_WARM; n++) run_program(SLICE, -1);
	const bool whole = runs_translated(WINDOWS_ISR);
	size_windows(WINDOWS_CUT);
	const bool start_runs = runs_translated(0), end_runs = runs_translated(WINDOWS_ISR);
	const bool good = whole && start_runs && !end_runs;
	printf("a code segment that is cut while it runs: %s, its end ran %s before and runs %s after\n", good ? "ok" : "wrong", whole ? "translated" : "interpreted", end_runs ? "translated" : "interpreted");
	return bad + !good;
}

static int store_at_the_edge(char** argv) {
	the = &edge;
	enter_work();
	add_bytes(the->file, the->code, the->size);
	run(0, (char*[]){argv[1], (char*)the->file, NULL});
	run(0, (char*[]){argv[2], "edge.com.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "edge.com.cle", "p.ir", "-o", "edge.bart", NULL});
	CPU_CB* cb;
	cpu = cpui386_new(3, (char*)memory, RAM, &cb);
	cpui386_reset(cpu);
	const Result plain = run_program(SLICE, -1);
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
	u32 differ = 0, native = 0, inside = 0;
	for (int i = 0; i < 64; i++) {
		const Result r = run_program(SLICE, -1);
		differ += !same(&r, &plain);
		native += r.interpreted < r.instructions;
		inside += r.entries && program_word[BARTFILE_STORE_TO / 4] == the->base - 3;
	}
	const bool good = !differ && native && inside;
	printf("%s: %s, %u of 64 runs differ, %u ran translated code, %u with the code at the end of the free RAM\n", the->name, good ? "ok" : "wrong", differ, native, inside);
	return !good;
}

static u32 cross_wrong(const char* what, u32 segment, u8 add, u8 rewrites, int slice, u32 most) {
	const u32 at = segment * 16 + 0x100;
	u8 now[sizeof across_bytes];
	u16 ax = 0, bx = 0;
	start();
	memcpy(now, across_bytes, sizeof now);
	now[CROSS_ADDS] = add;
	if (memcmp(memory + at, now, sizeof now)) {
		memcpy(memory + at, now, sizeof now);
		bart_note_write(at, sizeof now);
	}
	AOT_M32(memory + the->base + CROSS_POINTER) = segment << 16 | 0x100;
	cpu->gprx[2].r32 = rewrites;
	for (int cx = CROSS_ROUNDS; cx; cx--)
		for (int k = 0; k < 2; k++) {
			bx += add;
			bx = (u16)(bx << 3 | bx >> 13);
			ax += bx;
			if (k) bx ^= ax;
			else ax += cx, add += rewrites != 0;
		}
	const u32 calls = bart_calls;
	const u64 before = insns_interp;
	for (int i = 0; i < 1 << 16 && cpu->next_ip != the->finish; i++) cpui386_step(cpu, slice);
	const u32 entries = bart_calls - calls, interpreted = (u32)(insns_interp - before);
	const bool good = cpu->next_ip == the->finish && cpu->gprx[0].r16 == ax && cpu->gprx[3].r16 == bx && entries <= most && (most == ~0u || !interpreted);
	if (!good) printf("%s, %s, slice %d: wrong, ax %x bx %x, expected %x %x, %u entries, %u interpreted\n", the->name, what, slice, cpu->gprx[0].r16, cpu->gprx[3].r16, ax, bx, entries, interpreted);
	return !good;
}

static u8 cross_read(void* o, int port) { return memory[the->base - 0x100 + CROSS_VALUE]; }

static int cross_read_string(void* o, int port, u8* to, int size, int count) {
	memset(to, cross_read(o, port), size * count);
	return count;
}

static int check_cross(char** argv) {
	static const char* const store[] = {"one instruction", "REP MOVS", "REP STOS", "REP INS", "PUSH", "a store over a page end", "REP MOVS down"};
	enum { SECOND = 0x2000, THIRD = 0x3000, SHARED = 0x627b, WARM = 64 };
	the = &cross;
	enter_work();
	add_bytes("cross.com", cross_bytes, sizeof cross_bytes);
	add_bytes("across.com", across_bytes, sizeof across_bytes);
	for (int i = 0; i < 2; i++) {
		char* const name = i ? "across" : "cross";
		char com[32], cle[32], bart[32];
		snprintf(com, sizeof com, "%s.com", name);
		snprintf(cle, sizeof cle, "%s.com.cle", name);
		snprintf(bart, sizeof bart, "%s.bart", name);
		run(0, (char*[]){argv[1], com, NULL});
		run(0, (char*[]){argv[2], i ? "--resident" : cle, i ? cle : "-o", i ? "-o" : "p.ir", i ? "p.ir" : NULL, NULL});
		build_module((char*[]){argv[3], "--backend=direct", cle, "p.ir", "-o", bart, NULL});
	}
	CPU_CB* cb;
	cpu = cpui386_new(3, (char*)memory, RAM, &cb);
	cb->io_read8 = cross_read;
	cb->io_read_string = cross_read_string;
	cpui386_reset(cpu);
	u32 bad = cross_wrong("interpreted", SECOND, 7, false, SLICE, ~0u) + cross_wrong("interpreted with rewrites", SECOND, 7, true, SLICE, ~0u);
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
	for (int i = 0; i < WARM; i++) bad += cross_wrong("first runs", SECOND, 7, false, SLICE, ~0u);
	bad += cross_wrong("linked", SECOND, 7, false, SLICE, CROSS_ENTRIES);
	for (int slice = 1; slice <= LONGEST; slice++) bad += cross_wrong("steps run out", SECOND, 7, false, slice, ~0u);
	bad += cross_wrong("changed from outside", SECOND, 9, false, SLICE, ~0u);
	for (int i = 0; i < WARM; i++) bad += cross_wrong("rewritten by the caller", SECOND, 7, true, SLICE, ~0u);
	for (int i = 0; i < 64 * WARM; i++) bad += cross_wrong("original again", SECOND, 7, false, SLICE, ~0u);
	bad += cross_wrong("linked again", SECOND, 7, false, SLICE, CROSS_ENTRIES);
	for (ProgramSlot* p = program_slot; p < program_slot + PROGRAM_SLOTS; p++) if (p->owner && p->rs != the->segment) program_release(p);
	for (int i = 0; i < WARM; i++) bad += cross_wrong("unloaded", SECOND, 7, false, SLICE, ~0u);
	bad += cross_wrong("linked after it was unloaded", SECOND, 7, false, SLICE, CROSS_ENTRIES);
	for (int i = 0; i < WARM; i++) bad += cross_wrong("moved", THIRD, 7, false, SLICE, ~0u);
	bad += cross_wrong("linked after it moved", THIRD, 7, false, SLICE, CROSS_ENTRIES);
	if (bartfile_known(SHARED << 16 | 0x10c) != bartfile_known(the->segment << 16 | 0x184)) fail("the two returns do not share a row");
	for (int i = 0; i < WARM; i++) bad += cross_wrong("two returns in one row", SHARED, 7, false, SLICE, ~0u);
	bad += cross_wrong("linked with two returns in one row", SHARED, 7, false, SLICE, CROSS_ENTRIES);
	for (int slice = 1; slice <= LONGEST; slice++) bad += cross_wrong("steps run out with two returns in one row", SHARED, 7, false, slice, ~0u);
	for (int i = 0; i < WARM; i++) bad += cross_wrong("rewritten with two returns in one row", SHARED, 7, true, SLICE, ~0u);
	for (int i = 0; i < WARM; i++) bad += cross_wrong("other code at the old place", SECOND, 11, false, SLICE, ~0u);
	for (u32 i = 0; i < 2 * sizeof store / sizeof *store; i++) {
		const u32 kind = 1 + i / 2, segment = kind == 6 ? 0x4ff0 + (i & 1) * 0x1000 : 0x6000 + i * 0x100;
		char name[64];
		for (int k = 0; k < WARM; k++) bad += cross_wrong("moved again", segment, 7, false, SLICE, ~0u);
		bad += cross_wrong("linked at a new place", segment, 7, false, SLICE, CROSS_ENTRIES);
		snprintf(name, sizeof name, "rewritten while linked, %s", store[kind - 1]);
		bad += cross_wrong(name, segment, 7, kind, SLICE, ~0u);
	}
	printf("%s: %s, %u wrong\n", the->name, bad ? "wrong" : "ok", bad);
	return bad != 0;
}

static int window_beside_far_programs(void) {
	enum { PROGRAMS = 6, EACH = 2 * PROGRAM_PROOF_WAYS, LAYOUTS = 2000, WORD = BARTFILE_STORE_TO / 4 };
	static DosProgram owner;
	static ProgramProof proof[PROGRAMS + 1][EACH];
	AotState* const s = (AotState*)program_word;
	u32 wrong = 0, read = 0, seed = 1;
	for (int layout = 0; layout < LAYOUTS; layout++) {
		u32 low = 0, high = 0xa0000, lo = 0x1000;
		memset(proof, 0, sizeof proof);
		const u32 at = 0x8000 + (seed = seed * 1103515245 + 12345) % 0x90000;
		for (int i = 0; i < PROGRAMS; i++) {
			const u32 slot = (i * 5 + layout) % PROGRAMS, bytes = 0x1000 + (seed = seed * 1103515245 + 12345) % 0x18000;
			program_slot[slot] = (ProgramSlot){.owner = &owner, .proof = proof[slot], .origin = lo & ~15u, .lo = lo, .n = bytes - (lo & 15)};
			program_slot[slot].file.head.nfunction = EACH;
			for (int f = 0; f < EACH; f++) {
				const u32 from = (seed = seed * 1103515245 + 12345) % (program_slot[slot].n - 1), size = 1 + (seed = seed * 1103515245 + 12345) % (program_slot[slot].n - from), begin = (lo & 15) + from;
				if (f % 3 == 2) continue;
				proof[slot][f] = (ProgramProof){f, 1 + (begin >> 4), (begin + (size & 255)) >> 4, 0};
				const u32 first = (lo + from) & ~15u, last = ((lo & ~15u) + begin + (size & 255) | 15) + 1;
				if (last > 0xa0000) continue;
				if (first > at) high = first < high ? first : high;
				else if (last > low) low = last;
			}
			lo += bytes + (seed >> 8) % 0x2000;
		}
		s->ram_end = 0xa0000 - 3;
		s->base[SEG_SS] = at;
		s->r[4] = 0;
		program_room_known = false;
		program_store_window(s);
		wrong += s->store_from != low || program_word[WORD] != (high - 3 < s->ram_end ? high - 3 : s->ram_end);
	}
	for (int i = 0; i < PROGRAMS; i++) program_slot[i] = (ProgramSlot){0};
	memset(proof, 0, sizeof proof);
	proof[0][0] = (ProgramProof){0, 1 + (0x20000 >> 4), 0x20010 >> 4, 0};
	proof[0][1] = (ProgramProof){1, 1 + (0x50000 >> 4), 0x50010 >> 4, 0};
	proof[1][0] = (ProgramProof){0, 1 + (0x38000 >> 4), 0x38010 >> 4, 0};
	program_slot[0] = (ProgramSlot){.owner = &owner, .proof = proof[0], .lo = 0x20000, .n = 0x30020};
	program_slot[1] = (ProgramSlot){.owner = &owner, .proof = proof[1], .lo = 0x60000, .n = 0x8000};
	program_slot[2] = (ProgramSlot){.owner = &owner, .proof = proof[1], .lo = 0x10000, .n = 0x8000};
	for (int i = 0; i < 3; i++) program_slot[i].file.head.nfunction = EACH;
	s->base[SEG_SS] = 0x30000;
	program_room_known = false;
	program_store_window(s);
	read = program_word[WORD] != 0x50000 - 3;
	for (int i = 0; i < 3; i++) program_slot[i] = (ProgramSlot){0};
	program_room_known = false;
	printf("stores in place beside %d programs: %s, %u of %d windows wrong, proofs of far programs %s\n", PROGRAMS, wrong || read ? "wrong" : "ok", wrong, LAYOUTS, read ? "read" : "left alone");
	return wrong || read;
}

static int window(void) {
	enum { BELOW = 0x20000, ABOVE = 0x50000, WORD = BARTFILE_STORE_TO / 4 };
	static DosProgram owner;
	static ProgramProof proof[2 * PROGRAM_PROOF_WAYS] = {{0, 1 + (BELOW >> 4), (BELOW >> 4) + 1, 0}, {1, 1 + (ABOVE >> 4), (ABOVE >> 4) + 1, 0}};
	ProgramSlot* const slot = &program_slot[0];
	AotState* const s = (AotState*)program_word;
	int bad = 0;
	*slot = (ProgramSlot){.owner = &owner, .proof = proof, .lo = BELOW, .n = ABOVE + 0x20 - BELOW};
	slot->file.head.nfunction = 2;
	s->ram_end = 0xa0000 - 3;
	s->base[SEG_SS] = 0x30000;
	s->r[4] = 0x100;
	program_room_known = false;
	program_store_window(s);
	for (u32 size = 1; size <= 4; size *= 2)
		for (u32 at = ABOVE - 4; at < ABOVE; at++)
			if (at < program_word[WORD] && at + size > ABOVE) printf("a store of %u bytes at %x goes into code at %x\n", size, at, ABOVE), bad++;
	program_slot[1] = (ProgramSlot){.owner = &owner, .place = &(ProgramPlace){.size = 4096, .placed = true}, .frame = (u32[]){0x28, 0, 0}};
	program_slot[1].file.head.nsegment = 1;
	program_slot[1].file.dos.kind = BARTFILE_FLAT;
	const u32 alone = s->store_from;
	program_room_known = false;
	program_store_window(s);
	if (s->store_from != 0x29000) printf("stores in place from %x beside flat code at 28000\n", s->store_from), bad++;
	program_slot[1] = (ProgramSlot){0};
	s->store_from = alone;
	if (s->store_from != BELOW + 0x20 || program_word[WORD] <= 0x40000) printf("stores in place from %x to %x\n", s->store_from, program_word[WORD]), bad++;
	return bad + window_beside_far_programs();
}

static const u32 two_place[TWO_OBJECTS] = {0x20000, 0x30000, 0x41000, 0x52000};

static const struct {
	u8 from, at, to, offset;
} two_fixup[] = {{0, 0x06, 2, 0}, {0, 0x10, 2, 0}, {0, 0x15, 1, 0}, {0, 0x24, 2, 4}, {0, 0x2f, 2, 8}, {0, 0x35, 2, 12}, {0, 0x44, 1, 0}, {1, 0x02, 3, 4}, {1, 0x0d, 3, 4}, {1, 0x13, 3, 8}, {1, 0x26, 3, 12}, {2, 0x10, 0, 0}};

enum { TWO_FIXUPS = sizeof two_fixup / sizeof *two_fixup };

static void write_two(const char* file, u32 codes) {
	static u8 page[TWO_OBJECTS - 1][4096];
	struct {
		LeHeader header;
		LeObject object[TWO_OBJECTS];
		u8 page_map[TWO_OBJECTS][4];
		u32 fixup_page[TWO_OBJECTS + 1];
		u8 record[TWO_FIXUPS][7], end;
	} start = {
		.header =
			{
				.signature = {'L', 'E'},
				.cpu = 3,
				.pages = TWO_OBJECTS,
				.start_and_stack = {1, 0, 3, TWO_WORDS * 4},
				.page_size = sizeof *page,
				.last_page_size = TWO_WORDS * 4,
				.object_table_at = offsetof(typeof(start), object),
				.objects = TWO_OBJECTS,
				.page_map_at = offsetof(typeof(start), page_map),
				.fixup_pages_at = offsetof(typeof(start), fixup_page),
				.fixup_records_at = offsetof(typeof(start), record),
				.pages_at = sizeof start,
			},
		.page_map = {{0, 0, 1, 0}, {0, 0, 2, 0}, {0, 0, 3, 0}, {0, 0, 4, 0}},
	};
	for (u32 i = 0; i < TWO_OBJECTS; i++) {
		const bool code = i < codes;
		start.object[i] = (LeObject){.size = i >= TWO_CODE ? TWO_WORDS * 4 : i ? sizeof called_bytes : sizeof caller_bytes,
									 .base = (i + 1) << 16,
									 .flags = LE_READABLE | LE_32BIT | (code ? LE_EXECUTABLE : LE_WRITABLE),
									 .first_page = i + 1,
									 .pages = 1};
	}
	for (u32 i = 0; i < TWO_FIXUPS; i++) {
		const u8 record[] = {7, 0, two_fixup[i].at, 0, two_fixup[i].to + 1, two_fixup[i].offset, 0};
		memcpy(start.record[i], record, sizeof record);
		for (u32 k = two_fixup[i].from + 1; k <= TWO_OBJECTS; k++) start.fixup_page[k] += sizeof record;
	}
	memcpy(page[0], caller_bytes, sizeof caller_bytes);
	memcpy(page[1], called_bytes, sizeof called_bytes);
	add_bytes(file, &start, sizeof start);
	add_bytes(file, page, sizeof page);
	add_bytes(file, (const u8[TWO_WORDS * 4]){0}, TWO_WORDS * 4);
}

static Result run_two(int slice, int event) {
	const u32 page = PAGES + (two_place[1] >> 12) * 4;
	start();
	const u8 changed = memory[two_place[1] + TWO_CHANGED], first = memory[two_place[1]];
	memcpy(memory + two_place[1], called_bytes, sizeof called_bytes);
	if (event >= TWO_DROPPED) memory[two_place[1]] = SUBTRACT;
	if (memory[two_place[1]] != first) bart_note_write(two_place[1], 1);
	if (memory[two_place[1] + TWO_CHANGED] != changed) bart_note_write(two_place[1] + TWO_CHANGED, 1);
	for (u32 i = TWO_CODE; i < TWO_OBJECTS; i++) memset(memory + two_place[i], 0, TWO_WORDS * 4);
	for (u32 i = 0; i < TWO_FIXUPS; i++) AOT_M32(memory + two_place[two_fixup[i].from] + two_fixup[i].at) = two_place[two_fixup[i].to] + two_fixup[i].offset;
	memcpy(memory + TWO_COPY, memory + two_place[1], sizeof called_bytes);
	memory[TWO_COPY + TWO_CHANGED] ^= 0x2a;
	AOT_M32(memory + two_place[2] + 4) = event;
	AOT_M32(memory + two_place[2] + 8) = page;
	AOT_M32(memory + two_place[2] + 12) = TWO_COPY | 0x67;
	AOT_M32(memory + two_place[3] + 12) = event == TWO_RETURNS ? TWO_MIDDLE : 0;
	const u32 calls = bart_calls;
	const u64 before = insns_interp;
	Result r = {0};
	for (int i = 0; i < SLICE && !r.finished; i++) {
		cpui386_step(cpu, slice);
		r.finished = cpu->next_ip == the->finish;
	}
	refresh_flags(cpu);
	for (int i = 0; i < 8; i++) r.r[i] = cpu->gprx[i].r32;
	r.flags = cpu->flags;
	for (u32 i = TWO_CODE; i < TWO_OBJECTS; i++) memcpy(r.program + (i - TWO_CODE) * TWO_WORDS * 4, memory + two_place[i], TWO_WORDS * 4);
	r.interpreted = (u32)(insns_interp - before);
	r.entries = bart_calls - calls;
	if (event == TWO_MAPPED) {
		AOT_M32(memory + page) = two_place[1] | 0x67;
		tlb_clear(cpu);
	}
	return r;
}

static bool cover_called(void) {
	enum { FUNCTIONS = 64, FRAMES = 16 };
	static u8 accepted[FUNCTIONS];
	static ProgramProof proof[FUNCTIONS];
	static u32 frame[FRAMES];
	static ProgramPatch patch[PROGRAM_PATCHES];
	static ProgramPlace place[TWO_CODE];
	static DosProgram other = {.path = "other", .kind = BARTFILE_FLAT};
	ProgramSlot* const s = other.slot = &program_slot[HELD];
	const ProgramPlace* const called = &programs->slot->place[1];
	if (programs->nfunction > FUNCTIONS || !called->placed) return false;
	*s = *programs->slot;
	s->owner = &other;
	s->accepted = accepted, s->proof = proof;
	s->frame = frame, s->patch = patch, s->place = place;
	for (u32 i = 0; i < TWO_CODE; i++) place[i] = programs->slot->place[i], place[i].placed = false;
	const bool settled = program_settle(cpu, &other, 1, two_place[1] + TWO_CHANGED);
	program_span_drop(s, 0);
	memset(s, 0, sizeof *s);
	return settled && !called->placed;
}

static int refused_once(const char* name, const Result* want, u32 most) {
	u32 loads = 0, from = reading.from;
	bool good = true;
	for (int i = 0; i < TWO_WARM; i++) {
		cpu->cycle += PROGRAM_WAIT;
		const Result r = run_two(SLICE, TWO_PLAIN);
		loads += reading.from != from;
		from = reading.from;
		good &= r.finished && !memcmp(r.r, want->r, sizeof r.r) && !(programs && programs->slot);
	}
	good &= loads <= most;
	printf("%s: %s, %u loads in %d waits, at most %u\n", name, good ? "is refused" : "wrong", loads, TWO_WARM, most);
	return !good;
}

static int check_replaced(char** argv, const Result* want) {
	write_two("one.386", 1);
	run(0, (char*[]){argv[1], "--format", "le", "one.386", NULL});
	run(0, (char*[]){argv[2], "one.386.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "one.386.cle", "p.ir", "-o", "one.new", NULL});
	program_scan();
	if (rename("one.new", "two.bart")) fail("cannot replace two.bart");
	int bad = refused_once("a smaller file in the place of a known one", want, 1);
	if (timer_clock) return bad;
	run(0, (char*[]){argv[3], "--clock=timer", "--backend=direct", "one.386.cle", "p.ir", "-o", "two.bart", NULL});
	program_scan();
	bad += refused_once("a file that does not count, without its list", want, 0);
	return bad;
}

static int fits_with_data(void) {
	static const struct { u32 good, all; bool fits; } want[] = {{3, 8, true}, {11, 24, true}, {2, 3, true}, {1, 1, true}, {0, 1, false}, {1, 2, false}, {2, 8, false}, {3, 12, false}};
	enum { MOST = 24, PIECE = 8 };
	DosProgram* const c = calloc(1, sizeof *c + MOST * sizeof *c->sign);
	int wrong = 0;
	for (u32 i = 0; i < sizeof want / sizeof *want; i++) {
		c->nsign = want[i].all;
		for (u32 k = 0; k < want[i].all; k++) {
			u8* const p = memory + TWO_COPY + k * PIECE;
			for (u32 b = 0; b < PIECE; b++) p[b] = (u8)(k * PIECE + b);
			c->sign[k] = (ProgramSign){.from = k * PIECE, .crc = cle_crc32(0, p, PIECE), .segment = 1, .bytes = PIECE};
			if (k >= want[i].good) p[0] ^= 0xff;
		}
		wrong += program_fits_at(cpu, c, 1, TWO_COPY) != want[i].fits;
	}
	free(c);
	printf("an object with changed data among its code: %s, %d of %zu wrong\n", wrong ? "wrong" : "ok", wrong, sizeof want / sizeof *want);
	return wrong;
}

static bool ask_beside(bool both) {
	enum { FIRST = 0x70000 };
	const u32 place[TWO_OBJECTS] = {FIRST, (FIRST + sizeof caller_bytes + 3) & ~3u, two_place[2], two_place[3]};
	memcpy(memory + place[0], caller_bytes, sizeof caller_bytes);
	memcpy(memory + place[1], called_bytes, sizeof called_bytes);
	for (u32 i = 0; i < TWO_FIXUPS; i++)
		if (two_fixup[i].from < TWO_CODE) AOT_M32(memory + place[two_fixup[i].from] + two_fixup[i].at) = place[two_fixup[i].to] + two_fixup[i].offset;
	if (!both) memset(memory + place[1], 0, sizeof called_bytes);
	bart_note_write(place[0], place[1] + sizeof called_bytes - place[0]);
	cpu->next_ip = place[0];
	cpu->cycle += PROGRAM_AGAIN;
	program_check(cpu);
	return program_owns(cpu);
}

static int neighbours_come_back(void) {
	enum { ROUNDS = 4, ASKS = 64 };
	DosProgram *const c = programs, *const twin = twin_of(c);
	int wrong = 0;
	u32 most = 0;
	run_two(SLICE, TWO_PLAIN);
	for (int round = 0; round < ROUNDS; round++) {
		const bool both = round & 1;
		int asks = 0;
		twin->ran = 2 * program_worth(c) + 1;
		program_open(cpu, twin);
		for (; asks < ASKS && !twin->slot; asks++) ask_beside(both);
		wrong += !twin->slot || c->slot;
		twin->ran = 0;
		c->ran = 1;
		const u32 before = program_places;
		for (asks = 0; asks < ASKS && !(c->slot && c->slot->place[0].placed); asks++) ask_beside(both);
		if (program_places - before > most) most = program_places - before;
		wrong += !c->slot || !c->slot->place[0].placed || c->slot->place[1].placed != both;
	}
	release_all();
	free(twin);
	c->ran = c->lately = 0;
	const bool good = !wrong && most <= 2 * TWO_CODE + 2;
	printf("a program comes back beside its other segment: %s, %d of %d wrong, places changed at most %u times\n", good ? "ok" : "wrong", wrong, 2 * ROUNDS, most);
	return !good;
}

static int check_two(char** argv) {
	enter_work();
	write_two(the->file, TWO_CODE);
	run(0, (char*[]){argv[1], "--format", "le", (char*)the->file, NULL});
	run(0, (char*[]){argv[2], "two.386.cle", "-o", "p.ir", NULL});
	CPU_CB* cb;
	cpu = cpui386_new(3, (char*)memory, RAM, &cb);
	cb->pic_read_irq = next_interrupt;
	cpui386_reset(cpu);
	protect();
	Result want[TWO_EVENTS];
	for (int event = 0; event < TWO_EVENTS; event++) want[event] = run_two(SLICE, event);
	build_module((char*[]){argv[3], "--backend=direct", "two.386.cle", "p.ir", "-o", "two.bart", NULL});
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
	for (int i = 0; i < TWO_WARM; i++) run_two(1, TWO_PLAIN);
	int bad = 0;
	for (int event = 0; event < TWO_EVENTS; event++) {
		static const char* const name[] = {"", ", the called one rewritten halfway", ", the called one mapped to other code halfway", ", a return to another address halfway", ", the called one rewritten after its place was dropped", ", the called one rewritten after another program took a part of its place"};
		const bool leaves = event == TWO_PATCHED || event == TWO_MAPPED || event >= TWO_DROPPED;
		int differ = 0, runs = 0, closed = 0, covered = 0;
		u32 interpreted = 0, entries = 0;
		for (int slice = 1; slice <= LONGEST; slice += leaves ? TWO_APART : 1)
			for (int i = 0; i < TWO_ROUNDS; i++) {
				Result warm = run_two(SLICE, TWO_PLAIN);
				for (int k = 0; k < TWO_WARM && (warm.interpreted > AWAY || warm.entries > TWO_ENTRIES); k++) {
					cpu->cycle += PROGRAM_AGAIN;
					warm = run_two(SLICE, TWO_PLAIN);
				}
				closed += warm.interpreted > AWAY || warm.entries > TWO_ENTRIES;
				if (warm.interpreted > interpreted) interpreted = warm.interpreted;
				if (warm.entries > entries) entries = warm.entries;
				if (event == TWO_DROPPED) run_two(SLICE, TWO_PATCHED);
				if (event == TWO_COVERED) covered += cover_called();
				const Result r = run_two(slice, event);
				differ += !r.finished || memcmp(r.r, want[event].r, sizeof r.r) || r.flags != want[event].flags || memcmp(r.program, want[event].program, 2 * TWO_WORDS * 4);
				runs++;
			}
		const bool good = want[event].finished && !differ && !closed && covered == (event == TWO_COVERED ? runs : 0) && (!event || memcmp(want[event].program, want->program, 2 * TWO_WORDS * 4));
		printf("two code segments entered in turn%s: %s, %d of %d runs differ, %d began without a link, at most %u interpreted and %u entries before\n", name[event], good ? "ok" : "wrong", differ, runs, closed, interpreted, entries);
		bad += !good;
	}
	return bad + fits_with_data() + neighbours_come_back() + check_replaced(argv, want);
}

enum { BESIDE_OBJECTS = 3, BESIDE_SMALL = 0x40, BESIDE_LARGE = 0x100, BESIDE_PLACE = 0x20000, BESIDE_IP = 0x20 };

static const u32 beside_size[BESIDE_OBJECTS] = {BESIDE_SMALL, BESIDE_SMALL, BESIDE_LARGE};

static const u8 beside_bytes[BESIDE_OBJECTS][BESIDE_LARGE] = {
	{0xb8, 0, 0, 0, 0, 0xb8, 0, 0, 0, 0, 0xe8, 0x11, 0, 0, 0, 0xe8, 0x1c, 0, 0, 0, 0xc3, [0x20] = 0x31, 0xc0, 0x40, 0x40, 0x40, 0x40, 0xc3, [0x30] = 0x31, 0xdb, 0x43, 0x43, 0x43, 0x43, 0xc3},
	{0x31, 0xc9, 0x41, 0x41, 0x41, 0xe8, 0x16, 0, 0, 0, 0xc3, [0x20] = 0x31, 0xd2, 0x42, 0x42, 0x42, 0x42, 0xc3},
	{0xe8, 0x3b, 0, 0, 0, 0xe8, 0x40, 0, 0, 0, 0xe8, 0x4b, 0, 0, 0, 0xe8, 0x5a, 0, 0, 0, 0xe8, 0x6b, 0, 0, 0, 0xe8, 0x82, 0, 0, 0, 0xe8, 0x8d, 0, 0, 0, 0xe8, 0x98, 0, 0, 0, 0xe8, 0xa3, 0, 0, 0, 0xc3, [0xa0] = 0x31, 0xf6, 0x46, 0x46, 0x46, 0x46, 0xc3, [0xb0] = 0x31, 0xff, 0x47, 0x47, 0x47, 0x47, 0xc3, [0xc0] = 0x31, 0xed, 0x45, 0x45, 0x45, 0x45, 0xc3, [0xd0] = 0x31, 0xc0, 0x48, 0x48, 0x48, 0x48, 0xc3},
};

static void write_beside(void) {
	static u8 page[BESIDE_OBJECTS][4096];
	static const u8 record[][7] = {{7, 0, 1, 0, 2, 0, 0}, {7, 0, 6, 0, 3, 0, 0}};
	struct {
		LeHeader header;
		LeObject object[BESIDE_OBJECTS];
		u8 page_map[BESIDE_OBJECTS][4];
		u32 fixup_page[BESIDE_OBJECTS + 1];
		u8 record[sizeof record], end[2];
	} start = {
		.header =
			{
				.signature = {'L', 'E'},
				.cpu = 3,
				.pages = BESIDE_OBJECTS,
				.start_and_stack = {1, 0, 1, BESIDE_SMALL},
				.page_size = sizeof *page,
				.last_page_size = BESIDE_LARGE,
				.object_table_at = offsetof(typeof(start), object),
				.objects = BESIDE_OBJECTS,
				.page_map_at = offsetof(typeof(start), page_map),
				.fixup_pages_at = offsetof(typeof(start), fixup_page),
				.fixup_records_at = offsetof(typeof(start), record),
				.pages_at = sizeof start,
			},
		.page_map = {{0, 0, 1, 0}, {0, 0, 2, 0}, {0, 0, 3, 0}},
		.fixup_page = {0, sizeof record, sizeof record, sizeof record},
	};
	memcpy(start.record, record, sizeof record);
	for (u32 i = 0; i < BESIDE_OBJECTS; i++) {
		start.object[i] = (LeObject){.size = beside_size[i], .base = (i + 1) << 16, .flags = LE_READABLE | LE_32BIT | LE_EXECUTABLE, .first_page = i + 1, .pages = 1};
		memcpy(page[i], beside_bytes[i], beside_size[i]);
	}
	add_bytes("beside.386", &start, sizeof start);
	add_bytes("beside.386", page, 2 * sizeof *page + BESIDE_LARGE);
}

static void beside_hangs(int signal) {
	static const char text[] = "neighbours of an object: wrong, the search does not end\n";
	(void)signal;
	_exit(write(1, text, sizeof text - 1) > 0 ? 1 : 2);
}

static int check_beside(char** argv) {
	static const struct Case flat = {"neighbours", "beside.386", .flat = true};
	static const struct {
		const char* name;
		bool left, large;
	} memories[] = {{"still empty memory", false, false}, {"what is left of a larger one", true, false}, {"the larger one in its place", false, true}};
	int bad = 0;
	the = &flat;
	enter_work();
	write_beside();
	run(0, (char*[]){argv[1], "--format", "le", "beside.386", NULL});
	run(0, (char*[]){argv[2], "beside.386.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "beside.386.cle", "p.ir", "-o", "beside.bart", NULL});
	signal(SIGALRM, beside_hangs);
	for (u32 i = 0; i < sizeof memories / sizeof *memories; i++) {
		const u32 small = BESIDE_PLACE + BESIDE_SMALL, large = small + BESIDE_SMALL;
		new_cpu();
		protect();
		for (int k = 0; k < 6; k++) set_seg(cpu, k, k == SEG_CS ? CODE : DATA);
		cpu->flags = 2;
		find_programs();
		memset(memory + BESIDE_PLACE, 0, 4096);
		memcpy(memory + BESIDE_PLACE, beside_bytes[0], BESIDE_SMALL);
		if (memories[i].left) memcpy(memory + small, beside_bytes[2], BESIDE_LARGE);
		memcpy(memory + small, beside_bytes[1], BESIDE_SMALL);
		if (memories[i].large) memcpy(memory + large, beside_bytes[2], BESIDE_LARGE);
		AOT_M32(memory + BESIDE_PLACE + 1) = small;
		AOT_M32(memory + BESIDE_PLACE + 6) = large;
		alarm(3);
		for (int n = 0; n < TWO_WARM; n++) {
			cpu->next_ip = BESIDE_PLACE + BESIDE_IP;
			cpui386_step(cpu, 2);
			cpu->cycle += PROGRAM_WAIT;
		}
		alarm(0);
		const ProgramPlace* const place = programs && programs->slot ? programs->slot->place : NULL;
		const bool good = place && place[0].placed && place[1].placed && place[1].origin + place[1].start == small && place[2].placed == memories[i].large && (!place[2].placed || place[2].origin + place[2].start == large);
		printf("neighbours of an object beside %s: %s, placed %d %d %d\n", memories[i].name, good ? "ok" : "wrong", place && place[0].placed, place && place[1].placed, place && place[2].placed);
		bad += !good;
		release_all();
	}
	return bad;
}

enum { SHORT_PARTS = 8, SHORT_FIRST = 0x20, SHORT_FAR = 0x2000, SHORT_SIZE = SHORT_FAR + 12, SHORT_SEGMENT = 0x1000 };

static u8 shrinking_bytes[SHORT_SIZE];

static void write_shrinking(void) {
	u8* const code = shrinking_bytes;
	for (u32 i = 0; i <= SHORT_PARTS; i++) {
		const u32 at = i < SHORT_PARTS ? SHORT_FIRST + 16 * i : SHORT_FAR, away = at - 3 * (i + 1);
		memcpy(code + 3 * i, (const u8[]){0xe8, (u8)away, (u8)(away >> 8)}, 3);
		memcpy(code + at, (const u8[]){0xb8, (u8)i, 0x10, 0x05, 0x34, 0x12, 0x35, 0x21, 0x43, 0x01, 0xc3, 0xc3}, 12);
	}
	memcpy(code + 3 * (SHORT_PARTS + 1), (const u8[]){0xeb, 0x100 - 3 * (SHORT_PARTS + 1) - 2}, 2);
	add_bytes("short.com", code, SHORT_SIZE);
}

static int check_freed(char** argv) {
	enter_work();
	add_bytes(the->file, the->code, the->size);
	write_shrinking();
	CPU_CB* cb;
	cpu = cpui386_new(3, (char*)memory, RAM, &cb);
	cb->pic_read_irq = next_interrupt;
	cpui386_reset(cpu);
	const Result want = run_program(SLICE, -1);
	for (int i = 0; i < 2; i++) {
		char* const name = i ? "short" : "glue";
		char com[16], cle[16], ir[16], bart[16];
		snprintf(com, sizeof com, "%s.com", name);
		snprintf(cle, sizeof cle, "%s.cle", name);
		snprintf(ir, sizeof ir, "%s.ir", name);
		snprintf(bart, sizeof bart, "%s.bart", name);
		run(0, (char*[]){argv[1], com, "-o", cle, NULL});
		run(0, (char*[]){argv[2], cle, "-o", ir, NULL});
		build_module((char*[]){argv[3], "--backend=direct", cle, ir, "-o", bart, NULL});
	}
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
	memset(memory + the->base, 0, the->size);
	memcpy(memory + (SHORT_SEGMENT << 4) + the->ip, shrinking_bytes, SHORT_SIZE);
	for (int i = 0; i < 6; i++) set_seg(cpu, i, SHORT_SEGMENT);
	cpu->gprx[4].r32 = the->stack;
	cpu->next_ip = the->ip;
	for (int i = 0; i < HELD; i++) cpui386_step(cpu, SLICE);
	const bool first = program_owns(cpu) && strstr(program->owner->path, "short");
	const u32 before = program_places;
	for (int i = 0; i < HELD; i++) run_program(SLICE, -1);
	const Result r = run_program(SLICE, -1);
	u32 checks = 0, second = 0;
	const u32 came = program_places - before;
	for (u32 i = 0; i < REAL_VECTOR; i++) second += asked_at(the->segment - i, the->ip + 16 * i, &checks) && strstr(program->owner->path, "glue");
	const bool back = asked_at(SHORT_SEGMENT, the->ip, &checks) && strstr(program->owner->path, "short");
	const u32 kept_places = program_places;
	const bool other = asked_at(SHORT_SEGMENT, SHORT_SIZE + the->ip + 4, &checks) && strstr(program->owner->path, "glue");
	const u32 moved = program_places - kept_places;
	printf("a paragraph goes from one program to the other: %s, links end %u times when a program comes, %u times when the paragraph moves\n", came && back && other && moved ? "ok" : "wrong", came, moved);
	const bool good = first && same(&r, &want) && r.interpreted <= HELD && second == REAL_VECTOR && came && back && other && moved;
	printf("%s: %s, the other one %s found, %u of %u instructions interpreted, %u of %d paragraphs are its own\n", the->name, good ? "ok" : "wrong", first ? "was" : "was not", r.interpreted, r.instructions, second, REAL_VECTOR);
	return !good;
}

enum { HALF_SITE = 16, HALF_WARM = 4000, HALF_CODE = 0x500, HALF_PARK = 0x404, HALF_EDGE = 0x5000, HALF_BASE = 0x30000, HALF_TASK = 0x51000, HALF_STACK = 0x51ff0, HALF_STOP = 0x51800, HALF_FILL = 0x3c, HALF_REACH = 44, HALF_STEPS = 40, HALF_LEAD = 8, HALF_SEGMENT = 0x40, HALF_PLACE = 0x20000 };

static const struct {
	const char* name;
	u8 size, code[5];
	u16 undefined;
	bool moves, interpreted;
} half_site[] = {
	{"PUSHA", 1, {0x60}}, {"PUSHAD", 2, {0x66, 0x60}}, {"POPA", 1, {0x61}}, {"POPAD", 2, {0x66, 0x61}},
	{"ENTER 4,0", 4, {0xc8, 4, 0, 0}}, {"ENTER 4,1", 4, {0xc8, 4, 0, 1}}, {"ENTER 4,3", 4, {0xc8, 4, 0, 3}}, {"ENTER 4,3 wide", 5, {0x66, 0xc8, 4, 0, 3}},
	{"LEAVE", 1, {0xc9}}, {"LEAVE wide", 2, {0x66, 0xc9}}, {"PUSHF", 1, {0x9c}}, {"PUSHFD", 2, {0x66, 0x9c}}, {"POPF", 1, {0x9d}, .moves = true},
	{"PUSH m16", 2, {0xff, 0x37}}, {"PUSH m32", 3, {0x66, 0xff, 0x37}}, {"POP m16", 2, {0x8f, 0x07}}, {"POP m32", 3, {0x66, 0x8f, 0x07}}, {"POP [SP]", 5, {0x67, 0x36, 0x8f, 0x04, 0x24}}, {"PUSH [SP]", 5, {0x67, 0x36, 0xff, 0x34, 0x24}},
	{"CALL m16", 2, {0xff, 0x17}, .moves = true}, {"CALL far m", 2, {0xff, 0x1f}, .moves = true}, {"JMP far m", 2, {0xff, 0x2f}, .moves = true}, {"RET", 1, {0xc3}, .moves = true}, {"RETF", 1, {0xcb}, .moves = true}, {"RETF wide", 2, {0x66, 0xcb}, .moves = true}, {"IRET", 1, {0xcf}, .moves = true},
	{"LDS", 2, {0xc5, 0x07}, .moves = true}, {"LES", 2, {0xc4, 0x07}, .moves = true}, {"POP ES", 1, {0x07}, .moves = true},
	{"XCHG", 2, {0x87, 0x07}}, {"XCHG m32", 3, {0x66, 0x87, 0x07}}, {"XADD", 3, {0x0f, 0xc1, 0x07}, .interpreted = true}, {"CMPXCHG", 3, {0x0f, 0xb1, 0x0f}}, {"ADC m,r", 2, {0x11, 0x07}}, {"SBB m,r", 2, {0x19, 0x07}}, {"INC m", 2, {0xff, 0x07}}, {"NEG m", 2, {0xf7, 0x1f}},
	{"RCL m,1", 2, {0xd1, 0x17}}, {"RCR m,1", 2, {0xd1, 0x1f}}, {"RCL m,5", 3, {0xc1, 0x17, 5}, OF}, {"RCR m,5", 3, {0xc1, 0x1f, 5}, OF}, {"RCL m,CL", 2, {0xd3, 0x17}, OF}, {"RCL m32,5", 4, {0x66, 0xc1, 0x17, 5}, OF}, {"SHL m,CL", 2, {0xd3, 0x27}, OF},
	{"SHLD m,r,5", 4, {0x0f, 0xa4, 0x07, 5}, OF}, {"SHRD m,r,CL", 3, {0x0f, 0xad, 0x07}, OF}, {"BTS m,5", 4, {0x0f, 0xba, 0x2f, 5}, OF | SF | PF}, {"MUL m", 2, {0xf7, 0x27}, SF | ZF | PF},
	{"MOVSW", 1, {0xa5}}, {"MOVSD", 2, {0x66, 0xa5}}, {"CMPSW", 1, {0xa7}}, {"LODSW", 1, {0xad}}, {"STOSW", 1, {0xab}}, {"SCASW", 1, {0xaf}},
};

enum { HALF_SITES = sizeof half_site / sizeof *half_site };
_Static_assert(HALF_SITES * HALF_SITE <= HALF_PARK, "sites");

static void half_program(u8* code) {
	static const u8 lead[HALF_LEAD] = {0x42, 0x4a, 0x42, 0x4a, 0x42, 0x4a, 0x01, 0xc8}, stay[] = {0xeb, 0xfe};
	memset(code, HALF_PARK & 255, HALF_CODE);
	for (u32 i = 0; i < HALF_SITES; i++) {
		u8* const at = code + i * HALF_SITE;
		memcpy(at, lead, sizeof lead);
		memcpy(at + sizeof lead, half_site[i].code, half_site[i].size);
		memcpy(at + sizeof lead + half_site[i].size, stay, sizeof stay);
	}
	memcpy(code + HALF_PARK, stay, sizeof stay);
}

static void write_half(void) {
	u8 code[HALF_CODE], entries[2 + 3 * HALF_SITES + 1] = {HALF_SITES, 1};
	const NeStart start = {
		.stub = {.signature = {'M', 'Z'}, .ne_header_at = sizeof(NeStub)},
		.header = {.signature = {'N', 'E'}, .entry_table_at = sizeof start + HALF_CODE - sizeof(NeStub), .entry_table_size = sizeof entries, .segments = 1, .segment_table_at = sizeof(NeHeader), .sector_shift = 4},
		.segment = {.sector = sizeof start >> 4, .size = HALF_CODE, .memory = HALF_CODE},
	};
	for (u32 i = 0; i < HALF_SITES; i++) {
		entries[2 + 3 * i] = 1;
		entries[3 + 3 * i] = (u8)(i * HALF_SITE);
		entries[4 + 3 * i] = (u8)(i * HALF_SITE >> 8);
	}
	half_program(code);
	add_bytes("half.exe", &start, sizeof start);
	add_bytes("half.exe", code, sizeof code);
	add_bytes("half.exe", entries, sizeof entries);
}

typedef struct {
	u32 r[8], flags, ip, cs, cr2, interpreted;
	u8 data[2 * 4096], stack[64];
} Half;

static void run_half(u32 site, int below, int absent, bool over, int steps, Half* h) {
	over &= !half_site[site].moves;
	const u32 data = HALF_BASE + HALF_EDGE - 4096;
	const u32 at = over ? HALF_PARK + 12 : HALF_EDGE;
	static u8 image[sizeof h->data];
	half_program(image);
	if (memcmp(memory + HALF_PLACE, image, sizeof image)) {
		memcpy(memory + HALF_PLACE, image, sizeof image);
		bart_note_write(HALF_PLACE, sizeof image);
	}
	descriptor(HALF_SEGMENT, HALF_PLACE << 16 | (HALF_CODE - 1), HALF_PLACE >> 16 | 0xfb00);
	descriptor(HALF_SEGMENT + 8, (over ? HALF_PLACE : HALF_BASE) << 16 | 0xffff, (over ? HALF_PLACE : HALF_BASE) >> 16 | 0xf300);
	for (u32 i = 0; i < sizeof h->data; i++) memory[data + i] = half_site[site].moves ? (u8)HALF_PARK : (u8)(i * 37 + (i >> 5) + HALF_FILL);
	memset(memory + HALF_STACK - sizeof h->stack, 0, sizeof h->stack);
	bart_note_write(data, sizeof h->data);
	for (int side = -1; side <= 1; side += 2) {
		const u32 page = side < 0 ? data : data + 4096;
		AOT_M32(memory + PAGES + (page >> 12) * 4) = page | (absent == side ? 0x66 : 0x67);
	}
	tlb_clear(cpu);
	cpu->cpl = 3;
	for (int i = 0; i < 6; i++) set_seg(cpu, i, (i == SEG_CS ? HALF_SEGMENT : HALF_SEGMENT + 8) | 3);
	for (u32 i = 0; i < 8; i++) cpu->gprx[i].r32 = 0x9e3779b9u * (i + 1);
	cpu->gprx[0].r32 *= (u32)below * 2 + 1;
	cpu->gprx[1].r32 = 0x7b039007;
	cpu->gprx[3].r32 = 0x10000 | (at + below);
	for (int i = 4; i < 8; i++) cpu->gprx[i].r32 = at + below;
	if (half_site[site].size < 3 && (half_site[site].code[half_site[site].size - 1] & 0xf5) == 0xa5) cpu->gprx[6].r32 = at - 64;
	cpu->flags = 0x202;
	cpu->cc.mask = 0;
	cpu->cr2 = 0;
	cpu->next_ip = site * HALF_SITE;
	const u64 before = insns_interp;
	cpui386_step(cpu, steps);
	h->interpreted = (u32)(insns_interp - before);
	if (cpu->shutdown) fail("%s: the program stops at %x", half_site[site].name, cpu->ip);
	refresh_flags(cpu);
	for (int i = 0; i < 8; i++) h->r[i] = cpu->gprx[i].r32;
	h->flags = cpu->flags & ~(AF | half_site[site].undefined);
	h->ip = cpu->next_ip;
	h->cs = cpu->seg[SEG_CS].sel;
	h->cr2 = cpu->cr2;
	memcpy(h->data, memory + (over ? HALF_PLACE & ~4095 : data), sizeof h->data);
	memcpy(h->stack, memory + HALF_STACK - sizeof h->stack, sizeof h->stack);
	AOT_M32(memory + HALF_STACK - 8) = 0;
}

static u32 half_differs(const Half* a, const Half* b, u16 undefined) {
	enum { FLAGS_SLOT = sizeof a->stack - 12 };
	Half x = *a, y = *b;
	AOT_M32(x.stack + FLAGS_SLOT) &= ~(AF | undefined);
	AOT_M32(y.stack + FLAGS_SLOT) &= ~(AF | undefined);
	return memcmp(x.r, y.r, offsetof(Half, interpreted)) || memcmp(x.data, y.data, sizeof x.data + sizeof x.stack);
}

static bool past_the_end(u32* limited) {
	enum { ROUNDS = 1000, BODY = 4, PAST = HALF_CODE + 0x20 };
	static const u8 body[] = {0x40, 0x43, 0x47, 0xeb, 0xfb};
	bool good = true;
	for (u32 from = 0; from < 2; from++) {
		run_half(0, 0, 0, false, HALF_WARM, &(Half){0});
		memcpy(memory + HALF_PLACE + PAST, body, sizeof body);
		memcpy(memory + HALF_PLACE + HALF_PARK, (const u8[]){0xe9, (PAST - HALF_PARK - 3) & 255, (PAST - HALF_PARK - 3) >> 8}, 3);
		bart_note_write(HALF_PLACE, 2 * HALF_CODE);
		descriptor(HALF_SEGMENT, HALF_PLACE << 16 | (2 * HALF_CODE - 1), HALF_PLACE >> 16 | 0xfb00);
		set_seg(cpu, SEG_CS, HALF_SEGMENT | 3);
		cpu->next_ip = from ? HALF_PARK : PAST;
		cpu->gprx[0].r32 = cpu->gprx[3].r32 = cpu->gprx[7].r32 = 0;
		alarm(20);
		cpui386_step(cpu, ROUNDS * BODY + from);
		alarm(0);
		good &= cpu->gprx[0].r32 == ROUNDS && cpu->gprx[3].r32 == ROUNDS && cpu->gprx[7].r32 == ROUNDS && cpu->next_ip == PAST;
	}
	run_half(0, 0, 0, false, HALF_WARM, &(Half){0});
	descriptor(HALF_SEGMENT, HALF_PLACE << 16 | (HALF_CODE - 1), HALF_PLACE >> 16 | 0xfb00);
	set_seg(cpu, SEG_CS, HALF_SEGMENT | 3);
	cpu->next_ip = 0x9090;
	alarm(20);
	cpui386_step(cpu, HALF_STEPS);
	alarm(0);
	*limited = cpu->next_ip ^ cpu->seg[SEG_CS].sel << 16;
	return good;
}

static int check_half(char** argv) {
	static const struct Case half = {"an instruction that cannot finish", "half.exe", .flat = true};
	enum { ABSENT = 3, SPAN = 2 * HALF_REACH + 1 };
	static Half want[HALF_SITES][ABSENT + 1][SPAN], got;
	the = &half;
	enter_work();
	write_half();
	run(0, (char*[]){argv[1], "half.exe", NULL});
	run(0, (char*[]){argv[2], "half.exe.cle", "-o", "p.ir", NULL});
	CPU_CB* cb;
	cpu = cpui386_new(3, (char*)memory, RAM, &cb);
	cb->pic_read_irq = next_interrupt;
	cpui386_reset(cpu);
	protect();
	memcpy(memory + HALF_STOP, (const u8[]){0xeb, 0xfe}, 2);
	for (u32 no = 10; no < 15; no++) {
		AOT_M32(memory + GATES + no * 8) = CODE << 16 | (HALF_STOP & 0xffff);
		AOT_M32(memory + GATES + no * 8 + 4) = (HALF_STOP & 0xffff0000) | 0x8e00;
	}
	AOT_M32(memory + HALF_TASK + 4) = HALF_STACK;
	AOT_M32(memory + HALF_TASK + 8) = DATA;
	cpu->seg[SEG_TR].base = HALF_TASK;
	cpu->seg[SEG_TR].limit = 0x67;
	cpu->seg[SEG_TR].flags = 0x8b;
	for (u32 i = 0; i < HALF_SITES; i++)
		for (int absent = -1; absent <= 2; absent++)
			for (int at = 0; at < SPAN; at++) run_half(i, at - HALF_REACH, absent == 2 ? 0 : absent, absent == 2, HALF_STEPS, &want[i][absent + 1][at]);
	u32 limited, now;
	bool goes = past_the_end(&limited);
	build_module((char*[]){argv[3], "--backend=direct", "half.exe.cle", "p.ir", "-o", "half.bart", NULL});
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
	int bad = 0;
	for (int checked = 0; checked < 2; checked++) {
		ne_check = checked;
		for (u32 i = 0; i < HALF_SITES; i++) {
			u32 differ = 0, interpreted = 0;
			const unsigned long long before = ne_mismatch;
			for (int k = 0; k < 4; k++) run_half(i, 0, 0, false, HALF_WARM, &got);
			for (int absent = -1; absent <= 2; absent++)
				for (int at = 0; at < SPAN; at++) {
					run_half(i, at - HALF_REACH, absent == 2 ? 0 : absent, absent == 2, HALF_STEPS, &got);
					differ += half_differs(&got, &want[i][absent + 1][at], half_site[i].undefined);
					if (!absent) interpreted += got.interpreted != 0;
				}
			const u32 stopped = (u32)(ne_mismatch - before);
			if (!differ && !stopped && (checked || half_site[i].moves || half_site[i].interpreted == (interpreted == SPAN))) continue;
			printf("%s: wrong, %u of %u runs differ, %u leaves with another state, %u runs with interpreted code\n", half_site[i].name, differ, (ABSENT + 1) * SPAN, stopped, interpreted);
			bad++;
		}
	}
	ne_check = false;
	fflush(stdout);
	goes &= past_the_end(&now) && now == limited;
	printf("code past the end of its segment: %s\n", goes ? "ok" : "wrong");
	bad += !goes;
	printf("%s: %s, %d instructions, %d wrong\n", half.name, bad ? "wrong" : "ok", HALF_SITES, bad);
	return bad != 0;
}

typedef struct {
	u32 r[8], flags, ip, cs, shutdown, memory, interpreted;
} Reached;

enum { REACH_MEMORY = 0x10000, REACH_SEGMENT = 0x1000, REACH_IP = 0x100, REACH_SIZE = 0x100, REACH_WARM = 4000, REACH_STEPS = 30, REACH_LATE = 16, REACH_LOW = 4, REACH_TOP = 0x180, REACH_FREE = 0xff00 };

static u32 run_reach(u32 sp, int steps, const u8* code, Reached* r) {
	u8* const at = memory + REACH_SEGMENT * 16;
	memset(at, 0, REACH_IP);
	memset(at + REACH_IP + REACH_SIZE, 0, REACH_MEMORY - REACH_IP - REACH_SIZE);
	if (memcmp(at + REACH_IP, code, REACH_SIZE)) {
		memcpy(at + REACH_IP, code, REACH_SIZE);
		bart_note_write(REACH_SEGMENT * 16, REACH_MEMORY);
	}
	for (u32 no = 0; no < 32; no++) AOT_M32(memory + no * 4) = REACH_SEGMENT << 16 | 0x148;
	for (int i = 0; i < 6; i++) set_seg(cpu, i, REACH_SEGMENT);
	for (u32 i = 0; i < 8; i++) cpu->gprx[i].r32 = 0x9e3779b9u * (i + 1);
	cpu->gprx[4].r32 = sp;
	cpu->flags = 2;
	cpu->cc.mask = 0;
	cpu->next_ip = REACH_IP;
	const u64 before = insns_interp;
	const unsigned long from = (unsigned long)cpu->cycle;
	cpui386_step(cpu, steps);
	refresh_flags(cpu);
	*r = (Reached){.flags = cpu->flags & ~AF, .ip = cpu->next_ip, .cs = cpu->seg[SEG_CS].sel, .shutdown = cpu->shutdown};
	for (int i = 0; i < 8; i++) r->r[i] = cpu->gprx[i].r32;
	r->memory = cle_crc32(0, at, REACH_MEMORY);
	r->interpreted = (u32)(insns_interp - before);
	if (cpu->shutdown) cpui386_reset(cpu);
	return (u32)((unsigned long)cpu->cycle - from);
}

static int check_far(char** argv) {
	static const u8 lead[] = {0x42, 0x4a, 0x42, 0x4a, 0x42, 0x4a, 0x01, 0xc8}, stay[] = {0xeb, 0xfe};
	static const struct Case far = {"a far call whose stack reaches translated code", "far.com"};
	static Reached want[REACH_TOP][REACH_LATE], got;
	u8 code[REACH_SIZE] = {0};
	the = &far;
	enter_work();
	memcpy(code, lead, sizeof lead);
	memcpy(code + 0x08, (const u8[]){0x9a, 0x40, 0x01, REACH_SEGMENT & 255, REACH_SEGMENT >> 8, 0xe8, 0x50, 0, 0xeb, 0x2e}, 10);
	memcpy(code + 0x40, lead, sizeof lead);
	memcpy(code + 0x48, stay, sizeof stay);
	memcpy(code + 0x60, lead, sizeof lead);
	memcpy(code + 0x68, (const u8[]){0xb8, 0x34, 0x12, 0xc3}, 4);
	add_bytes("far.com", code, sizeof code);
	run(0, (char*[]){argv[1], "far.com", "-o", "p.cle", NULL});
	run(0, (char*[]){argv[2], "p.cle", "-o", "p.ir", NULL});
	CPU_CB* cb;
	cpu = cpui386_new(3, (char*)memory, RAM, &cb);
	cb->pic_read_irq = next_interrupt;
	cpui386_reset(cpu);
	for (u32 sp = REACH_LOW; sp < REACH_TOP; sp++)
		for (int late = 0; late < REACH_LATE; late++) run_reach(sp, REACH_STEPS + late, code, &want[sp][late]);
	if (bart_calls) fail("the reference runs translated");
	build_module((char*[]){argv[3], "--backend=direct", "p.cle", "p.ir", "-o", "far.bart", NULL});
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
	u32 differ = 0, left = 0, first = 0, native = 0;
	for (u32 sp = REACH_LOW; sp < REACH_TOP; sp++) {
		for (int i = 0; i < 2; i++) run_reach(REACH_FREE, REACH_WARM, code, &got);
		native += !got.interpreted;
		const u32 late = run_reach(sp, REACH_STEPS, code, &got) - REACH_STEPS;
		left += got.interpreted != 0;
		if ((late >= REACH_LATE || memcmp(&got, &want[sp][late], offsetof(Reached, interpreted))) && !differ++) first = sp;
	}
	const bool good = native == REACH_TOP - REACH_LOW && left && !differ;
	printf("%s: %s, %u of %d stacks differ, first %x, %u with interpreted code\n", far.name, good ? "ok" : "wrong", differ, REACH_TOP - REACH_LOW, first, left);
	return !good;
}

static int check_spread(char** argv) {
	enum { WARM = 64 };
	the = &spread;
	for (int i = 0; i < SPREAD_FUNCTIONS; i++) {
		const int at = SPREAD_FIRST + i * SPREAD_APART, next = 4 + 3 * i + 3;
		const u8 body[] = {0x05, 1 << i, 0x00, 0xc3}, call[] = {0xe8, (u8)(at - next), (at - next) >> 8}, word[] = {(u8)at, (at + 0x100) >> 8};
		memcpy(spread_bytes + at, body, sizeof body);
		memcpy(spread_bytes + next - 3, call, sizeof call);
		memcpy(spread_bytes + SPREAD_TABLE + 2 * i, word, sizeof word);
	}
	enter_work();
	add_bytes(the->file, the->code, the->size);
	run(0, (char*[]){argv[1], "spread.com", NULL});
	run(0, (char*[]){argv[2], "spread.com.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "spread.com.cle", "p.ir", "-o", "spread.bart", NULL});
	CPU_CB* cb;
	cpu = cpui386_new(3, (char*)memory, RAM, &cb);
	cpui386_reset(cpu);
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
	u32 bad = 0, entries = 0;
	for (int i = 0; i < WARM; i++) {
		start();
		cpu->gprx[2].r32 = 0;
		const u32 calls = bart_calls;
		for (int k = 0; k < 1 << 12 && cpu->next_ip != the->finish; k++) cpui386_step(cpu, SLICE);
		entries = bart_calls - calls;
		bad += cpu->next_ip != the->finish || cpu->gprx[0].r16 != ((1 << SPREAD_FUNCTIONS) - 1) * SPREAD_ROUNDS;
	}
	const u32 sets = program && program->owner ? program->file.sets : 0;
	bad += sets < SPREAD_FUNCTIONS || entries > CROSS_ENTRIES;
	printf("%s: %s, %u wrong, %u sets, %u entries for %u calls\n", the->name, bad ? "wrong" : "ok", bad, sets, entries, SPREAD_FUNCTIONS * SPREAD_ROUNDS);
	return bad != 0;
}

static void translate_flat(char** argv);

static int check_once(char** argv, const struct Case* once) {
	char cle[32];
	the = once;
	enter_work();
	new_cpu();
	if (the->flat) protect();
	if (the->open) cpu->cr0 = 1;
	if (the->code == bounds_bytes) {
		for (u32 page = 0; page < 2; page++) AOT_M32(memory + PAGES + ((RAM >> 12) - 1 + page) * 4) = 0x60000 + (page << 13) | 0x67;
		for (u32 page = 0; page < 3; page++) memset(memory + 0x60000 + (page << 12), 0x35 + page, 4096);
		memset(memory + RAM - 4096, 0x35, 4096);
		memset(memory + RAM, 0x36, 4096);
		tlb_clear(cpu);
	}
	const Result want = run_program(SLICE, -1);
	if (the->flat) translate_flat(argv);
	else {
		add_bytes(the->file, the->code, the->size);
		snprintf(cle, sizeof cle, "%s.cle", the->file);
		run(0, (char*[]){argv[1], (char*)the->file, NULL});
		run(0, (char*[]){argv[2], cle, "-o", "p.ir", NULL});
		build_module((char*[]){argv[3], "--backend=direct", cle, "p.ir", "-o", "once.bart", NULL});
		find_programs();
	}
	Result r = want;
	for (int i = 0; i < HELD && r.interpreted; i++) r = run_program(want.instructions, -1);
	const bool good = !r.interpreted && same(&r, &want);
	printf("%s: %s, %u of %u interpreted, BX %x DX %x SI %x DI %x BP %x, the interpreter alone %x %x %x %x %x\n", the->name, good ? "ok" : "wrong", r.interpreted, want.interpreted,
		   r.r[3], r.r[2], r.r[6], r.r[7], r.r[5], want.r[3], want.r[2], want.r[6], want.r[7], want.r[5]);
	return !good;
}

static void write_starved(void) {
	u8* const code = starved_bytes;
	memcpy(code, (const u8[]){0xb9, 0x20, 0x00, 0x00, 0x00}, STARVED_LOOP);
	for (u32 i = 0; i < STARVED_VALUES; i++) {
		const u32 at = STARVED_LOOP + STARVED_EACH * i;
		memcpy(code + at, (const u8[]){0x03, 0x1d, 0, 0, 0, 0, 0xe8}, 7);
		starved_site[i] = (u16)(at + 2);
		AOT_M32(code + at + 2) = starved_value(i);
		AOT_M32(code + at + 7) = STARVED_PLAIN - at - STARVED_EACH;
	}
	memcpy(code + STARVED_END, (const u8[]){0x49, 0x0f, 0x85, 0, 0, 0, 0, 0xeb, 0xfe, 0x81, 0xc3, 0x34, 0x12, 0x00, 0x00, 0xc3}, 16);
	AOT_M32(code + STARVED_END + 3) = STARVED_LOOP - STARVED_FINISH;
}

static int check_starved(char** argv) {
	the = &starved;
	write_starved();
	enter_work();
	new_cpu();
	protect();
	starved_filled = true;
	const Result want = run_program(SLICE, -1);
	change = 1;
	const Result want_patched = run_program(SLICE, -1);
	change = 0;
	starved_filled = false;
	translate_flat(argv);
	u32 before = ~0u;
	for (int i = 0; i < HELD && before; i++) before = run_program(SLICE, -1).interpreted;
	starved_filled = true;
	change = 1;
	const Result patched = run_program(SLICE, -1);
	change = 0;
	Result r = want;
	for (int i = 0; i < HELD && r.interpreted; i++) {
		cpu->cycle += PROGRAM_AGAIN;
		r = run_program(SLICE, -1);
	}
	const bool good = !before && !r.interpreted && same(&r, &want) && same(&patched, &want_patched);
	printf("%s: %s, %u interpreted before the data and a function changed, %u of %u after\n", the->name, good ? "ok" : "wrong", before, r.interpreted, want.interpreted);
	return !good;
}

static u32 timer_due;

static void move_timer(void* o, int port, u8 v) {
	timer_due = (u32)cpu->cycle + TIMER_EVENT;
	cpui386_reschedule(cpu, TIMER_EVENT);
}

static u32 step_with_timer(void) {
	start();
	const u32 from = (u32)cpu->cycle;
	timer_due = from + SLICE;
	cpui386_step(cpu, SLICE);
	if ((s32)(timer_due - (u32)cpu->cycle) > 0) cpui386_step(cpu, (int)(timer_due - (u32)cpu->cycle));
	return (u32)cpu->cycle - from;
}

static int check_timer(char** argv) {
	enum { WARM = 64 };
	the = &timer;
	enter_work();
	add_bytes(the->file, the->code, the->size);
	run(0, (char*[]){argv[1], "timer.com", NULL});
	run(0, (char*[]){argv[2], "timer.com.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "timer.com.cle", "p.ir", "-o", "timer.bart", NULL});
	CPU_CB* cb;
	cpu = cpui386_new(3, (char*)memory, RAM, &cb);
	cb->io_read16 = device_read16;
	cb->io_write8 = move_timer;
	cpui386_reset(cpu);
	change = 1;
	const u32 want = step_with_timer();
	change = 0;
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
	const u32 calls = bart_calls;
	for (int i = 0; i < 1 << 16 && bart_calls < calls + WARM; i++) step_with_timer();
	const bool native = bart_calls >= calls + WARM;
	change = 1;
	const u32 single = bart_single, got = step_with_timer();
	change = 0;
	const bool good = native && bart_single > single && want < SLICE && got == want;
	printf("%s: %s, the timer is served after %u clocks, %u with the interpreter alone\n", the->name, good ? "ok" : "wrong", got, want);
	static BartCopy c;
	bart_publish(cpu, 1000, 0);
	const bool read = bart_stats_read(&c);
	unsigned long long by_reason = 0;
	for (int i = 0; i < BART_EXIT_KINDS; i++) by_reason += c.reason[i];
	const BartSite* top = &c.site[0];
	const bool counted = read && c.exits && c.exits == by_reason && c.exits <= c.entries && c.translated && c.sites && top->owner < c.programs && !strcmp(c.program[top->owner].name, "timer") && c.program[top->owner].instructions;
	printf("exits of the timer program: %s, %llu exits in %llu entries, %llu translated and %llu interpreted clocks, top site %x with %u exits for reason %u of %s\n", counted ? "ok" : "wrong",
		   (unsigned long long)c.exits, (unsigned long long)c.entries, (unsigned long long)c.translated, (unsigned long long)c.interpreted, top->at, top->count, top->reason, top->owner < c.programs ? c.program[top->owner].name : "none");
	return !good || !counted;
}

enum { OUT_BYTE, OUT_WORD, STORE_BYTE, STORE_WORD, STORE_STRING, LOAD_BYTE, MODIFY };

typedef struct {
	u16 kind, at, value;
} VideoOp;

extern void *probe_window, *probe_vga;
extern GuestClock probe_clock;
extern void (*probe_port_write)(void* vga, u32 port, u32 value);
void device_port_write(VGAState* vga, u32 port, u32 value);

static struct {
	u32 ports, bytes, words, reads;
} called, wanted;

static VGAState *shown, *reference;
static u32 served[4][4][2];

u32 get_uticks(void) { return 0; }

static void video_port(void* vga, u32 port, u32 value) {
	called.ports += port >> 1 == BARTFILE_GRAPHICS_PORT >> 1 || port >> 1 == BARTFILE_SEQUENCER_PORT >> 1;
	device_port_write(vga, port, value);
}

static void video_out(void* context, int port, u8 value) { video_port(shown, port, value); }

static void video_out_word(void* context, int port, u16 value) {
	video_port(shown, port, value & 0xff);
	video_port(shown, port + 1, value >> 8);
}

static u8 video_read(void* context, uword at) {
	called.reads++;
	return vga_mem_read(shown, at - 0xa0000);
}

static void video_byte(void* context, uword at, u8 value) {
	called.bytes++;
	vga_mem_write(shown, at - 0xa0000, value);
}

static void video_word(void* context, uword at, u16 value) {
	called.words++;
	for (int i = 0; i < 2; i++) vga_mem_write(shown, at + i - 0xa0000, value >> 8 * i);
}

static u32 video_state = 0x2545f491;

static u32 video_pick(u32 count) {
	u32 state = video_state;
	state ^= state << 13;
	state ^= state >> 17;
	video_state = state ^= state << 5;
	return (state >> 3) % count;
}

static void refer_port(u32 port, u32 value, u32 calls) {
	VgaWindow* const w = vga_window(reference);
	const u32 index = w->gr_index;
	if (port == BARTFILE_GRAPHICS_PORT + 1) wanted.ports += index > 1 && index != BARTFILE_GRAPHICS_BITS ? calls : 0;
	if (port == BARTFILE_SEQUENCER_PORT + 1) wanted.ports += w->sr_index != BARTFILE_SEQUENCER_MASK ? calls : 0;
	device_port_write(reference, port, value & 0xff);
}

static void refer_write(u32 at, u8 value) {
	VgaWindow* const w = vga_window(reference);
	const VgaWindow was = *w;
	served[w->gr[5] & 3][w->gr[3] >> 3 & 3][at < was.masked || at < was.size]++;
	w->size = w->masked = 0;
	vga_mem_write(reference, at, value);
	w->size = was.size;
	w->masked = was.masked;
}

static u8 refer_read(u32 at) {
	wanted.reads += at >= vga_window(reference)->read;
	return vga_mem_read(reference, at);
}

static void refer(const VideoOp* op, u8** out) {
	const VgaWindow* const w = vga_window(reference);
	switch (op->kind) {
		case OUT_WORD:
			refer_port(op->at, op->value, 0);
			refer_port(op->at + 1, op->value >> 8, 2);
			break;
		case OUT_BYTE:
			refer_port(op->at, op->value, 1);
			break;
		case STORE_WORD:
			wanted.words += op->at >= w->size16;
			refer_write(op->at, op->value);
			refer_write(op->at + 1, op->value >> 8);
			break;
		case LOAD_BYTE:
			for (int i = 1; i < VIDEO_TIMES; i++) refer_read(op->at);
			*(*out)++ = refer_read(op->at);
			break;
		default:
			for (int i = 0; i < (op->kind == MODIFY ? VIDEO_TIMES : 1); i++) {
				wanted.bytes += op->at >= w->size && op->at >= w->masked;
				refer_write(op->at, op->kind == MODIFY ? refer_read(op->at) | (u8)op->value : op->value);
			}
	}
}

static const VideoOp video_planted[] = {
	{OUT_WORD, 0x3c4, 0x0604}, {OUT_WORD, 0x3c4, 0x0f02}, {OUT_WORD, 0x3ce, 0x0001}, {OUT_WORD, 0x3ce, 0x0003}, {OUT_WORD, 0x3ce, 0x0005}, {OUT_WORD, 0x3ce, 0x0506}, {OUT_WORD, 0x3ce, 0xff08},
	{STORE_BYTE, 0x2000, 0x55}, {STORE_BYTE, 0x2001, 0xaa}, {LOAD_BYTE, 0x2000, 0},
	{OUT_WORD, 0x3ce, 0x8008}, {STORE_BYTE, 0x2002, 0xff}, {OUT_WORD, 0x3ce, 0x4008}, {LOAD_BYTE, 0x2001, 0}, {STORE_BYTE, 0x2003, 0x00},
	{OUT_WORD, 0x3ce, 0xff08}, {STORE_BYTE, 0x2004, 0x3c}, {OUT_WORD, 0x3ce, 0x1008}, {STORE_BYTE, 0x2005, 0xc3},
	{OUT_WORD, 0x3c4, 0x0302}, {STORE_BYTE, 0x2006, 0x5a}, {STORE_BYTE, 0x2000, 0x0f}, {OUT_WORD, 0x3c4, 0x0f02}, {STORE_BYTE, 0x2007, 0xa5},
	{OUT_WORD, 0x3ce, 0x0205}, {OUT_WORD, 0x3ce, 0x2008}, {LOAD_BYTE, 0x2000, 0}, {STORE_BYTE, 0x2008, 0x06}, {LOAD_BYTE, 0x2004, 0}, {STORE_BYTE, 0x2009, 0x09}, {MODIFY, 0x2001, 0x05},
};
enum { VIDEO_PLANTED = sizeof video_planted / sizeof *video_planted };

static VideoOp video_op(void) {
	const u32 what = video_pick(16);
	const u16 port = BARTFILE_GRAPHICS_PORT - (what == 6 ? 10 : 0);
	if (what > 6) {
		const u16 place = video_pick(8) ? 0x1000 + video_pick(64) : video_pick(0x10000);
		return (VideoOp){STORE_BYTE + (what > 11 ? 0 : what - 7), place == 0xffff ? 0 : place, video_pick(0x10000)};
	}
	const u32 index = what == 6 ? video_pick(8) ? 2 : video_pick(2) ? 4 : video_pick(8) : video_pick(3) ? (u32[]){0, 1, 8}[video_pick(3)] : video_pick(16);
	u32 value = video_pick(256);
	if (what == 6 && index == 4) value = video_pick(16) ? 6 : video_pick(16);
	else if (index == 1 && video_pick(2)) value = 0;
	else if (index == 8 && !video_pick(3)) value = 0xff;
	else if (what < 6 && index == 3) value = video_pick(3) ? 0 : video_pick(4) << 3 | video_pick(3);
	else if (what < 6 && index == 5) value = video_pick(4) | (video_pick(4) ? 0 : 8) | (video_pick(32) ? 0 : 0x10);
	else if (what < 6 && index == 6) value = video_pick(16) ? 5 : video_pick(16);
	if (what & 1) return (VideoOp){OUT_WORD, port, index | value << 8 | video_pick(16) << 4};
	return video_pick(2) ? (VideoOp){OUT_BYTE, port, index | video_pick(16) << 4} : (VideoOp){OUT_BYTE, port + 1, value};
}

static VGAState* video_card(u8* bytes) {
	static GuestClock clock;
	static const u16 set[][2] = {{0x3c2, 0x63}, {0x3c4, 0x0604}, {0x3c4, 0x0f02}, {0x3ce, 0x0005}, {0x3ce, 0x0506}, {0x3ce, 0xff08}};
	VGAState* const vga = vga_init((char*)bytes, VIDEO_BYTES, calloc(1, 1 << 20), 800, 480, &clock, NULL, NULL);
	device_port_write(vga, 0x3c2, 0x63);
	for (u32 i = 1; i < sizeof set / sizeof *set; i++) {
		device_port_write(vga, set[i][0], set[i][1] & 0xff);
		device_port_write(vga, set[i][0] + 1, set[i][1] >> 8);
	}
	return vga;
}

static bool video_same(const u8* bytes, const u8* other, const u8* reads, u32 count) {
	VgaWindow *const a = vga_window(shown), *const b = vga_window(reference);
	const u32 from = offsetof(VgaWindow, masked);
	return !memcmp(bytes, other, VIDEO_BYTES) && !memcmp(memory + the->segment * 16 + VIDEO_READS, reads, count) && !memcmp(a, b, offsetof(VgaWindow, cells)) &&
		   a->mask == b->mask && a->plane == b->plane && a->latch == b->latch && a->one == b->one && a->spot - a->cells == b->spot - b->cells &&
		   !memcmp((u8*)a + from, (u8*)b + from, sizeof *a - from);
}

static int check_video(char** argv, u32 seed) {
	video_state = seed;
	the = &video;
	enter_work();
	add_bytes(the->file, the->code, the->size);
	run(0, (char*[]){argv[1], "video.com", NULL});
	run(0, (char*[]){argv[2], "video.com.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "video.com.cle", "p.ir", "-o", "video.bart", NULL});
	u8 *const bytes = memory + RAM, *const other = calloc(1, VIDEO_BYTES);
	static u8 reads[VIDEO_OPS];
	shown = video_card(bytes);
	reference = video_card(other);
	probe_vga = shown;
	probe_window = vga_window(shown);
	probe_port_write = video_port;
	CPU_CB* cb;
	cpu = cpui386_new(3, (char*)memory, RAM, &cb);
	cb->io_write8 = video_out;
	cb->io_write16 = video_out_word;
	cb->iomem_read8 = video_read;
	cb->iomem_write8 = video_byte;
	cb->iomem_write16 = video_word;
	cpui386_reset(cpu);
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
	u32 bad = 0, slow = 0, stay = 0;
	for (int round = 0; round < VIDEO_ROUNDS && !bad; round++) {
		VideoOp* const script = (VideoOp*)(memory + the->segment * 16 + VIDEO_SCRIPT);
		start();
		memset(vga_window(shown)->marks, 0, VGA_PIECES);
		memset(vga_window(reference)->marks, 0, VGA_PIECES);
		memset(&called, 0, sizeof called);
		memset(&wanted, 0, sizeof wanted);
		u8* out = reads;
		for (int i = 0; i < VIDEO_OPS; i++) {
			script[i] = i < VIDEO_PLANTED ? video_planted[i] : video_op();
			refer(script + i, &out);
		}
		script[VIDEO_OPS] = (VideoOp){MODIFY + 1};
		cpu->gprx[6].r32 = VIDEO_SCRIPT;
		cpu->gprx[3].r32 = VIDEO_READS;
		for (int i = 0; i < 1 << 12 && cpu->next_ip != the->finish; i++) cpui386_step(cpu, 1 << 16);
		bad += cpu->next_ip != the->finish || !video_same(bytes, other, reads, (u32)(out - reads));
		if (round < HELD) continue;
		slow += called.ports > wanted.ports + 2 * VIDEO_OPENS || called.bytes != wanted.bytes || called.words != wanted.words || called.reads != wanted.reads;
		stay += called.bytes + called.words + called.reads + called.ports;
	}
	for (int mode = 0; mode < 4; mode++)
		for (int function = 0; function < 4; function++)
			printf("write mode %d, function %d: %u bytes in the Bank, %u in C\n", mode, function, served[mode][function][1], served[mode][function][0]), bad += !(served[mode][function][0] + served[mode][function][1]);
	printf("%s: %s, %u rounds wrong, %u with more calls than the C path needs, %u calls\n", the->name, bad || slow ? "wrong" : "ok", bad, slow, stay);
	return bad || slow;
}

typedef struct {
	u32 r[8], flags, memory, entry, cr2, cr3, frame[4], delivered;
	u32 raised, instructions, interpreted;
	u64 built;
} Pages;

static const struct Gone {
	const char *name;
	u32 table, page;
} gone[] = {
	{"a loaded page that an interrupt takes away", HELD_PAGES, HELD_PAGE >> 12},
	{"a stored page that an interrupt takes away", HELD_PAGES, PAGES >> 12},
	{"a loaded page that is not present", PAGES, HELD_PAGE >> 12},
	{"a stored page that is not present", PAGES, PAGES >> 12},
}, *absent;

static u8 held_video[HELD_VIDEO], held_open[HELD_SIZE];
static u32 held_up;

static u8 held_read(void* context, uword at) { return held_video[at & (HELD_VIDEO - 1)]; }
static u16 held_read_word(void* context, uword at) { return AOT_M16(held_video + (at & (HELD_VIDEO - 2))); }
static u32 held_read_long(void* context, uword at) { return AOT_M32(held_video + (at & (HELD_VIDEO - 4))); }
static void held_byte(void* context, uword at, u8 value) { held_video[at & (HELD_VIDEO - 1)] = value; }
static void held_word(void* context, uword at, u16 value) { AOT_M16(held_video + (at & (HELD_VIDEO - 2))) = value; }
static void held_long(void* context, uword at, u32 value) { AOT_M32(held_video + (at & (HELD_VIDEO - 4))) = value; }

static Pages run_held(int slice, int interrupt) {
	const u32 part[] = {HELD_PAGE + held_up, HELD_TABLE + held_up, HELD_LATER, HELD_OTHER};
	start();
	memset(held_video, 0, sizeof held_video);
	for (u32 i = 0; i < 4; i++)
		for (u32 at = 0; at < 1024; at += 4) AOT_M32(memory + part[i] + at) = (at + 1) * 0x9e3779b9u * (i + 1);
	for (u32 page = 0; page < 1024; page++) AOT_M32(memory + PAGES + page * 4) = AOT_M32(memory + HELD_PAGES + page * 4) = page << 12 | 0x67;
	AOT_M32(memory + HELD_PAGES + (HELD_PAGE >> 12) * 4) = HELD_OTHER | 0x67;
	AOT_M32(memory + DIRECTORY) = PAGES | 0x67;
	AOT_M32(memory + HELD_DIRECTORY) = HELD_PAGES | 0x67;
	if (absent) AOT_M32(memory + absent->table + absent->page * 4) = 0;
	cpu->cr2 = 0;
	cpu->stop = CPU_RUNNING;
	cpu->cr3 = DIRECTORY;
	tlb_clear(cpu);
	const unsigned long from = (unsigned long)cpu->cycle;
	const u64 before = insns_interp, built = bart_rv_retired;
	Pages r = {0};
	bool finished = false;
	for (int i = 0; i < 2 * HELD_STEPS && !finished; i++) {
		const int left = interrupt - (int)((unsigned long)cpu->cycle - from);
		if (interrupt >= 0 && left <= 0 && saved_ip < 0) {
			r.raised = (u32)((unsigned long)cpu->cycle - from);
			cpu->intr = true;
		}
		cpui386_step(cpu, left > 0 && left < slice ? left : slice);
		finished = cpu->stop == CPU_HALTED || (cpu->next_ip == the->finish && (interrupt < 0 || saved_ip >= 0));
	}
	if (cpu->shutdown || !finished) fail("%s: the program stops at %x", the->name, cpu->ip);
	if (cpu->stop == CPU_HALTED) memcpy(r.frame, memory + cpu->gprx[4].r32, sizeof r.frame);
	r.frame[3] &= ~AF;
	r.entry = AOT_M32(memory + PAGES + (HELD_PAGE >> 12) * 4);
	r.cr2 = cpu->cr2;
	r.cr3 = cpu->cr3;
	refresh_flags(cpu);
	for (int i = 0; i < 8; i++) r.r[i] = cpu->gprx[i].r32;
	r.flags = cpu->flags & ~AF;
	r.memory = cle_crc32(cle_crc32(cle_crc32(cle_crc32(0, memory + HELD_PAGE + held_up, 1024), memory + HELD_LATER, 1024), memory + HELD_OTHER, 1024), held_video, sizeof held_video);
	r.instructions = (u32)((unsigned long)cpu->cycle - from);
	r.interpreted = (u32)(insns_interp - before);
	if (saved_ip >= 0) r.delivered = delivered - (u32)from;
	r.built = bart_rv_retired - built;
	return r;
}

static int check_gone(void) {
	static Pages want[sizeof gone / sizeof *gone][HELD_STEPS + 1];
	static bool ready;
	int bad = 0;
	for (absent = gone; absent < gone + sizeof gone / sizeof *gone; absent++) {
		Pages *const by = want[absent - gone];
		int slices = 0, interrupts = 0, faults = 0, places = 0, last = 0;
		u32 most = 0, seen[HELD_SIZE] = {0};
		for (int at = 0; at < HELD_STEPS; at++) {
			const Pages r = run_held(HELD_STEPS, at ? at : -1);
			if (!ready) by[r.raised] = r;
			else interrupts += !by[r.raised].instructions || memcmp(&r, &by[r.raised], offsetof(Pages, raised)) != 0;
			if (at && !r.raised) break;
			last = at;
			if (at && ready) note_lateness(r.raised, at);
			if (!r.cr2) continue;
			faults++;
			places += !seen[r.frame[1] - the->base]++;
			if (r.interpreted > most) most = r.interpreted;
		}
		for (int slice = 1; ready && slice <= HELD_LONGEST; slice++) {
			const Pages r = run_held(slice, -1);
			slices += memcmp(&r, by, offsetof(Pages, raised)) != 0;
		}
		if (!ready) continue;
		const bool right = !slices && !interrupts && faults && places && most <= HELD_ALONE && latest <= late_limit;
		printf("%s: %s, %d of %d slices differ, %d of %d interrupts differ, %d faults at %d places, at most %u of %u clocks late, at most %u interpreted\n", absent->name, right ? "ok" : "wrong", slices, HELD_LONGEST, interrupts, last, faults, places, latest, late_limit, most);
		bad += !right;
	}
	absent = NULL;
	ready = true;
	return bad;
}

static void translate_flat(char** argv) {
	char cle[32];
	snprintf(cle, sizeof cle, "%s.cle", the->file);
	write_flat();
	run(0, (char*[]){argv[1], "--format", "le", (char*)the->file, NULL});
	run(0, (char*[]){argv[2], cle, "-o", "p.ir", NULL});
	limit_lateness("p.ir");
	build_module((char*[]){argv[3], "--backend=direct", cle, "p.ir", "-o", "glue.bart", the->most, NULL});
	find_programs();
}

static void mark_built(void) {
	char line[1024];
	FILE *const in = open_file("p.ir", "rb"), *const out = open_file("marked.ir", "wb");
	while (fgets(line, sizeof line, in)) {
		fputs(line, out);
		if (!strncmp(line, "block ffff0000 ", 15)) fputs(the->marks, out);
	}
	fclose(in);
	if (fclose(out) || rename("marked.ir", "p.ir")) fail("cannot write p.ir");
}

static void translate_real(char** argv) {
	char cle[32];
	snprintf(cle, sizeof cle, "%s.cle", the->file);
	add_bytes(the->file, the->code, the->size);
	run(0, (char*[]){argv[1], (char*)the->file, NULL});
	run(0, (char*[]){argv[2], cle, "-o", "p.ir", NULL});
	mark_built();
	limit_lateness("p.ir");
	build_module((char*[]){argv[3], "--backend=direct", cle, "p.ir", "-o", "glue.bart", NULL});
	find_programs();
}

static void prepare_held(void) {
	CPU_CB* const cb = new_cpu();
	cb->iomem_read8 = held_read;
	cb->iomem_write8 = held_byte;
	cb->iomem_write16 = held_word;
	cb->iomem_write32 = held_long;
	protect();
	const u32 handler = the->base + HELD_HANDLER;
	AOT_M32(memory + GATES + FLAT_VECTOR * 8) = CODE << 16 | (handler & 0xffff);
	AOT_M32(memory + GATES + FLAT_VECTOR * 8 + 4) = (handler & 0xffff0000) | 0x8e00;
	AOT_M32(memory + GATES + HELD_FAULT * 8) = CODE << 16 | HELD_STOP;
	AOT_M32(memory + GATES + HELD_FAULT * 8 + 4) = 0x8e00;
	memory[HELD_STOP] = 0xf4;
}

static Pages held_want[HELD_STEPS];

static bool asked_held(void) {
	const Pages r = run_held(HELD_STEPS, LEAVE_ANYWHERE);
	u32 last = 0;
	for (int i = 0; i < HELD_STEPS; i++) {
		if (held_want[i].instructions && held_want[i].delivered == r.delivered) return !memcmp(&r, &held_want[i], offsetof(Pages, delivered));
		if (held_want[i].delivered > last) last = held_want[i].delivered;
	}
	return r.delivered > last;
}

static int check_held(char** argv, bool open) {
	Pages* const want = held_want;
	static struct Case with_open;
	the = &holding;
	if (open) {
		held_up = HELD_UP;
		memcpy(held_open, held_bytes, HELD_SIZE);
		AOT_M32(held_open + 1) += HELD_UP;
		AOT_M32(held_open + 6) += HELD_UP;
		AOT_M32(held_open + HELD_STORE) = HELD_PAGE + HELD_UP + 512;
		with_open = holding;
		with_open.name = "a loop in the open range";
		with_open.code = held_open;
		the = &with_open;
	}
	enter_work();
	prepare_held();
	if (open) cpu->cr0 = 1;
	const Pages plain = run_held(1, -1);
	if (!open) check_gone();
	int last = 0, other = 0;
	for (u32 at = 0; at < HELD_STEPS; at++) {
		const Pages r = run_held(HELD_STEPS, (int)at);
		if (r.raised >= plain.instructions - HELD_WARM) break;
		want[r.raised] = r;
		last = (int)r.raised;
		other += r.memory != plain.memory || memcmp(r.r, plain.r, sizeof r.r);
	}
	if (bart_calls) fail("the reference runs translated");
	translate_flat(argv);
	Pages now;
	for (int i = 0; i < 64 && !bart_calls; i++) run_held(HELD_STEPS, -1);
	for (int i = 0; i < HELD_WARM; i++) now = run_held((int)plain.instructions, -1);
	int slices = 0, interrupts = 0, unknown = 0;
	for (int slice = 1; slice <= HELD_LONGEST; slice++) {
		const Pages r = run_held(slice, -1);
		slices += memcmp(&r, &plain, offsetof(Pages, raised)) != 0;
	}
	for (int at = 1; at < last; at++) {
		const Pages r = run_held(HELD_STEPS, at);
		note_lateness(r.raised, at);
		if (r.raised > (u32)last) continue;
		unknown += !want[r.raised].instructions;
		interrupts += memcmp(&r, &want[r.raised], offsetof(Pages, raised)) != 0;
	}
	const bool right = !memcmp(&now, &plain, offsetof(Pages, raised)) && !slices && !interrupts && !unknown && last && (other || open) && latest <= late_limit;
	printf("%s, stopped anywhere: %s, %d of %d slices differ, %d of %d interrupts differ, %d unknown, %d of them change the result, at most %u of %u clocks late, %u interpreted\n", the->name, right ? "ok" : "wrong", slices, HELD_LONGEST, interrupts, last, unknown, other, latest, late_limit, now.interpreted);
	const int asked = asked_anywhere(the->name, asked_held, now.built, 23);
	const bool short_enough = now.built <= (open ? HELD_OPEN_MOST : HELD_MOST) && now.interpreted <= HELD_AWAY;
	printf("%s: %s, %llu RISC-V instructions for %d passes\n", the->name, short_enough ? "ok" : "wrong", now.built, HELD_PASSES);
	return !right || !short_enough || asked || (!open && check_gone());
}


enum { MOVED_FROM = 0x120, MOVED_TO = 0x1a0, MOVED_LOAD = 0x130, MOVED_STORE = 0x131, MOVED_ENTRY = PAGES + 4 * MOVED_LOAD, MOVED_ELSEWHERE = 0x7f000, MOVED_STEPS = 2200, MOVED_WARM = 8, MOVED_TARGET = HELD_HANDLER + 3, MOVED_VALUE = HELD_HANDLER + 7, MOVED_ROOT = HELD_HANDLER + 16 };

static const u8 paged_bytes[HELD_SIZE] = {
	0xbe, 0x00, 0x00, 0x13, 0x00, 0xbf, 0x00, 0x10, 0x13, 0x00, 0x31, 0xc0, 0x31, 0xed, 0xb9, 0xc8, 0x00, 0x00, 0x00,
	0x03, 0x06, 0x03, 0x6f, 0x08, 0x89, 0x07, 0x33, 0x6e, 0x04, 0xff, 0x46, 0x08, 0x83, 0xc6, 0x04, 0x83, 0xc7, 0x04, 0x49, 0x75, 0xea,
	[0x29] = 0xeb, 0x3d, [HELD_FINISH] = 0xeb, 0xfe, [HELD_POINTER] = HELD_HANDLER, [HELD_HANDLER] = 0x57, 0xc7, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x0f, 0x20, 0xdf, 0x81, 0xf7, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x22, 0xdf, 0x5f, 0xcf,
};

static const struct MovedCase {
	const char *name, *file;
	u32 at, value, root;
	bool alias, fault;
} moved_cases[] = {
	{"a page table entry that an interrupt rewrites in moved memory", "entry.386", MOVED_ENTRY, HELD_LATER | 0x67, 0},
	{"another page directory that an interrupt loads over moved memory", "root.386", MOVED_ELSEWHERE, 0, DIRECTORY ^ HELD_DIRECTORY},
	{"a moved page that an interrupt takes away", "gone.386", MOVED_ENTRY, 0, 0, .fault = true},
	{"a moved page that an interrupt makes read only", "fixed.386", MOVED_ENTRY, (MOVED_FROM + MOVED_TO - 1 - MOVED_LOAD) << 12 | 0x65, 0, .fault = true},
	{"a moved page at two addresses", "twice.386", MOVED_ELSEWHERE, 0, 0, .alias = true},
}, *moved_case;

static u32 moved_frame(u32 page) {
	if (moved_case->alias && page == MOVED_LOAD) page = MOVED_STORE;
	return page - MOVED_FROM < MOVED_TO - MOVED_FROM ? MOVED_FROM + MOVED_TO - 1 - page : page;
}

static u8* guest_page(u32 page) { return memory + cpui386_host(page << 12); }

static bool moved_open(void) {
	const u32 page = MOVED_STORE << 12;
	return bart_moved && page - program_open_ram.lo < program_open_ram.bytes && program_open_ram.at + page == (uintptr_t)guest_page(moved_frame(MOVED_STORE));
}

static Pages run_moved(int slice, int interrupt) {
	const u32 part[] = {moved_frame(MOVED_LOAD), moved_frame(MOVED_STORE), HELD_LATER >> 12, HELD_OTHER >> 12};
	start();
	for (u32 i = 0; i < 4; i++)
		for (u32 at = 0; at < 4096; at += 4) AOT_M32(guest_page(part[i]) + at) = (at + 1) * 0x9e3779b9u * (part[i] + 1);
	for (u32 page = 0; page < 1024; page++) AOT_M32(memory + PAGES + page * 4) = AOT_M32(memory + HELD_PAGES + page * 4) = moved_frame(page) << 12 | 0x67;
	AOT_M32(memory + HELD_PAGES + MOVED_LOAD * 4) = HELD_OTHER | 0x67;
	AOT_M32(memory + DIRECTORY) = PAGES | 0x67;
	AOT_M32(memory + HELD_DIRECTORY) = HELD_PAGES | 0x67;
	bart_note_write(PAGES, 4096);
	cpu->cr0 |= CR0_WP;
	cpu->cr2 = 0;
	cpu->stop = CPU_RUNNING;
	cpu->cr3 = DIRECTORY;
	tlb_clear(cpu);
	const unsigned long from = (unsigned long)cpu->cycle;
	const u64 before = insns_interp, built = bart_rv_retired;
	Pages r = {0};
	bool finished = false;
	for (int i = 0; i < 2 * MOVED_STEPS && !finished; i++) {
		const int left = interrupt - (int)((unsigned long)cpu->cycle - from);
		if (interrupt >= 0 && left <= 0 && saved_ip < 0) {
			r.raised = (u32)((unsigned long)cpu->cycle - from);
			cpu->intr = true;
		}
		program_map.rest = 0;
		cpui386_step(cpu, left > 0 && left < slice ? left : slice);
		finished = cpu->stop == CPU_HALTED || (cpu->next_ip == the->finish && (interrupt < 0 || saved_ip >= 0));
	}
	if (cpu->shutdown || !finished) fail("%s: the program stops at %x", the->name, cpu->ip);
	if (cpu->stop == CPU_HALTED) memcpy(r.frame, memory + cpu->gprx[4].r32, sizeof r.frame);
	r.frame[3] &= ~AF;
	r.entry = cle_crc32(0, memory + PAGES, 4096);
	r.cr2 = cpu->cr2;
	r.cr3 = cpu->cr3;
	refresh_flags(cpu);
	for (int i = 0; i < 8; i++) r.r[i] = cpu->gprx[i].r32;
	r.flags = cpu->flags & ~AF;
	for (u32 i = 0; i < 4; i++) r.memory = cle_crc32(r.memory, guest_page(part[i]), 4096);
	r.instructions = (u32)((unsigned long)cpu->cycle - from);
	r.interpreted = (u32)(insns_interp - before);
	if (saved_ip >= 0) r.delivered = delivered - (u32)from;
	r.built = bart_rv_retired - built;
	return r;
}

static Pages moved_want[MOVED_STEPS];

static bool asked_moved(void) {
	const Pages r = run_moved(MOVED_STEPS, LEAVE_ANYWHERE);
	u32 last = 0;
	for (int i = 0; i < MOVED_STEPS; i++) {
		if (moved_want[i].instructions && moved_want[i].delivered == r.delivered) return !memcmp(&r, &moved_want[i], offsetof(Pages, delivered));
		if (moved_want[i].delivered > last) last = moved_want[i].delivered;
	}
	return r.delivered > last;
}

static int check_moved(char** argv, const struct MovedCase* with) {
	static u8 code[HELD_SIZE];
	static struct Case one;
	moved_case = with;
	memcpy(code, paged_bytes, HELD_SIZE);
	AOT_M32(code + MOVED_TARGET) = with->at;
	AOT_M32(code + MOVED_VALUE) = with->value;
	AOT_M32(code + MOVED_ROOT) = with->root;
	one = holding;
	one.name = with->name;
	one.file = with->file;
	one.code = code;
	the = &one;
	enter_work();
	prepare_held();
	const Pages plain = run_moved(1, -1);
	int last = 0, other = 0, faults = 0;
	for (u32 at = 0; at < MOVED_STEPS; at++) {
		const Pages r = run_moved(MOVED_STEPS, (int)at);
		if (r.raised >= plain.instructions - HELD_WARM) break;
		moved_want[r.raised] = r;
		last = (int)r.raised;
		other += r.memory != plain.memory || memcmp(r.r, plain.r, sizeof r.r);
		faults += r.cr2 != 0;
	}
	if (bart_calls) fail("the reference runs translated");
	translate_flat(argv);
	Pages now;
	for (int i = 0; i < 64 && !bart_calls; i++) run_moved(MOVED_STEPS, -1);
	for (int i = 0; i < MOVED_WARM; i++) now = run_moved((int)plain.instructions, -1);
	bool open = moved_open();
	int slices = 0, interrupts = 0, unknown = 0, second = 0;
	for (int slice = 1; slice <= HELD_LONGEST; slice++) {
		const Pages r = run_moved(slice, -1);
		slices += memcmp(&r, &plain, offsetof(Pages, raised)) != 0;
	}
	for (int at = 1; at < last; at++) {
		const Pages r = run_moved(MOVED_STEPS, at);
		note_lateness(r.raised, at);
		if (r.raised > (u32)last) continue;
		unknown += !moved_want[r.raised].instructions;
		interrupts += memcmp(&r, &moved_want[r.raised], offsetof(Pages, raised)) != 0;
	}
	const int asked = asked_anywhere(the->name, asked_moved, now.built, 23);
	for (u32 page = MOVED_FROM; page < MOVED_TO; page++) memset(guest_page(page), (int)page, 4096);
	cpui386_reset(cpu);
	for (u32 page = MOVED_FROM; page < MOVED_TO; page++)
		for (u32 at = 0; at < 4096; at++) second += memory[(page << 12) + at] != (u8)page;
	protect();
	for (int i = 0; i < MOVED_WARM; i++) now = run_moved((int)plain.instructions, -1);
	second += memcmp(&now, &plain, offsetof(Pages, raised)) != 0;
	open &= moved_open();
	const bool right = open && !slices && !interrupts && !unknown && !second && last && (other || with->alias) && !with->fault == !faults && latest <= late_limit;
	printf("%s: %s, memory %s, %d of %d slices differ, %d of %d interrupts differ, %d unknown, %d of them change the result, %d fault, %d wrong after a reset, at most %u of %u clocks late\n", the->name, right ? "ok" : "wrong", open ? "in place" : "not in place", slices, HELD_LONGEST, interrupts, last, unknown, other, faults, second, latest, late_limit);
	return !right || asked;
}

static int check_shifts(char** argv) {
	the = &shifts;
	enter_work();
	new_cpu();
	const Result want = run_program(SLICE, -1);
	if (bart_calls) fail("the reference runs translated");
	translate_real(argv);
	Result r = want;
	for (int i = 0; i < 64 && (r.interpreted || !bart_calls); i++) r = run_program(SLICE, -1);
	const bool good = !r.interpreted && same(&r, &want);
	printf("%s: %s, %x translated, %x interpreted\n", the->name, good ? "ok" : "wrong", r.r[7], want.r[7]);
	return !good;
}

static u32 ask_segment(u32 clocks, bool* runs) {
	const u32 before = bart_checks;
	cpu->cycle += clocks;
	set_seg(cpu, SEG_CS, WINDOWS_CODE);
	cpu->next_ip = 0;
	*runs = program_by_selector(cpu);
	return bart_checks - before;
}

static int remembered_segment(char** argv) {
	enum { TIMES = 12, ELSEWHERE = 0x4000, LATER = PROGRAM_AGAIN + 2 };
	the = &shortened;
	enter_work();
	write_shortened(WINDOWS_SIZE);
	run(0, (char*[]){argv[1], (char*)the->file, "-o", "p.cle", NULL});
	run(0, (char*[]){argv[2], "p.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "p.cle", "p.ir", "-o", "glue.bart", NULL});
	new_cpu();
	protect();
	find_programs();
	DosProgram* c = programs;
	const ProgramSelector* const k = program_selector_of(WINDOWS_CODE, false);
	bool runs, ran = false;
	u32 empty = 0, waiting = 0;
	memset(memory + the->base, 0, the->size);
	ask_segment(0, &runs);
	for (int i = 0; i < TIMES; i++) empty += ask_segment(2 * PROGRAM_AGAIN / 3, &runs), ran |= runs;
	memcpy(memory + the->base, the->code, the->size);
	c->tried = (u32)cpu->cycle | 1;
	c->wait = 1 << 30;
	ask_segment(LATER, &runs);
	ran |= runs;
	const bool filled = k->owner == c;
	for (int i = 0; i < TIMES; i++) waiting += ask_segment(LATER, &runs), ran |= runs;
	memset(memory + the->base, 0, the->size);
	ask_segment(LATER, &runs);
	const bool emptied = !runs && !k->owner;
	memcpy(memory + the->base, the->code, the->size);
	c->tried = 0;
	ask_segment(LATER, &runs);
	for (int i = 0; i < LEAVE_WARM; i++) run_program(SLICE, -1);
	c = programs;
	ask_segment(PROGRAM_WAIT, &runs);
	const bool loaded = runs && k->slot == c->slot;
	memcpy(memory + the->base + ELSEWHERE, the->code, the->size);
	memset(memory + the->base, 0, the->size);
	descriptor(WINDOWS_CODE & ~7, ((the->base + ELSEWHERE) & 0xffff) << 16 | (WINDOWS_SIZE - 1), (the->base + ELSEWHERE) >> 16 | 0xfb00);
	ask_segment(0, &runs);
	const bool moved = runs && program->lo == the->base + ELSEWHERE;
	program_release(c->slot);
	c->tried = (u32)cpu->cycle | 1;
	ask_segment(0, &runs);
	const bool freed = !runs && k->owner == c;
	program_drop(c);
	ask_segment(LATER, &runs);
	const bool gone = !runs && !k->owner && !programs;
	const bool good = !ran && !empty && filled && waiting == TIMES && emptied && loaded && moved && freed && gone;
	printf("a segment whose owner is remembered: %s, %u checks while empty, %u for %d asks while it waits, filled %d, emptied %d, loaded %d, moved %d, freed %d, file gone %d\n", good ? "ok" : "wrong", empty, waiting, TIMES, filled, emptied, loaded, moved, freed, gone);
	return !good;
}

static int beside_zeros(char** argv) {
	enum { AFTER = 0x240, SIZE = 0x243 };
	static const u8 start[] = {0xe8, 0xfd, 0x01, 0xe8, 0x3a, 0x02, 0xc3}, after[] = {0x31, 0xc0, 0xc3};
	u8 zeros[SIZE] = {0};
	the = &shifts;
	enter_work();
	memcpy(zeros, start, sizeof start);
	memcpy(zeros + AFTER, after, sizeof after);
	add_bytes("a.com", zeros, SIZE);
	run(0, (char*[]){argv[1], "a.com", NULL});
	run(0, (char*[]){argv[2], "a.com.cle", "-o", "a.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "a.com.cle", "a.ir", "-o", "a.bart", NULL});
	new_cpu();
	const Result want = run_program(SLICE, -1);
	translate_real(argv);
	const DosProgram* other = programs;
	while (other && strcmp(other->path, "./a.bart")) other = other->next;
	Result r = want;
	for (int i = 0; i < 64 && (r.interpreted || !bart_calls); i++) r = run_program(SLICE, -1);
	const bool good = other && !other->slot && !other->met && !r.interpreted && same(&r, &want);
	printf("a program beside one with a sign of zeros: %s, %u interpreted, the other one is %s\n", good ? "ok" : "wrong", r.interpreted, !other ? "not known" : other->slot ? "loaded" : other->met ? "met" : "left alone");
	return !good;
}

static int check_fused(char** argv) {
	enum { CLOCKS = 3 + 4 * 5 };
	the = &fused;
	enter_work();
	memset(held_video, 0, sizeof held_video);
	new_cpu()->iomem_read8 = held_read;
	const Result want = run_program(1, -1);
	if (bart_calls) fail("the reference runs translated");
	translate_real(argv);
	Result r = want;
	for (int i = 0; i < 64 && (r.interpreted || !bart_calls); i++) r = run_program(CLOCKS, -1);
	const bool good = !r.interpreted && same(&r, &want) && want.instructions == CLOCKS && r.instructions == CLOCKS;
	printf("%s: %s, %u clocks, %u with the interpreter alone, %d instructions, %u interpreted\n", the->name, good ? "ok" : "wrong", r.instructions, want.instructions, CLOCKS, r.interpreted);
	return !good;
}

typedef struct {
	u32 r[8], flags;
	u64 picture, card;
	u32 stale;
	u32 raised, instructions, delivered;
	u64 built;
} Drawn;

static u64 sum_up(const void* from, u32 bytes) {
	const u64* const word = from;
	u64 sum = bytes;
	for (u32 i = 0; i < bytes / sizeof *word; i++) sum = (sum ^ word[i]) * 0x9e3779b97f4a7c15u, sum ^= sum >> 29;
	return sum;
}

static Drawn run_draw(int slice, int interrupt, u32 event) {
	static const u16 set[][2] = {{0x3c4, 0x0604}, {0x3c4, 0x0202}, {0x3ce, 0x0000}, {0x3ce, 0x0001}, {0x3ce, 0x0003}, {0x3ce, 0x0004}, {0x3ce, 0x0005}, {0x3ce, 0x0506}, {0x3ce, 0xff08}};
	start();
	for (u32 i = 0; i < sizeof set / sizeof *set; i++) video_out_word(NULL, set[i][0], set[i][1]);
	VgaWindow* const w = vga_window(shown);
	w->latch = 0x44332211;
	memset(w->marks, 0, sizeof w->marks);
	memset(memory + RAM, 0x5a, VIDEO_BYTES);
	memset(memory + 0x9f000, 0, 0x1000);
	for (u32 at = 0; at < 256; at++) memory[DRAW_TEXTURE + at] = (u8)(at * 0x95 >> 2);
	AOT_M32(memory + DRAW_EVENT) = event >> 16;
	AOT_M32(memory + DRAW_EVENT + 4) = event & 0xffff;
	const unsigned long from = (unsigned long)cpu->cycle;
	const u64 built = bart_rv_retired;
	Drawn r = {0};
	bool finished = false;
	for (int i = 0; i < 2 * DRAW_STEPS && !finished; i++) {
		const int left = interrupt - (int)((unsigned long)cpu->cycle - from);
		if (interrupt >= 0 && left <= 0 && saved_ip < 0 && !cpu->intr) {
			r.raised = (u32)((unsigned long)cpu->cycle - from);
			cpu->intr = true;
		}
		cpui386_step(cpu, left > 0 && left < slice ? left : slice);
		finished = cpu->next_ip == the->finish && (interrupt < 0 || saved_ip >= 0);
	}
	if (cpu->shutdown || !finished) fail("%s: the program stops at %x", the->name, cpu->ip);
	refresh_flags(cpu);
	for (int i = 0; i < 8; i++) r.r[i] = cpu->gprx[i].r32;
	r.flags = cpu->flags & ~AF;
	r.picture = sum_up(memory + RAM, VIDEO_BYTES) ^ sum_up(memory + 0x9f000, 0x1000);
	r.card = sum_up(w, offsetof(VgaWindow, marks) & ~7u);
	for (u32 cell = 0; cell < VIDEO_BYTES / 4; cell++) r.stale += AOT_M32(memory + RAM + cell * 4) != 0x5a5a5a5a && !w->marks[cell >> BARTFILE_WINDOW_PIECE];
	r.instructions = (u32)((unsigned long)cpu->cycle - from);
	if (saved_ip >= 0) r.delivered = delivered - (u32)from;
	r.built = bart_rv_retired - built;
	return r;
}

extern u32 (*probe_port_read)(void* vga, u32 port);
u32 device_port_read(VGAState* vga, u32 port);

typedef struct {
	u32 r[8], flags;
	u64 card;
	u32 faults, raised, instructions, calls, delivered;
	u64 built;
} Polled;

static GuestClock status_clock;
static u64 status_base;
static unsigned long status_from;
static u32 status_calls;

static u64 status_now(void* o) { return status_base + ((unsigned long)cpu->cycle - status_from) * 20000ull; }

static u32 status_read(void* vga, u32 port) {
	status_calls += port == BARTFILE_STATUS_PORT;
	return device_port_read(vga, port);
}

static u8 status_in(void* o, int port) { return status_read(shown, port); }
static void status_write(void* vga, u32 port, u32 value) {
	status_calls += port == BARTFILE_SEQUENCER_PORT + 1;
	device_port_write(vga, port, value);
}

static void status_out(void* o, int port, u8 v) { status_write(shown, port, v); }

static Polled run_status(int slice, int interrupt, u32 event) {
	if (the->flat) protect();
	start();
	if (the->flat) {
		memcpy(memory + DENY_HANDLER, deny_handler, sizeof deny_handler);
		memcpy(memory + DENY_FAULT, deny_fault, sizeof deny_fault);
		AOT_M32(memory + DENY_LOG) = 0;
		for (int i = 0; i < 2; i++) {
			const u32 no = i ? 13 : FLAT_VECTOR, to = i ? DENY_FAULT : DENY_HANDLER;
			AOT_M32(memory + GATES + no * 8) = SYSTEM_CODE << 16 | (to & 0xffff);
			AOT_M32(memory + GATES + no * 8 + 4) = (to & 0xffff0000) | 0x8e00;
		}
	} else {
		AOT_M32(memory + REAL_VECTOR * 4) = the->segment << 16 | (0x100 + STATUS_HANDLER);
		AOT_M16(memory + STATUS_EVENT) = event >> 16;
		memory[STATUS_EVENT + 2] = (u8)event;
	}
	device_port_write(shown, BARTFILE_SEQUENCER_PORT, BARTFILE_SEQUENCER_MASK);
	device_port_write(shown, BARTFILE_SEQUENCER_PORT + 1, 15);
	VgaWindow* const w = vga_window(shown);
	device_port_write(shown, 0x3c2, 0x63);
	w->flip_flop = 0;
	device_port_write(shown, 0x3c0, 0x20);
	w->flip_flop = 0;
	w->status = 0;
	status_base += 6666000ull * 8333;
	const unsigned long from = status_from = (unsigned long)cpu->cycle;
	const u64 built = bart_rv_retired;
	status_calls = 0;
	Polled r = {0};
	bool finished = false;
	for (int i = 0; i < 2 * STATUS_STEPS && !finished; i++) {
		const int left = interrupt - (int)((unsigned long)cpu->cycle - from);
		if (interrupt >= 0 && left <= 0 && saved_ip < 0 && !cpu->intr) {
			r.raised = (u32)((unsigned long)cpu->cycle - from);
			cpu->intr = true;
		}
		clock_release(&status_clock);
		cpui386_step(cpu, left > 0 && left < slice ? left : slice);
		finished = cpu->next_ip == the->finish && (interrupt < 0 || saved_ip >= 0);
	}
	if (cpu->shutdown || !finished) fail("%s: the program stops at %x", the->name, cpu->ip);
	refresh_flags(cpu);
	clock_release(&status_clock);
	w->hold.from = 0;
	for (int i = 0; i < 8; i++) r.r[i] = cpu->gprx[i].r32;
	r.flags = cpu->flags & ~AF;
	r.card = sum_up(w, sizeof *w & ~7u);
	r.faults = the->flat ? AOT_M32(memory + DENY_LOG) : 0;
	r.instructions = (u32)((unsigned long)cpu->cycle - from);
	r.calls = status_calls;
	if (saved_ip >= 0) r.delivered = delivered - (u32)from;
	r.built = bart_rv_retired - built;
	return r;
}

enum { STATUS_EVENTS = 4 };
static const u32 status_event[STATUS_EVENTS] = {0x3c20062, 0x3c20063, 0x3c00025, 0x3c80000};
static Polled status_plain, status_want[STATUS_EVENTS][STATUS_STEPS];

static bool asked_status(void) {
	static u32 turn;
	const u32 event = the->flat ? 0 : turn++ % STATUS_EVENTS;
	const Polled r = run_status(STATUS_STEPS, LEAVE_ANYWHERE, status_event[event]);
	const Polled* const want = status_want[event];
	u32 last = 0;
	for (int i = 0; i < STATUS_STEPS; i++) {
		if (want[i].instructions && want[i].delivered == r.delivered) return !memcmp(&r, &want[i], offsetof(Polled, raised));
		if (want[i].delivered > last) last = want[i].delivered;
	}
	return r.delivered > last && r.r[3] == status_plain.r[3];
}

static int check_status(char** argv, const struct Case* polled) {
	const u32* const event = status_event;
	Polled(*const want)[STATUS_STEPS] = status_want;
	const int events = polled->flat ? 1 : STATUS_EVENTS;
	the = polled;
	enter_work();
	CPU_CB* const cb = new_cpu();
	cb->io_read8 = status_in;
	cb->io_write8 = status_out;
	status_clock = (GuestClock){.counter = &cpu->cycle, .ticks_per_ms = 50, .sample = status_now};
	shown = vga_init(calloc(1, VIDEO_BYTES), VIDEO_BYTES, calloc(1, 1 << 20), 800, 480, &status_clock, NULL, NULL);
	probe_vga = shown;
	probe_window = vga_window(shown);
	probe_port_read = status_read;
	probe_port_write = status_write;
	const Polled plain = status_plain = run_status(1, -1, 0);
	int last = 0, other = 0;
	for (int e = 0; e < events; e++)
		for (int at = 0; at < STATUS_STEPS; at++) {
			const Polled r = run_status(STATUS_STEPS, at, event[e]);
			if (r.raised >= plain.instructions) break;
			want[e][r.raised] = r;
			if (r.raised + STATUS_WARM >= plain.instructions) continue;
			last = (int)r.raised;
			other += r.faults || r.r[3] != plain.r[3] || r.card != plain.card;
		}
	if (bart_calls) fail("the reference runs translated");
	if (the->flat) translate_flat(argv);
	else {
		add_bytes(the->file, the->code, the->size);
		run(0, (char*[]){argv[1], "status.com", NULL});
		run(0, (char*[]){argv[2], "status.com.cle", "-o", "p.ir", NULL});
		limit_lateness("p.ir");
		build_module((char*[]){argv[3], "--backend=direct", "status.com.cle", "p.ir", "-o", "status.bart", NULL});
		find_programs();
	}
	Polled now;
	for (int i = 0; i < 64 && !bart_calls; i++) run_status(STATUS_STEPS, -1, 0);
	for (int i = 0; i < STATUS_WARM; i++) now = run_status((int)plain.instructions, -1, 0);
	int slices = 0, interrupts = 0, unknown = 0, tried = 0;
	for (int slice = 1; slice <= STATUS_SLICES; slice++) {
		const Polled r = run_status(slice, -1, 0);
		slices += memcmp(&r, &plain, offsetof(Polled, raised)) != 0;
	}
	for (int e = 0; e < events; e++)
		for (int at = 1; at < last; at++) {
			const Polled r = run_status(STATUS_STEPS, at, event[e]);
			note_lateness(r.raised, at);
			if (r.raised > (u32)last) continue;
			tried++;
			unknown += !want[e][r.raised].instructions;
			interrupts += memcmp(&r, &want[e][r.raised], offsetof(Polled, raised)) != 0;
		}
	const bool right = !memcmp(&now, &plain, offsetof(Polled, raised)) && !slices && !interrupts && !unknown && last && other && latest <= late_limit;
	printf("%s: %s, %d of %d slices differ, %d of %d interrupts differ, %d unknown, %d of them change the result, at most %u of %u clocks late\n", the->name, right ? "ok" : "wrong", slices, STATUS_SLICES, interrupts, tried, unknown, other, latest, late_limit);
	const int asked = asked_anywhere(the->name, asked_status, now.built, 23);
	const bool short_enough = now.calls <= (the->flat ? DENY_CALLS : STATUS_CALLS) && now.built <= (the->flat ? DENY_MOST : STATUS_MOST);
	printf("%s: %s, %u of %u accesses ask the card, %llu RISC-V instructions for %u x86 instructions\n", the->name, short_enough ? "ok" : "wrong", now.calls, plain.calls, now.built, now.instructions);
	return !right || !short_enough || asked;
}

enum { DRAW_EVENTS = 14 };
static const u32 draw_event[DRAW_EVENTS] = {0x3c40f02, 0x3c40402, 0x3c40002, 0x3c40e04, 0x3ce0105, 0x3ce0205, 0x3ce0305, 0x3ce1005, 0x3ce0d06, 0x3ce0406, 0x3ce0f08, 0x3ce0f01, 0x3ce1803, 0x3ce0303};
static Drawn draw_plain, draw_want[DRAW_EVENTS][DRAW_STEPS];
static int draw_first;

static bool asked_drawing(void) {
	static u32 turn;
	const u32 event = (turn++ * 2 + draw_first) % DRAW_EVENTS;
	const Drawn r = run_draw(DRAW_STEPS, LEAVE_ANYWHERE, draw_event[event]);
	const Drawn* const want = draw_want[event];
	u32 last = 0;
	for (int i = 0; i < DRAW_STEPS; i++) {
		if (want[i].instructions && want[i].delivered == r.delivered) return !memcmp(&r, &want[i], offsetof(Drawn, raised));
		if (want[i].delivered > last) last = want[i].delivered;
	}
	return r.delivered > last && r.picture == draw_plain.picture && !memcmp(r.r, draw_plain.r, sizeof r.r);
}

static int check_draw(char** argv, const struct Case* drawn, int first) {
	enum { EVENTS = DRAW_EVENTS };
	const u32* const event = draw_event;
	Drawn(*const want)[DRAW_STEPS] = draw_want;
	draw_first = first;
	the = drawn;
	enter_work();
	CPU_CB* const cb = new_cpu();
	cb->io_write8 = video_out;
	cb->io_write16 = video_out_word;
	cb->iomem_read8 = video_read;
	cb->iomem_write8 = video_byte;
	cb->iomem_write16 = video_word;
	if (the->flat) protect();
	const u32 handler = the->base + DRAW_HANDLER;
	if (the->flat) {
		AOT_M32(memory + GATES + FLAT_VECTOR * 8) = CODE << 16 | (handler & 0xffff);
		AOT_M32(memory + GATES + FLAT_VECTOR * 8 + 4) = (handler & 0xffff0000) | 0x8e00;
		cpu->cr0 = 1;
	}
	tlb_clear(cpu);
	shown = video_card(memory + RAM);
	probe_vga = shown;
	probe_window = vga_window(shown);
	probe_port_write = video_port;
	const Drawn plain = draw_plain = run_draw(1, -1, 0);
	int last = 0, other = 0;
	for (int e = first; e < EVENTS; e += 2)
		for (int at = 0; at < DRAW_STEPS; at++) {
			const Drawn r = run_draw(DRAW_STEPS, at, event[e]);
			if (r.raised + DRAW_WARM >= plain.instructions) break;
			want[e][r.raised] = r;
			last = (int)r.raised;
			other += r.picture != plain.picture;
		}
	if (bart_calls) fail("the reference runs translated");
	(the->flat ? translate_flat : translate_real)(argv);
	Drawn now;
	for (int i = 0; i < 64 && !bart_calls; i++) run_draw(DRAW_STEPS, -1, 0);
	for (int i = 0; i < DRAW_WARM; i++) now = run_draw((int)plain.instructions, -1, 0);
	int slices = 0, interrupts = 0, unknown = 0, tried = 0;
	for (int slice = 1; slice <= DRAW_SLICES; slice++) {
		const Drawn r = run_draw(slice, -1, 0);
		slices += memcmp(&r, &plain, offsetof(Drawn, raised)) != 0;
	}
	for (int e = first; e < EVENTS; e += 2)
		for (int at = 1; at < last; at++) {
			const Drawn r = run_draw(DRAW_STEPS, at, event[e]);
			note_lateness(r.raised, at);
			if (r.raised > (u32)last) continue;
			tried++;
			unknown += !want[e][r.raised].instructions;
			interrupts += memcmp(&r, &want[e][r.raised], offsetof(Drawn, raised)) != 0;
		}
	const bool right = !memcmp(&now, &plain, offsetof(Drawn, raised)) && !plain.stale && !slices && !interrupts && !unknown && last && other && latest <= late_limit;
	printf("%s: %s, %d of %d slices differ, %d of %d interrupts differ, %d unknown, %d of them change the picture, at most %u of %u clocks late\n", the->name, right ? "ok" : "wrong", slices, DRAW_SLICES, interrupts, tried, unknown, other, latest, late_limit);
	const int asked = asked_anywhere(the->name, asked_drawing, now.built, 7);
	const bool short_enough = now.built <= DRAW_MOST;
	printf("%s: %s, %llu RISC-V instructions for %u x86 instructions\n", the->name, short_enough ? "ok" : "wrong", now.built, now.instructions);
	return !right || !short_enough || asked;
}

static u32 card_served;

static void card_out(void* context, int port, u8 value) {
	if (!card_served && (u32)cpu->cycle - probe_clock.start >= probe_clock.limit) {
		card_served = (u32)cpu->cycle - probe_clock.start;
		probe_clock.limit = UINT32_MAX;
		cpui386_reschedule(cpu, TIMER_EVENT);
	}
	video_port(shown, port, value);
}

static u32 step_with_card(int due, int slice) {
	start();
	card_served = 0;
	probe_clock.start = (u32)cpu->cycle;
	probe_clock.limit = (u32)due;
	cpui386_step(cpu, slice);
	probe_clock.limit = UINT32_MAX;
	return (u32)cpu->cycle - probe_clock.start;
}

static int check_card(char** argv) {
	enum { WARM = 64, FIRST = 100, LAST = 400, LATE = 64 };
	static u32 want[LAST][LATE], ended[LAST][LATE];
	the = &card_port;
	enter_work();
	CPU_CB* const cb = new_cpu();
	cb->io_write8 = card_out;
	shown = video_card(memory + RAM);
	probe_vga = shown;
	probe_window = vga_window(shown);
	probe_port_write = video_port;
	for (int due = FIRST; due < LAST; due++)
		for (int late = 0; late < LATE; late++) {
			ended[due][late] = step_with_card(due, due + late);
			want[due][late] = card_served;
		}
	if (bart_calls) fail("the reference runs translated");
	add_bytes(the->file, the->code, the->size);
	run(0, (char*[]){argv[1], "card.com", NULL});
	run(0, (char*[]){argv[2], "card.com.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "card.com.cle", "p.ir", "-o", "card.bart", NULL});
	cpu->cycle = 0x90000000;
	program_read_cycles = 0;
	program_scan();
	for (int i = 0; i < 1 << 16 && bart_calls < WARM; i++) step_with_card(INT32_MAX, SLICE);
	const u32 calls = bart_calls;
	u32 differ = 0, served = 0, late = 0;
	for (int due = FIRST; due < LAST; due++) {
		const u32 end = step_with_card(due, due);
		differ += end - due >= LATE || card_served != want[due][end - due] || end != ended[due][end - due];
		served += card_served != 0;
		late += end > (u32)due;
	}
	const bool good = bart_calls >= calls + LAST - FIRST && late && served && !differ;
	printf("%s: %s, %u of %d differ, %u steps end late, %u reach the card, %u entries\n", the->name, good ? "ok" : "wrong", differ, LAST - FIRST, late, served, bart_calls - calls);
	return !good;
}

static int check_stack(char** argv, const struct Case* one) {
	the = one;
	enter_work();
	new_cpu();
	protect();
	const Result plain = run_program(1, -1), interrupted = run_program(SLICE, 1);
	for (int n = 1; n <= 2 * (int)plain.instructions; n++) {
		const Result r = run_program(SLICE, n);
		due[r.raised] = r.delivered;
		due_ip[r.raised] = r.saved_ip;
	}
	translate_flat(argv);
	for (int i = 0; i < 64 && !bart_calls; i++) run_program(SLICE, -1);
	if (!bart_calls) fail("%s is not recognised", the->name);
	return compare(the->name, &interrupted, true, (int)plain.instructions, HELD + the->held) + asked_result(&interrupted);
}

static u32 fault_clocks;

static Pages run_user(int slice, int interrupt, u32 level) {
	static const u8 vector[] = {13, 14, 11, 12};
	memset(memory + USER_MEMORY, 0, USER_BYTES);
	for (u32 at = 0; at < 1024; at += 4)
		for (u32 page = 0; page < 5; page++) AOT_M32(memory + USER_MEMORY + (page << 12) + at) = (at + 1) * 0x9e3779b9u * (page + 1);
	AOT_M32(memory + USER_MEMORY + 0x4010) = 0;
	memcpy(memory + USER_STUB, stub_bytes, sizeof stub_bytes);
	protect();
	start();
	cpu->flags = 2 | IF | level << 12;
	AOT_M32(memory + PAGES + USER_SYSTEM * 4) &= ~4u;
	AOT_M32(memory + PAGES + USER_FIXED * 4) &= ~2u;
	AOT_M32(memory + PAGES + USER_GONE * 4) = 0;
	for (u32 page = USER_MEMORY >> 12; page < (USER_MEMORY >> 12) + 5; page++) AOT_M32(memory + PAGES + page * 4) &= ~0x60u;
	for (int i = 0; i < 6; i++) {
		const u32 no = i < 4 ? vector[i] : i < 5 ? FLAT_VECTOR : 0x30, to = USER_STUB + (i < 4 ? USER_FAULTS + i * 32 : i < 5 ? 0 : USER_SERVICE);
		AOT_M32(memory + GATES + no * 8) = SYSTEM_CODE << 16 | (to & 0xffff);
		AOT_M32(memory + GATES + no * 8 + 4) = (to & 0xffff0000) | (i < 5 ? 0x8e00 : 0xee00);
	}
	const bool groups = the->code == group_bytes;
	const u32 own = groups ? the->base + GROUP_HANDLER : USER_STUB;
	AOT_M32(memory + GATES + GROUP_VECTOR * 8) = SYSTEM_CODE << 16 | (own & 0xffff);
	AOT_M32(memory + GATES + GROUP_VECTOR * 8 + 4) = (own & 0xffff0000) | (groups ? 0xee00 : 0x8e00);
	memset(held_video, 0, sizeof held_video);
	cpu->cr2 = 0;
	const unsigned long from = (unsigned long)cpu->cycle;
	const u64 before = insns_interp;
	Pages r = {0};
	bool finished = false;
	u32 faults = 0;
	fault_clocks = 0;
	for (int i = 0; i < 2 * USER_STEPS && !finished; i++) {
		const int left = interrupt - (int)((unsigned long)cpu->cycle - from);
		if (interrupt >= 0 && left <= 0 && saved_ip < 0 && !cpu->intr) {
			r.raised = (u32)((unsigned long)cpu->cycle - from);
			cpu->intr = true;
		}
		cpui386_step(cpu, left > 0 && left < slice ? left : slice);
		if (faults != AOT_M32(memory + USER_LOG)) {
			const u32 clock = (u32)((unsigned long)cpu->cycle - from);
			faults = AOT_M32(memory + USER_LOG);
			fault_clocks = cle_crc32(fault_clocks, &clock, sizeof clock);
		}
		finished = cpu->next_ip == the->finish && (interrupt < 0 || saved_ip >= 0);
	}
	if (cpu->shutdown || !finished) fail("%s: the program stops at %x", the->name, cpu->ip);
	r.cr2 = cpu->cr2;
	r.cr3 = cpu->cpl;
	r.entry = cle_crc32(0, memory + PAGES + (USER_MEMORY >> 12) * 4, 5 * 4);
	r.frame[0] = AOT_M32(memory + USER_LOG);
	r.frame[1] = device;
	refresh_flags(cpu);
	for (int i = 0; i < 8; i++) r.r[i] = cpu->gprx[i].r32;
	r.flags = cpu->flags & ~AF;
	r.memory = cle_crc32(cle_crc32(0, held_video, sizeof held_video), memory + USER_MEMORY, USER_BYTES);
	r.instructions = (u32)((unsigned long)cpu->cycle - from);
	r.interpreted = (u32)(insns_interp - before);
	if (saved_ip >= 0) r.delivered = delivered - (u32)from;
	return r;
}

static int check_user(char** argv, const struct Case* program, u32 level) {
	static Pages want[USER_STEPS];
	the = program;
	enter_work();
	CPU_CB* const cb = new_cpu();
	cb->iomem_read8 = held_read;
	cb->iomem_read16 = held_read_word;
	cb->iomem_read32 = held_read_long;
	cb->iomem_write8 = held_byte;
	cb->iomem_write16 = held_word;
	cb->iomem_write32 = held_long;
	const Pages plain = run_user(1, -1, level);
	const u32 clocks = fault_clocks;
	int last = 0;
	for (u32 at = 0; at < USER_STEPS; at++) {
		const Pages r = run_user(USER_STEPS, (int)at, level);
		if (r.raised >= plain.instructions - 1) break;
		want[r.raised] = r;
		last = (int)r.raised;
	}
	if (bart_calls) fail("the reference runs translated");
	translate_flat(argv);
	Pages now;
	for (int i = 0; i < 64 && !bart_calls; i++) run_user(USER_STEPS, -1, level);
	if (!bart_calls) fail("user.bart is not recognised");
	for (int i = 0; i < HELD_WARM; i++) now = run_user((int)plain.instructions, -1, level);
	int slices = 0, interrupts = 0, unknown = 0;
	for (int slice = 1; slice <= USER_LONGEST; slice++) {
		const Pages r = run_user(slice, -1, level);
		slices += memcmp(&r, &plain, offsetof(Pages, raised)) != 0;
	}
	for (int at = 1; at < last; at++) {
		const Pages r = run_user(USER_STEPS, at, level);
		note_lateness(r.raised, at);
		if (r.raised > (u32)last) continue;
		unknown += !want[r.raised].instructions;
		interrupts += memcmp(&r, &want[r.raised], offsetof(Pages, raised)) != 0;
	}
	run_user(1, -1, level);
	const bool same_clocks = fault_clocks == clocks;
	const bool right = !memcmp(&now, &plain, offsetof(Pages, raised)) && same_clocks && !slices && !interrupts && !unknown && last && now.interpreted < plain.interpreted && latest <= late_limit;
	printf("%s with I/O level %u: %s, %u faults, their clocks %s, %d of %d slices differ, %d of %d interrupts differ, %d unknown, at most %u of %u clocks late, %u of %u interpreted\n", the->name, level, right ? "ok" : "wrong", plain.frame[0], same_clocks ? "the same" : "differ", slices, USER_LONGEST, interrupts, last, unknown, latest, late_limit, now.interpreted, plain.interpreted);
	return !right;
}

int main(int argc, char** argv) {
	timer_clock = argc == 5 && !strcmp(argv[4], "timer");
	if (argc != 4 && !timer_clock) fail("Usage: glue CLETS QGEN FRINC [timer]");
	enum { CASES = sizeof cases / sizeof *cases };
	enum { MOVED_CASES = sizeof moved_cases / sizeof *moved_cases };
	pid_t child[CASES + 36 + MOVED_CASES];
	memory = reserve();
	int bad = window() + more_proofs_than_fit() + two_share_a_row();
	*program_slot = (ProgramSlot){0};
	program_room_known = false;
	fflush(stdout);
	for (int i = 0; i < CASES; i++) {
		the = cases + i;
		if (!(child[i] = fork())) exit(the->two ? check_two(argv) : the->freed ? check_freed(argv) : check(argv));
	}
	if (!(child[CASES] = fork())) exit(store_at_the_edge(argv));
	if (!(child[CASES + 1] = fork())) exit(check_half(argv));
	if (!(child[CASES + 2] = fork())) exit(check_far(argv));
	if (!(child[CASES + 3] = fork())) exit(check_cross(argv));
	if (!(child[CASES + 4] = fork())) exit(check_spread(argv));
	if (!(child[CASES + 5] = fork())) exit(check_video(argv, 0x2545f491));
	if (!(child[CASES + 6] = fork())) exit(check_held(argv, false));
	if (!(child[CASES + 7] = fork())) exit(check_held(argv, true));
	if (!(child[CASES + 8] = fork())) exit(check_timer(argv));
	if (!(child[CASES + 9] = fork())) exit(check_user(argv, &faulting, 0));
	if (!(child[CASES + 10] = fork())) exit(check_user(argv, &faulting, 3));
	if (!(child[CASES + 11] = fork())) exit(check_video(argv, 0x9e3779b9));
	if (!(child[CASES + 12] = fork())) exit(check_once(argv, &rotate));
	if (!(child[CASES + 13] = fork())) exit(check_once(argv, &constant));
	if (!(child[CASES + 14] = fork())) exit(check_once(argv, &little));
	if (!(child[CASES + 15] = fork())) exit(check_once(argv, &borrow));
	if (!(child[CASES + 16] = fork())) exit(check_once(argv, &selector));
	if (!(child[CASES + 17] = fork())) exit(check_stack(argv, &stack));
	if (!(child[CASES + 18] = fork())) exit(check_draw(argv, &drawing, 0));
	if (!(child[CASES + 19] = fork())) exit(check_card(argv));
	if (!(child[CASES + 20] = fork())) exit(check_draw(argv, &drawing, 1));
	if (!(child[CASES + 21] = fork())) exit(check_user(argv, &grouped, 0));
	if (!(child[CASES + 22] = fork())) exit(check_status(argv, &polling));
	if (!(child[CASES + 23] = fork())) exit(check_status(argv, &denied));
	if (!(child[CASES + 24] = fork())) exit(check_draw(argv, &column, 0));
	if (!(child[CASES + 25] = fork())) exit(check_stack(argv, &pad));
	if (!(child[CASES + 26] = fork())) exit(check_once(argv, &no_memory));
	if (!(child[CASES + 27] = fork())) exit(check_once(argv, &bounds));
	if (!(child[CASES + 28] = fork())) exit(check_once(argv, &bound_pages));
	if (!(child[CASES + 29] = fork())) exit(check_starved(argv));
	if (!(child[CASES + 30] = fork())) exit(check_beside(argv));
	if (!(child[CASES + 31] = fork())) exit(check_fused(argv));
	if (!(child[CASES + 32] = fork())) exit(check_shifts(argv));
	if (!(child[CASES + 33] = fork())) exit(resized(argv));
	if (!(child[CASES + 34] = fork())) exit(beside_zeros(argv));
	if (!(child[CASES + 35] = fork())) exit(remembered_segment(argv));
	for (int i = 0; i < MOVED_CASES; i++) if (!(child[CASES + 36 + i] = fork())) exit(check_moved(argv, moved_cases + i));
	for (int i = 0, status; i < CASES + 36 + MOVED_CASES; i++) {
		if (child[i] < 0 || waitpid(child[i], &status, 0) != child[i]) fail("cannot run a case");
		bad |= status;
	}
	return bad != 0;
}
