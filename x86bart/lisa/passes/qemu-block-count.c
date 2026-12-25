#include "../pass.h"

static unsigned match(const IrBlock* block) {
	(void)block;
	return 1;
}

PASS_COUNT_BLOCKS(qemu_block_count, "qemu-block-count", "QEMU-83", match);
