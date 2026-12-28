# Runtime ABI

## Table of a Bartfile

| Slot | Function | Signature | Does |
|---|---|---|---|
| 0 | `aot_code_store` | `int aot_code_store(AotState *s, u32 a, u32 n)` | check a store against the translated bytes |
| 1 | `aot_invalidate_if_range_hits_code` | `int aot_invalidate_if_range_hits_code(AotState *s, u32 a, u32 n)` | check a store range against the Translation |
| 2 | `aot_ld8` | `u32 aot_ld8(AotState *s, u32 a)` | read 8 bits of Guest memory |
| 3 | `aot_ld16` | `u32 aot_ld16(AotState *s, u32 a)` | read 16 bits of Guest memory |
| 4 | `aot_ld32` | `u32 aot_ld32(AotState *s, u32 a)` | read 32 bits of Guest memory |
| 5 | `aot_load_for_update8` | `u32 aot_load_for_update8(AotState *s, u32 a)` | read 8 bits before writing them back |
| 6 | `aot_load_for_update16` | `u32 aot_load_for_update16(AotState *s, u32 a)` | read 16 bits before writing them back |
| 7 | `aot_load_for_update32` | `u32 aot_load_for_update32(AotState *s, u32 a)` | read 32 bits before writing them back |
| 8 | `aot_st8` | `void aot_st8(AotState *s, u32 a, u32 v)` | write 8 bits of Guest memory. With `AOT_PAGED` the host refuses a store into translated bytes: it writes nothing and sets `s->fault` |
| 9 | `aot_st16` | `void aot_st16(AotState *s, u32 a, u32 v)` | write 16 bits of Guest memory. With `AOT_PAGED` the host refuses a store into translated bytes: it writes nothing and sets `s->fault` |
| 10 | `aot_st32` | `void aot_st32(AotState *s, u32 a, u32 v)` | write 32 bits of Guest memory. With `AOT_PAGED` the host refuses a store into translated bytes: it writes nothing and sets `s->fault` |
| 11 | `aot_lods` | `u32 aot_lods(AotState *s, u32 sb, u32 si, u32 n, u32 sz)` | repeat LODS, return the last value |
| 12 | `aot_movs` | `u32 aot_movs(AotState *s, u32 sb, u32 si, u32 eb, u32 di, u32 n, u32 sz)` | repeat MOVS, return the elements done |
| 13 | `aot_scan` | `u32 aot_scan(AotState *s, u32 sb, u32 si, u32 eb, u32 di, u32 n, u32 sz, int eq, int cmps, u32 *pa, u32 *pb)` | repeat SCAS or CMPS, return the elements done |
| 14 | `aot_stos` | `u32 aot_stos(AotState *s, u32 eb, u32 di, u32 n, u32 sz, u32 v)` | repeat STOS, return the elements done |

## Other functions

