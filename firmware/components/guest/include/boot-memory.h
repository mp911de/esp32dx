#pragma once

#include "preboot.h"
#include "psram.h"
#include "task-stacks.h"

#define GUEST_PREBOOT_PSRAM_BYTES                                 \
	(sizeof(PrebootMemory) + sizeof(PrebootSetup) + STACK_FACTS + \
	 3U * PSRAM_HEADER)
