#include <setjmp.h>
#include <stdlib.h>

#include "machine-core.h"

static jmp_buf* guard;
_Noreturn void machine_core_exit(int status);
_Noreturn void machine_core_assert(const char* file, int line,
								   const char* function, const char* condition);
_Noreturn void machine_core_assert_rtn(const char* function, const char* file,
									   int line, const char* condition);

_Noreturn void machine_core_abort(void) {
	if (guard) {
		longjmp(*guard, 1);
	}
	abort();
}

_Noreturn void machine_core_exit(int status) {
	(void)status;
	machine_core_abort();
}

_Noreturn void machine_core_assert(const char* file, int line,
								   const char* function,
								   const char* condition) {
	(void)fprintf(stderr, "Guest assertion: %s:%d %s: %s\n", file, line,
				  function != NULL ? function : "", condition);
	machine_core_abort();
}

_Noreturn void machine_core_assert_rtn(const char* function, const char* file,
									   int line, const char* condition) {
	machine_core_assert(file, line, function, condition);
}

int machine_guard(MachineGuarded* run, void* argument) {
	jmp_buf here;
	jmp_buf* outer = guard;
	guard = &here;
	if (setjmp(here)) {
		guard = outer;
		return 1;
	}
	run(argument);
	guard = outer;
	return 0;
}
