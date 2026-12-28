#ifndef BART_PASS_H
#define BART_PASS_H

#include "ccop.h"
#include "ir.h"

#define ARG(k, v) ((IrArg){.value = (uint64_t)(v), .kind = (k)})
#define ARG_NUM(v) ARG(IR_ARG_NUMBER, v)
#define ARG_HEX(v) ARG(IR_ARG_HEX, v)
#define ARG_KEY(v) ARG(IR_ARG_KEY, v)
#define ARG_REG(r) ARG(IR_ARG_REG, r)
#define ARG_CONST(v) ARG(IR_ARG_CONST, (uint32_t)(v))
#define ARG_WIDE(v) ARG(IR_ARG_WIDE, v)
#define ARG_COND(c) ARG(IR_ARG_COND, c)
#define ARG_FIELD(f) ARG(IR_ARG_FIELD, f)
#define ARG_LOAD(m) ARG(IR_ARG_LOAD, m)
#define ARG_LETTER(s) ARG(IR_ARG_LETTER, s)
#define ARG_SEG(g) ARG(IR_ARG_SEGMENT, g)
#define ARG_RMW ARG(IR_ARG_RMW, 0)
#define ARG_TEMP(n, q) \
	((IrArg){.value = (uint64_t)(n), .kind = IR_ARG_TEMP, .wide = (q)})
#define OP(c, ...)                                                      \
	((IrOp){.code = (c),                                                \
			.n = (int)(sizeof((IrArg[]){__VA_ARGS__}) / sizeof(IrArg)), \
			.args = {__VA_ARGS__}})

enum { NONE = -1 };
enum { FLAG_OPERAND_DST = 1, FLAG_OPERAND_SRC = 2, FLAG_OPERAND_SRC2 = 4 };
enum { SLOT_TEMPS = IR_REGS, SLOTS = SLOT_TEMPS + IR_MAX_TEMPS };
enum {
	LOOP_ROUND_INSNS = 100,
	LOOP_RUN_INSNS = 400,
	LOOP_PARTS = 256,
	LOOP_CALLS = 4,
	LOOP_STACK_STEPS = 4
};

extern const IrArg ir_regs[IR_REGS];

typedef enum { PASS_CHANGE, PASS_REPORT } PassKind;

typedef struct {
	const char *name, *item;
	PassKind kind;
	bool (*run)(Ir* ir, unsigned* matches, char* error, size_t size);
} PassInfo;

typedef enum { RESUME_NEXT, RESUME_SAME, RESUME_START } Resume;

enum { CHANGE_FAILED = -1, CHANGE_NONE, CHANGE_DONE };

typedef enum {
	RESULT_NONE,
	RESULT_BYTE,
	RESULT_WORD,
	RESULT_DWORD,
	RESULT_QWORD
} ResultSize;

typedef struct {
	const IrArg* base;
	int64_t offset;
	int from;
} Address;

bool op_is(const IrOp* op, IrOpcode code);
bool op_real(const IrOp* op);
bool op_pure(const IrOp* op);
bool op_has_no_side_effects(const IrOp* op);
bool op_may_fault(const IrOp* op);
bool op_names_its_writes(const IrOp* op);
unsigned op_hidden_writes(const IrOp* op);
bool op_accesses_memory(const IrOp* op);
int op_width(const IrOp* op);
int op_bytes(const IrOp* op);
const IrArg* op_dest(const IrOp* op);
const IrArg* op_width_arg(const IrOp* op);
const IrArg* op_cond(const IrOp* op);
const IrArg* op_src(const IrOp* op);
const IrArg* op_src2(const IrOp* op);
const IrArg* op_true_value(const IrOp* op);
const IrArg* op_false_value(const IrOp* op);
const IrArg* op_addr(const IrOp* op);
const IrArg* op_store_value(const IrOp* op);
const IrArg* op_size_arg(const IrOp* op);
const IrArg* op_target(const IrOp* op);
const IrArg* op_label(const IrOp* op);
const IrArg* op_pos(const IrOp* op);
const IrArg* op_len(const IrOp* op);
const IrArg* op_field(const IrOp* op);
const IrArg* op_insn_address(const IrOp* op);
bool op_reads(const IrOp* op, const IrArg* value);
bool fusion_rule_accepts(int rule, bool ended, const IrOp* op);
const IrArg* op_side(const IrOp* op, int side);
const IrArg* op_other(const IrOp* op, int side);
const IrArg* op_input(const IrOp* op, int n);
const IrArg* op_cc_dst(const IrOp* op);
const IrArg* op_cc_src(const IrOp* op);
const IrArg* op_cc_src2(const IrOp* op);
const IrArg* op_cc_op(const IrOp* op);

