#include "disk-problem.h"

#include <stdio.h>

#include "storage.h"

void disk_problem(Problem* problem, const char* reason) {
	const StorageErrors errors = storage_errors();
	*problem = (Problem){0};
	(void)snprintf(problem->reason, sizeof(problem->reason), "%s", reason);
	(void)snprintf(problem->details[0], sizeof(problem->details[0]),
				   "%-16s0x%08X", "SD Card sector",
				   (unsigned)errors.last_sector);
	(void)snprintf(problem->details[1], sizeof(problem->details[1]),
				   "%-16s0x%X", "Error", (unsigned)errors.last_code);
	(void)snprintf(problem->details[2], sizeof(problem->details[2]),
				   "Switch off and on, or press the reset button.");
}
