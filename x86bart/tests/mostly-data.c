static void mostly_data_write(void) {
	u8* const code = mostly_data_bytes;
	memcpy(code, (const u8[]){0xb9, 0x20, 0x00, 0x00, 0x00}, MOSTLY_DATA_LOOP);
	for (u32 i = 0; i < MOSTLY_DATA_VALUES; i++) {
		const u32 at = MOSTLY_DATA_LOOP + MOSTLY_DATA_EACH * i;
		memcpy(code + at, (const u8[]){0x03, 0x1d, 0, 0, 0, 0, 0xe8}, 7);
		mostly_data_site[i] = (u16)(at + 2);
		AOT_M32(code + at + 2) = mostly_data_value(i);
		AOT_M32(code + at + 7) = MOSTLY_DATA_PLAIN - at - MOSTLY_DATA_EACH;
	}
	memcpy(code + MOSTLY_DATA_END, (const u8[]){0x49, 0x0f, 0x85, 0, 0, 0, 0, 0xeb, 0xfe, 0x81, 0xc3, 0x34, 0x12, 0x00, 0x00, 0xc3}, 16);
	AOT_M32(code + MOSTLY_DATA_END + 3) = MOSTLY_DATA_LOOP - MOSTLY_DATA_FINISH;
}

static int mostly_data_check(char** argv) {
	the = &mostly_data;
	mostly_data_write();
	enter_work();
	new_cpu();
	protect();
	mostly_data_filled = true;
	const Result want = run_program(SLICE, -1);
	change = 1;
	const Result want_patched = run_program(SLICE, -1);
	change = 0;
	mostly_data_filled = false;
	translate_flat(argv);
	u32 before = ~0u;
	for (int i = 0; i < HELD && before; i++) before = run_program(SLICE, -1).interpreted;
	mostly_data_filled = true;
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