| Function | Signature | Does | Kind |
|---|---|---|---|
| `aot_cc_all` | `u32 aot_cc_all(u32 d, u32 a, u32 b, u32 op)` | compute all arithmetic flags | call into the runtime, linked into the Bank |
| `aot_cc_c` | `u32 aot_cc_c(u32 d, u32 a, u32 b, u32 op)` | compute the carry flag | call into the runtime, linked into the Bank |
| `rt_aaa` | `u64 rt_aaa(u32 eax, u32 f)` | adjust AL after an unpacked addition | call into the runtime, linked into the Bank |
| `rt_aas` | `u64 rt_aas(u32 eax, u32 f)` | adjust AL after an unpacked subtraction | call into the runtime, linked into the Bank |
| `rt_daa` | `u64 rt_daa(u32 eax, u32 f)` | adjust AL after a packed addition | call into the runtime, linked into the Bank |
| `rt_das` | `u64 rt_das(u32 eax, u32 f)` | adjust AL after a packed subtraction | call into the runtime, linked into the Bank |
| `rt_rclb` | `u64 rt_rclb(u32 v, u32 n, u32 f)` | rotate 8 bits left through carry | call into the runtime, linked into the Bank |
| `rt_rclw` | `u64 rt_rclw(u32 v, u32 n, u32 f)` | rotate 16 bits left through carry | call into the runtime, linked into the Bank |
| `rt_rcll` | `u64 rt_rcll(u32 v, u32 n, u32 f)` | rotate 32 bits left through carry | call into the runtime, linked into the Bank |
| `rt_rcrb` | `u64 rt_rcrb(u32 v, u32 n, u32 f)` | rotate 8 bits right through carry | call into the runtime, linked into the Bank |
| `rt_rcrw` | `u64 rt_rcrw(u32 v, u32 n, u32 f)` | rotate 16 bits right through carry | call into the runtime, linked into the Bank |
| `rt_rcrl` | `u64 rt_rcrl(u32 v, u32 n, u32 f)` | rotate 32 bits right through carry | call into the runtime, linked into the Bank |
| `aot_read8` | `u64 aot_read8(AotState *s, u32 a)` | read 8 bits of Guest memory | call into the runtime, `AOT_SHARED_MEMORY` only |
| `aot_read16` | `u64 aot_read16(AotState *s, u32 a)` | read 16 bits of Guest memory | call into the runtime, `AOT_SHARED_MEMORY` only |
| `aot_read32` | `u64 aot_read32(AotState *s, u32 a)` | read 32 bits of Guest memory | call into the runtime, `AOT_SHARED_MEMORY` only |
| `aot_read_for_update8` | `u64 aot_read_for_update8(AotState *s, u32 a)` | read 8 bits before writing them back | call into the runtime, `AOT_SHARED_MEMORY` only |
| `aot_read_for_update16` | `u64 aot_read_for_update16(AotState *s, u32 a)` | read 16 bits before writing them back | call into the runtime, `AOT_SHARED_MEMORY` only |
| `aot_read_for_update32` | `u64 aot_read_for_update32(AotState *s, u32 a)` | read 32 bits before writing them back | call into the runtime, `AOT_SHARED_MEMORY` only |
| `aot_write8` | `u32 aot_write8(AotState *s, u32 a, u32 v)` | write 8 bits of Guest memory | call into the runtime, `AOT_SHARED_MEMORY` only |
| `aot_write16` | `u32 aot_write16(AotState *s, u32 a, u32 v)` | write 16 bits of Guest memory | call into the runtime, `AOT_SHARED_MEMORY` only |
| `aot_write32` | `u32 aot_write32(AotState *s, u32 a, u32 v)` | write 32 bits of Guest memory | call into the runtime, `AOT_SHARED_MEMORY` only |
| `aot_cc_inline` | `u32 aot_cc_inline(u32 d, u32 s1, u32 s3, u32 op, int all)` | compute flags for a constant operation | inline code in the header |
| `aot_store_overlaps` | `bool aot_store_overlaps(u32 addr, u32 bytes, u32 lo, u32 size)` | compare a store with a byte range | inline code in the header |
| `aot_rep_overlaps` | `bool aot_rep_overlaps(const AotState *s, u32 base, u32 di, u32 bytes, u32 size)` | compare a repeated store with translated bytes | inline code in the header |
| `rol32` | `u32 rol32(u32 a, u32 n)` | rotate 32 bits left | inline code in the header |
| `ror32` | `u32 ror32(u32 a, u32 n)` | rotate 32 bits right | inline code in the header |
| `rt_divb_bad` | `int rt_divb_bad(u32 a, u32 d, u32 v)` | test whether 8-bit DIV faults | inline code in the header |
| `rt_divb` | `u64 rt_divb(u32 a, u32 d, u32 v)` | compute 8-bit DIV | inline code in the header |
| `rt_divw_bad` | `int rt_divw_bad(u32 a, u32 d, u32 v)` | test whether 16-bit DIV faults | inline code in the header |
| `rt_divw` | `u64 rt_divw(u32 a, u32 d, u32 v)` | compute 16-bit DIV | inline code in the header |
| `rt_divl_bad` | `int rt_divl_bad(u32 a, u32 d, u32 v)` | test whether 32-bit DIV faults | inline code in the header |
| `rt_divl` | `u64 rt_divl(u32 a, u32 d, u32 v)` | compute 32-bit DIV | inline code in the header |
| `rt_idivb_bad` | `int rt_idivb_bad(u32 a, u32 d, u32 v)` | test whether 8-bit IDIV faults | inline code in the header |
| `rt_idivb` | `u64 rt_idivb(u32 a, u32 d, u32 v)` | compute 8-bit IDIV | inline code in the header |
| `rt_idivw_bad` | `int rt_idivw_bad(u32 a, u32 d, u32 v)` | test whether 16-bit IDIV faults | inline code in the header |
| `rt_idivw` | `u64 rt_idivw(u32 a, u32 d, u32 v)` | compute 16-bit IDIV | inline code in the header |
| `rt_idivl_bad` | `int rt_idivl_bad(u32 a, u32 d, u32 v)` | test whether 32-bit IDIV faults | inline code in the header |
| `rt_idivl` | `u64 rt_idivl(u32 a, u32 d, u32 v)` | compute 32-bit IDIV | inline code in the header |
| `rt_aam` | `u32 rt_aam(u32 a, u32 b)` | split AL into two digits | inline code in the header |
| `rt_aad` | `u32 rt_aad(u32 a, u32 b)` | join two digits in AL | inline code in the header |