bool same_arg(const IrArg* a, const IrArg* b);
bool arg_is(const IrArg* a, IrArg b);
bool is_temp(const IrArg* value);
bool is_reg(const IrArg* value);
const IrArg* cond_inverse(const IrArg* c);
bool is_immediate(const IrArg* value);
bool is_const(const IrArg* arg, uint64_t* value);
bool equals(const IrArg* value, uint64_t want);

int next_real(const IrBlock* block, int at);
int find_prev_impure(const IrBlock* block, int at);
int next_reader(const IrBlock* block, int at, const IrArg* value);
int find_only_reader(const IrBlock* block, int def);
bool is_only_use_on_straight_path(const IrBlock* block, int def, int use);
int count_readers(const IrBlock* block, const IrArg* value, int from, int to);
bool op_dest_is(const IrOp* op, const IrArg* value);
int find_last_writer(const IrBlock* block, int before, const IrArg* value);
int find_writer_since_label(const IrBlock* block, int at, const IrArg* value);
int find_writer_through_plain(const IrBlock* block, int at, const IrArg* value);
int find_writer_in_insn(const IrBlock* block, int at, const IrArg* value);
int find_fusion_partner(const IrBlock* block, int from);
bool straight_between(const IrBlock* block, int from, int to);
bool unwritten_between(const IrBlock* block, int from, int to,
					   const IrArg* value);
bool unwritten_through_plain(const IrBlock* block, int from, int to,
							 const IrArg* value);
bool can_cross(const IrBlock* block, int at, int from, int to);
bool stays_in_insn(const IrBlock* block, int at, int to);
Address split_base_and_offset(const IrBlock* block, int at);
int first_free_temp(const IrBlock* block, int count);
int first_free_label(const IrBlock* block, int count);

bool change_ops(Ir* ir, unsigned* matches, char* error, size_t size,
				int (*change)(Ir* ir, IrBlock* block, int at), Resume resume);
bool sum_op_matches(const Ir* ir, unsigned* matches,
					unsigned (*match)(const IrBlock* block, int at));
bool change_blocks(Ir* ir, unsigned* matches, char* error, size_t size,
				   int (*change)(Ir* ir, IrBlock* block));
bool sum_block_matches(const Ir* ir, unsigned* matches,
					   unsigned (*match)(const IrBlock* block));
unsigned count_greedy_fusions(const IrBlock* block, int max_length,
							  bool count_runs, bool independent);
void remove_dead_writes(Ir* ir, unsigned* matches,
						bool (*wanted)(const IrOp* op));

bool is_temp_or_reg(const IrArg* value);
bool is_flag_reg(const IrArg* arg);
int op_extend_width(const IrOp* op);
bool is_plain_operand(const IrArg* value);
bool fits_imm12(const IrArg* value);
bool can_fuse_ops(const IrBlock* block, int first, int second);
bool block_jumps_to_itself(const IrBlock* block);
bool block_has_op(const IrBlock* block, IrOpcode code);
bool replace_with_const(Ir* ir, IrBlock* block, int at, int w,
						const IrArg* dest, uint64_t value);
bool step_reaches_reg(const IrBlock* block, int at, const IrArg* reg);
bool is_reg_step(const IrBlock* block, int at, uint64_t* by);
bool reg_stepped_later(const IrBlock* block, int at, const IrArg* reg);
bool has_fusible_opcodes(const IrOp* a, const IrOp* b);
int next_insn_start(const IrBlock* block, int at);
int find_flag_branch_in_next_insn(const IrBlock* block, int at);
bool source_is_flags_all(const IrBlock* block, int at);
ResultSize find_flags_result_size(const IrBlock* block, int at, int* flags);
int trace_to_base(const IrBlock* block, int at, const IrArg** value,
				  uint32_t* by);
bool add_known_address_difference(const IrBlock* block, int i, const IrArg* x,
								  int j, const IrArg* y, uint32_t* by);
bool get_offsets_from_shared_base(const IrBlock* block, int first, int second,
								  int64_t* low, int64_t* high);
