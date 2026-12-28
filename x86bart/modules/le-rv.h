#pragma once
#include "rv32.h"
static bool le_rv_execute_with_read(const u8* payload, u32* req, u32* out,
                               u32 target, bool bound, const u8* read) {
	const u32 slot = 0x4a000000, ram = 0x30000000, end = 0xdead0000;
	u32 regs[32] = {0}, mem[32] = {0};
	memcpy(mem, req + 4, 32);
	mem[8] = req[1];
	if (read) {
		mem[9] = ram + 40;
		memcpy(mem + 10, read, 4);
	}
	regs[1] = end;
	regs[2] = ram + sizeof mem;
	regs[10] = ram;
	regs[11] = ram + 32;
	regs[12] = req[0];
	regs[13] = req[1] - req[0];
	regs[14] = req[2];
	regs[15] = req[3];
	regs[16] = target;
	regs[17] = bound;
	if (!bart_rv_call(payload, le_word(payload + 32) - slot,
					  le_word(payload + 24), regs, (u8*)mem, sizeof(mem)) ||
		(read && (mem[9] != ram + 40 || memcmp(mem + 10, read, 4)))) {
		return false;
	}
	out[0] = regs[10];
	out[1] = mem[8];
	memcpy(out + 2, mem, 32);
	return true;
}
static bool le_rv_execute_bound(const u8* payload, u32* req, u32* out,
                                u32 target, bool bound) {
	return le_rv_execute_with_read(payload, req, out, target, bound, NULL);
}
static bool le_rv_execute(const u8* payload, u32* req, u32* out) {
	return le_rv_execute_bound(payload, req, out, 0, false);
}