## Macros

| Macro | Does | Kind | Return codes |
|---|---|---|---|
| `LOAD` | read registers from `AotState` | inline code in the header | none |
| `WRITE_BACK_AND_RETURN` | write registers to `AotState` and return | return to the runtime | the code set before |
| `COUNT` | count the instructions of a block | inline code in the header | none |
| `FIP` | mark the current Guest instruction, and count its step with `AOT_PAGED` | inline code in the header | none |
| `TAIL` | with `AOT_PAGED`, leave before a block near the end of a page or with more instructions than steps left. In the kernel module, leave before a block with more instructions than steps left | return to the interpreter, or to the runtime without steps left | `AOT_INTERP`, `AOT_LEAVE` |
| `SEG` | check an offset against the segment limit | return to the interpreter | `AOT_INTERP` |
| `SEG_NONE` | leave when the segment is unknown | return to the interpreter | `AOT_INTERP` |
| `LEAVE` | leave with `eip` already set | return to the runtime | `AOT_LEAVE` |
| `JUMP_OUT` | leave to an address without a label | return to the runtime | `AOT_LEAVE` |
| `CHAIN` | continue in another translated function | return to the runtime | `AOT_CHAIN` |
| `BACK` | jump back, or leave without steps left | inline code in the header | `AOT_LEAVE` |
| `INTERP` | leave before a Guest instruction | return to the interpreter | `AOT_INTERP` |
| `NATIVE_IRET` | run IRET | inline code in the header | `AOT_LEAVE`, `AOT_STOP`, `AOT_FAULT` |
| `NATIVE_INT` | enter a real-mode interrupt handler | inline code in the header | `AOT_LEAVE`, `AOT_INTERP`, `AOT_FAULT`, `AOT_KERNEL_INT` |
| `NATIVE_POPF` | run POPF | inline code in the header | `AOT_INTERP`, `AOT_STOP`, `AOT_FAULT` |
| `NATIVE_STI` | run STI | inline code in the header | `AOT_INTERP` |
| `REP_A4` | run repeated MOVS | return to the interpreter with `AOT_PAGED`, or in the kernel module when the clocks of the interpreter do not fit into the steps left, else call into the runtime | `AOT_INTERP`, `AOT_FAULT` |
| `REP_A6` | run repeated CMPS | return to the interpreter with `AOT_PAGED`, or in the kernel module when the clocks of the interpreter do not fit into the steps left, else call into the runtime | `AOT_INTERP`, `AOT_FAULT` |
| `REP_AA` | run repeated STOS | return to the interpreter with `AOT_PAGED`, or in the kernel module when the clocks of the interpreter do not fit into the steps left, else call into the runtime | `AOT_INTERP`, `AOT_FAULT` |
| `REP_AC` | run repeated LODS | return to the interpreter with `AOT_PAGED`, or in the kernel module when the clocks of the interpreter do not fit into the steps left, else call into the runtime | `AOT_INTERP`, `AOT_FAULT` |
| `REP_AE` | run repeated SCAS | return to the interpreter with `AOT_PAGED`, or in the kernel module when the clocks of the interpreter do not fit into the steps left, else call into the runtime | `AOT_INTERP`, `AOT_FAULT` |
| `AOT_SMC` | leave before a store into translated bytes. With `AOT_PAGED` it does nothing, and the host refuses the store in `aot_st8` to `aot_st32` | return to the interpreter, nothing with `AOT_PAGED` | `AOT_INTERP`, none with `AOT_PAGED` |
| `AOT_REP_STORE` | test a repeated store for translated bytes | inline code in the header | none |
| `AOT_SLOW` | call a read and test for a fault | return to the runtime | `AOT_FAULT` |
| `AOT_SLOWV` | call a write and test for a fault | return to the runtime | `AOT_FAULT` |
| `AOT_READ` | call a shared read and test its status | return to the runtime | `AOT_FAULT` |
| `AOT_WRITE` | call a shared write and test its status | return to the runtime | `AOT_FAULT`, `AOT_INTERP` |
| `FAULT_AT` | leave with a fault at an address | return to the runtime | `AOT_FAULT` |
| `STOP` | leave for a pending interrupt | return to the runtime | `AOT_STOP` |
| `IRQ_NOW` | test for a pending enabled interrupt | inline code in the header | none |
| `SETFLAGS` | set the Guest flags | inline code in the header | none |
| `SET16` | write the low half of a register | inline code in the header | none |
| `AOT_REFUND` | take back the step of an interpreted instruction | inline code in the header | none |
| `AOT_NI` | count native instructions | inline code in the header | none |
| `RS` | segment distance between Translation and loaded program | inline code in the header | none |
