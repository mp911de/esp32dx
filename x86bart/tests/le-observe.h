static u8 le_carry_seen[BART_LE_REFERENCE_SIZE];
static u8 le_load_seen[BART_LE_REFERENCE_SIZE];
static unsigned long long le_original_retired, le_original_moves;
static unsigned long long le_fast_ops[256];
static unsigned long long le_native_branches[2];
static unsigned long long le_native_loads[2];
static bool le_in_observed_object(CPUI386 *cpu, u32 ip) {
  return ip - BART_LE_REFERENCE_BASE < BART_LE_REFERENCE_SIZE && !cpu->code16 &&
         !cpu->cpl && cpu->seg[SEG_CS].base == 0 &&
         (cpu->cr0 & 0x80000001u) == 0x80000001u && !(cpu->flags & VM);
}
static void le_record_word(u32 offset, u8 op, u32 imm, const CPUI386_State *before,
                           const CPUI386_State *after, const u32 *word) {
  static FILE *file;
  if (!file)
    file = fopen("le-original.bin", "wb");
  u32 site[] = {offset, op, imm};
  if (!file || fwrite(site, sizeof(site), 1, file) != 1 ||
      fwrite(before, sizeof(*before), 1, file) != 1 ||
      fwrite(after, sizeof(*after), 1, file) != 1 ||
      (word && fwrite(word, sizeof(*word), 1, file) != 1))
    abort();
}
static void le_record(u32 off, u8 op, u32 imm, const CPUI386_State *before,
                      const CPUI386_State *after) {
  le_record_word(off, op, imm, before, after, NULL);
}
static void le_print_original(void) {
  printf("BART LE32 native-mov32 register=%llu memory=%llu\n",
         le_native_loads[0], le_native_loads[1]);
  printf("BART LE32 native-branches fallthrough=%llu taken=%llu\n",
         le_native_branches[0], le_native_branches[1]);
  for (unsigned i=0;i<256;i++)
    if (le_fast_ops[i]) printf("BART LE32 opcode=%02x fast=%llu\n", i, le_fast_ops[i]);
  printf("BART LE32 original-object-retired=%llu\n", le_original_retired);
  printf("BART LE32 original-fast-movs=%llu\n", le_original_moves);
}
void bart_refresh(void);
static void le_observe_deployment(unsigned long long retired) {
  static int stage;
  if (!stage)
    stage = getenv("BART_LE_HOT_UPDATE") ? 1 : -1;
  if (stage == 1 && retired >= 500) {
    if (rename("next.bin", "modules/bvmm.bin"))
      abort();
    printf("BART LE32 replace native=%llu object=%llu\n", retired,
           le_original_retired);
    bart_refresh();
    stage = 2;
  }
  if (stage == 2 && retired >= 4000) {
    if (remove("modules/bvmm.bin"))
      abort();
    printf("BART LE32 remove native=%llu object=%llu\n", retired,
           le_original_retired);
    bart_refresh();
    stage = 3;
  }
}