int find_next_same_op(const IrBlock* block, int at, bool independent);
bool is_load32(const IrOp* op, bool rmw);
bool is_access32(const IrOp* op);
bool is_flags_word(const IrBlock* block, int at, const IrArg* value);
bool is_access32_pair(const IrOp* first, const IrOp* second);
bool get_and_mask(const IrOp* op, uint64_t* mask);
bool is_max_select(const IrOp* op, const IrArg* t, const IrArg* a);
int live_flag_operands(uint64_t cc_op);
bool unwritten_through_plain_except(const IrBlock* block, int from, int to,
									int gone, int also, const IrArg* value);
bool branches_backward(const IrBlock* block, int at, int branch);
bool only_branches_forward(const IrBlock* block);
int find_label(const IrBlock* block, const IrArg* label);
int find_block(const Ir* ir, uint32_t key);
IrArg program_key(const Ir* ir, uint32_t key);
int slot_of(const IrArg* arg);
bool op_only_computes_dest(const IrOp* op);
bool op_is_branch(const IrOp* op);
bool op_ends_flow(const IrOp* op);
bool has_no_other_reader(const IrBlock* block, int def, int use);
bool get_written_bits(const IrOp* op, int* pos, int* len);
bool written_bits_are_dead(const IrBlock* block, int at, int reader);
bool readers_use_low_bits(const IrBlock* block, int at, int len);
const IrArg* flag_source(const IrBlock* block, int at, const IrArg* value);
int find_reader_through_plain(const IrBlock* block, int at, const IrArg* value);
int find_zero_extend_of(const IrBlock* block, int at, const IrArg* reg,
						int pos);
int find_base_update(const IrBlock* block, const IrArg* base, int after);
bool result_feeds_address(const IrBlock* block, int i, int j);
bool replace_dest(Ir* ir, IrBlock* block, int at, const IrArg* to);

#define PASS_INFO(symbol, name, item, kind) \
	const PassInfo pass_##symbol = {(name), (item), (kind), run}
#define PASS_COUNT_OPS(symbol, name, item, match)                          \
	static bool run(Ir* ir, unsigned* matches, char* error, size_t size) { \
		(void)error;                                                       \
		(void)size;                                                        \
		return sum_op_matches(ir, matches, (match));                       \
	}                                                                      \
	PASS_INFO(symbol, name, item, PASS_REPORT)
#define PASS_COUNT_BLOCKS(symbol, name, item, match)                       \
	static bool run(Ir* ir, unsigned* matches, char* error, size_t size) { \
		(void)error;                                                       \
		(void)size;                                                        \
		return sum_block_matches(ir, matches, (match));                    \
	}                                                                      \
	PASS_INFO(symbol, name, item, PASS_REPORT)
#define PASS_CHANGE_OPS(symbol, name, item, rewrite, resume)               \
	static bool run(Ir* ir, unsigned* matches, char* error, size_t size) { \
		return change_ops(ir, matches, error, size, (rewrite), (resume));  \
	}                                                                      \
	PASS_INFO(symbol, name, item, PASS_CHANGE)
#define PASS_CHANGE_BLOCKS(symbol, name, item, rewrite)                    \
	static bool run(Ir* ir, unsigned* matches, char* error, size_t size) { \
		return change_blocks(ir, matches, error, size, (rewrite));         \
	}                                                                      \
	PASS_INFO(symbol, name, item, PASS_CHANGE)
#define PASS_CHANGE_DEAD_WRITES(symbol, name, item, wanted)                \
	static bool run(Ir* ir, unsigned* matches, char* error, size_t size) { \
		(void)error;                                                       \
		(void)size;                                                        \
		remove_dead_writes(ir, matches, (wanted));                         \
		return true;                                                       \
	}                                                                      \
	PASS_INFO(symbol, name, item, PASS_CHANGE)

void op_remove(IrBlock* block, int at);
void op_move(IrBlock* block, int from, int to);
bool op_replace(Ir* ir, IrBlock* block, int at, IrOp op);
bool op_insert(Ir* ir, IrBlock* block, int at, IrOp op);
bool op_append(Ir* ir, IrBlock* block, IrOp op);
bool op_substitute(Ir* ir, IrBlock* block, int at, const IrArg* from,
				   const IrArg* to);
unsigned count_real_ops(const Ir* ir);
void* alloc_zeroed(size_t count, size_t size);

#endif
