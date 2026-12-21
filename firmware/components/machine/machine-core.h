#ifndef MACHINE_CORE_H
#define MACHINE_CORE_H
#include "machine.h"
#include "pc.h"

typedef void MachineGuarded(void* argument);
int machine_guard(MachineGuarded* run, void* argument);
PC* machine_pc(const Machine* machine);
bool machine_halted(const Machine* machine);
void machine_speaker_write(void* speaker, uint32_t value);
_Noreturn void machine_core_abort(void);
#endif
