# Runtime ABI

## Table of a Bartfile

Translated code calls the runtime only through this table. It lies at `0x4a000040` for every Bank, wherever the Bank itself lies. The order is in `modules/abi.h`. `s` is the `AotState`. `u64` results hold the value in the low half and the status in the high half.

| Slot | Function | Signature | Does |
|---|---|---|---|
| 0 | `aot_read8` | `u64 aot_read8(AotState *s, u32 a)` | read 8 bits of Guest memory |
| 1 | `aot_read16` | `u64 aot_read16(AotState *s, u32 a)` | read 16 bits of Guest memory |
| 2 | `aot_read32` | `u64 aot_read32(AotState *s, u32 a)` | read 32 bits of Guest memory |
| 3 | `aot_modify8` | `u64 aot_modify8(AotState *s, u32 a)` | read 8 bits that are written back next |
| 4 | `aot_modify16` | `u64 aot_modify16(AotState *s, u32 a)` | read 16 bits that are written back next |
| 5 | `aot_modify32` | `u64 aot_modify32(AotState *s, u32 a)` | read 32 bits that are written back next |
| 6 | `aot_write8` | `u32 aot_write8(AotState *s, u32 a, u32 v)` | write 8 bits of Guest memory |
| 7 | `aot_write16` | `u32 aot_write16(AotState *s, u32 a, u32 v)` | write 16 bits of Guest memory |
| 8 | `aot_write32` | `u32 aot_write32(AotState *s, u32 a, u32 v)` | write 32 bits of Guest memory |
| 9 | `aot_repeat` | `u32 aot_repeat(AotState *s, u32 op)` | run a repeated string instruction. `op` holds the opcode, the size, the segment, the condition, bit 17 for 32-bit addresses and bit 18 when offsets are checked against the segments. It charges the clocks of the interpreter, and at the deadline it stops between two rounds and returns `AOT_INTERP` |
| 10 | `aot_port_read` | `u64 aot_port_read(AotState *s, u32 port, u32 size)` | run IN |
| 11 | `aot_port_write` | `u32 aot_port_write(AotState *s, u32 port, u32 value, u32 size)` | run OUT |
| 12 | `aot_set_flags` | `u32 aot_set_flags(AotState *s, u32 flags)` | set the Guest flags for POPF, IRET and STI |
| 13 | `aot_interrupt` | `u32 aot_interrupt(AotState *s, u32 vector)` | enter a real mode interrupt handler |
| 14 | `aot_system` | `u32 aot_system(AotState *s, u32 op, u32 a, u32 b)` | run a protected mode instruction that needs descriptors or privilege: a segment load, a far call, jump or return, INT, IRET, POPF and STI. `AOT_SYSTEM_ROOM` changes nothing and asks whether the stack writes of PUSHA or ENTER can all finish. `runtime/aot_system.h` numbers them |

A write to translated bytes, a missing page and a port that native code may not use return `AOT_INTERP`. Nothing has changed then, and the interpreter runs the instruction. An instruction with several accesses therefore changes registers and flags after its last access. PUSHA and ENTER with a nesting level ask `AOT_SYSTEM_ROOM` before their first write.

## Status

| Value | Name | Meaning |
|---|---|---|
| 0 | `AOT_CONTINUE` | the slot did its work. A function of `--backend=c` returns it to go on at `eip` inside the Bank |
| 1 | `AOT_CHAIN` | go on in the function and label in `next`. Only C code built without `AOT_BANK` returns it |
| 2 | `AOT_INTERP` | the interpreter runs the instruction at `eip` |
| 3 | `AOT_LEAVE` | go on at `eip` |
| 5 | `BARTFILE_RESUME` | the instruction is done, find the address after it. Only `--backend=direct` returns it |

## State

The offsets in `AotState` are part of the interface. `runtime/aot_gen.h` and `frinc/bartfile.h` define them.

| Offset | Field | Holds |
|---|---|---|
| 0 | `r[8]` | the general registers |
| 32 | `eip` | the instruction pointer |
| 36 | `cc_dst`, `cc_src`, `cc_src2`, `cc_op` | the operands of the last flag result |
| 52 | `base[6]` | the segment bases |
| 76 | `sel[6]` | the selectors |
| 100 | `eflags` | the flags outside the last flag result |
| 104 | `next` | function and label for `AOT_CHAIN` |
| 108 | `steps` | the clocks left before the deadline. A repeated string takes more than one, every other instruction one |
| 112 | `df` | the string direction, 1 or -1 |
| 116 | `rs` | the distance between the program in the file and in memory |
| 120 | `ram_end` | code of a segmented real mode program reads RAM below this address in place. It is 0 with paging on |
| 124 | `store_from` | code stores in place from this address on, up to the word at 672 |
| 128 | `ok[6][2][3]` | the first refused offset of each segment, for reads and writes of 1, 2 and 4 bytes |
| 272 | `object[4]` | flat programs: the load address of each object that the code of the segment names |
| 288 | `mem` | the Guest RAM |
| 292 | | working cells of the back end `direct` |
| 488 | | the code address where the Bank left. It is 0 when `eip` and `steps` already hold the place |
| 500 | | the accepted functions, one byte for each |
| 504 | | the entries that code goes on to without the runtime, and their number of sets |
| 512 | | the page table: 1024 rows of 16 bytes with the page for reads, the page for writes and the distance to the host |
| 516 | | the window of planar video memory, with the start of the plane when only one takes writes |
| 520 | | the first address, the size and the distance to the host of the RAM that a flat program accesses in place. While the size is 0, the first word is the address of the linear page table, less the place of its first address, and the last holds bits 24 to 31 of the addresses in it, in place |
| 532 | | not 0 while DS, ES or SS of a flat program is not flat. Code then leaves at each block that another function reaches |
| 536 | | 32 addresses of stores that change no translated byte, though their page holds translated code. An address is at the index of its low 5 bits. Bits 30 and 31 hold the size, shifted right by 1 |
| 664 | | not 0 when code wrote a row of the linear page table |
| 668 | | the blocks that code goes on to without a search: 1025 rows of 8 bytes with the address and the code. In 16-bit code the selector shifted left by 16, with the offset, takes the place of the address. The row number is the upper 10 bits of the address times 9E3779B1h, and the row after it is tried too. All programs and objects share the rows, and each starts two rows after the one before it. After 80 of them the runtime wipes the rows and starts again at the first. A row holds only code that is accepted: the runtime wipes all rows when a function is no longer accepted. In a row for another program or another object, the code is `across` plus 2 for each link before its own |
| 672 | | segmented real mode programs: the end of the RAM that code stores to in place. The runtime sets both ends to the free RAM around SS:SP, between the accepted functions |
| 676 | | the number that turns the code address into a key of the entries at 504: the load segment, the code selector less the segment number, or the object number in bits 20 to 31 |
| 680 | | 16-bit protected mode: the only code selector for which the entries at 504 hold |
| 684 | | not 0 when code went on to another program or object: the slot plus 1, and for a flat program the number of the object in bits 20 and up. The runtime then takes that program and object as the ones that run |
| 688 | | not 0 while code can go on to another program |
| 692 | | not 0 while the program may write the VGA ports 3C4h, 3C5h, 3CEh and 3CFh |
| 696 | | 3DAh while the program may read that port, else 0 |
| 700 | | the mask that a flat program keeps in `t3`: bits 24 to 31 and the low 2 bits of an address. A word lies whole in the linear page table when its masked address equals the word at 528 |

The window of planar video memory is `VgaWindow` in `vga.h`, the first part of the VGA's own state. The registers of the sequencer and of the graphics controller live there once, for C and for code. Code finds it at 516 and calls nothing to read it. Three parts of it work without C:

| Access | In the Bank | In C |
|---|---|---|
| write of a byte | below `size`: every bit from the CPU. Below `masked`: write mode 0 without rotation and with function 0, with set/reset and the bit mask, write mode 1, and write mode 2 with function 0 | write mode 3, rotation, the functions AND, OR and XOR |
| write of a word | below `size16` | everything else |
| read | read mode 0 | read mode 1 |
| port write | the two index registers, sequencer 2 (map mask), graphics 0, 1 and 8 (set/reset, enable set/reset, bit mask), as a byte or as index and data in a word | every other register |
| port read | the retrace status at 3DAh, while the answer that the VGA worked out last still holds | every other register, and the first read after the status could have changed |

`size`, `masked` and `read` are 0 with chain 4, with odd/even, outside the memory map A0000h to AFFFFh, with the CPU's access switched off, with a VBE bank and in text mode. C works these limits out again when such a register changes. Code works out only what follows from the five registers it writes. The words at 692 and 696 are set when the runtime has proved that the program may use the ports: at the first access to a VGA port when the CPU's mode alone allows every port, else after the 16th, and 0 again when that proof ends. `hold` is the time from which the retrace status holds and the number of CPU clocks it holds for, 0 when it does not. While the window is closed, `cells` is 0 and every port write goes to C.

An access that is not in place looks up its page. A row holds a page only while the interpreter would read or write it as plain memory: a page with translated code or a device has no row for writes. When the row does not fit, code tries the window at A0000h, and the slot is last. A store to a page with translated code goes in place when its address is among the 32. The runtime adds an address after it proved that no function covers it, and drops it when its page becomes code of a program.

Code of a segmented real mode program goes on to another program without the runtime. The runtime writes the row after it made that change itself once. A link has 8 words: the accepted functions, the entries, the number of sets, its first row at 668, the load segment, the slot plus 1, the address of `x_arrive` in the other Bank and one unused word. `across` is a list of calls to `x_across`, one for each link, and the return address tells which link to take. `x_across` copies them into the working cells and jumps to `x_arrive`, which looks the address up in its own program. The address of `x_arrive` is 0 while the link is closed. The runtime closes all links when translated bytes may have changed or a program was loaded, moved or unloaded. Words 0, 1 and 2 of the jump table hold `x_leave`, `across` and `x_arrive`.

Code of a flat program goes on to another object of the same program in the same way. The link of an object has 8 words: the address of the object, its number in bits 20 and up, its first row at 668, the word for 684, and the four addresses of the objects it refers to. The word for 684 is 0 while the link is closed. `x_across` copies them and looks the address up again, as code of the new object. The runtime opens a link after it made that change itself once, for a program with at most 64 objects, and only between objects in the same 16 MB. It closes all links of the program when a mapping or the privilege level changes.

With paging, the RAM in place is the longest run of pages that are present, writable and open to level 3, already accessed and written, without translated code, and in the same order in host memory. Page managers hand out pages out of order, so the runtime puts the pages of the longest mapped run in order in host memory. The guest cannot see this: its page tables and physical addresses stay the same, and every access to a physical address, by the interpreter, the runtime or DMA, takes the host page from `cpui386_phys_to_host`. Two tables of 4096 half words, one for each direction, hold the order. Pages below 110000h never move. Every page goes back when the guest turns paging off or the machine resets, and after paging was turned off pages move again only after a reset. The runtime watches the page directory and the page tables of the 16 MB that hold the program like translated code. It searches them again only after a write to one of them, another page directory or DMA, and while the run can still grow.

The linear page table has 4096 rows of 8 bytes for the 16 MB that hold the program, with the distance to the host for reads and for writes. A distance of 0 means unknown. Code fills a row from the page table. The runtime clears the table when a mapping, the accepted pages or the address of the page table changes. The window is open while no VGA register changes a byte on its way. `BART_CHECK=1` closes both, the exact verifier closes the window.

A flat Bank has two routines that check a whole range once, `near_load` and `near_store`. Emitted code calls them by name. Words 7 and 8 of the Bank hold their link addresses for the verifier, and the loader leaves these two as they are. They are called with `t0` as the link, the address of the lowest byte in `a0` and the size less 1 in `t1`. `a0` returns the host address of that byte, or 0. They change `t1` and `t2` only, and `t2` holds its usual word again at the end. They answer 0 when the range crosses a page, when its page has no row for that access, or for a store to A0000h to BFFFFh. Loads have no test for that range: the page table never holds a row for video memory there. 0 is no fault: the single accesses then decide. The answer holds to the end of the block. Any port access and any call to `aot_system` ends it. An instruction with three or more accesses at fixed distances from one register, such as `pusha`, asks once for all of them and keeps the single accesses as its other path. `near_load_ss` and `near_store_ss` do this for the stack segment of an interrupt handler: they check its limit, add its base and go on to the other two. A Bank holds them only when it calls them.

## Bartfile, format 21

Both back ends of `frinc` write this layout for every kind of program, and one reader loads it. `frinc/bartfile.h` holds the constants and `frinc/bartfile-dos.c` reads the file.

| Part | Holds |
|---|---|
| Header, 80 bytes | magic, format, a CRC over the rest, size, CRC of the program, firmware version, number of segments and functions, size of the Bank |
| Kind, 4 words and 10 sizes | the kind of address, the load segment, the number of blocks and instructions, the size of each stream |
| Rows | for each segment its size and first function |
| Function CRCs | one CRC for each function, over the bytes of its code ranges as they are before loading |
| Streams | what the Bank does not tell about its blocks, the code ranges, the fixups, the jump targets and the operands read from Guest memory. The function CRCs leave those operands out |
| Bank | the code, last in the file, at an even offset |

| Kind | Address of a block | Used for |
|---|---|---|
| `paragraph` | segment from the load segment, offset | DOS programs and the DOS kernel |
| `selector` | code segment number, offset | 16-bit protected mode |
| `flat` | object number, 20-bit offset | 32-bit programs, with and without paging |

The value 4 is added to the kind when the code does not count Guest instructions (`frinc --clock=timer`). `s10` then holds the steps given and code only tests it. An interrupt handler asks the code to leave: it writes 0 to the saved `s10` and to `steps`. It may do so only while the program counter is between the first block and `enter`. Elsewhere `s10` belongs to C or holds data, and the handler tries again later. `enter`, `x_exit` and `built` are therefore the last assembly routines of such a Bank. The stream of lengths holds the number of Guest instructions of each block before the lengths of the block, in 4-bit parts: 15 means that another part follows. The Mac model needs `frinc.charge` beside the Bartfile, renamed to the CRC of the Bartfile in 8 hexadecimal digits and `.charge`, and refuses the file without it. The Device refuses every such file.

In a flat program each number of the fixup stream is the distance to the last fixup times 4, plus the object. The target stream then holds, for each segment, a count and that many triples of object, place and addend. The reader takes the addend from the word at that place in memory and has the load address of the object.

A block of a flat program can start with a marker for the data segments it needs: `0x8296` none, `0x831a` only ES, `0x839e` only DS. The entry then accepts the block while a segment it does not need is not flat.

A Bank runs at any 1 KB step of the window from `0x4a000000`. The loader adds the distance to the words at the start of the Bank: 7 entry addresses at 0, and the jump table from 128 up to the first block.

### A Bank of the C back end

The Bank holds one tile for each entry, the functions that the cross compiler made, and the code at the border between them.

| Part | Holds |
|---|---|
| Tile of an entry | three instructions: load the label, load the state, jump to the function. The file counts it as one block with one instruction, so the interpreter enters only here |
| Tile of an interpreted entry | one call that leaves with `AOT_INTERP` |
| Border | saves the fixed registers, calls the function and stores its result. `AOT_CONTINUE` looks the next address up in the Bank, every other status leaves it |
| Shared routines | none. The size of that stream is 0 |
| Entry addresses | the word for a jump from another Bank is 0, so other programs never link into this one |

The code ranges of every function are in the stream of code ranges.

A Bank holds at most 1.75 MB with this back end. Above that `frinc` leaves out the largest functions first and prints how many. A function left out has one interpreted entry.

## Other functions

These are linked into a Bank made with `--backend=c`. The back end `direct` writes its own code for them. A Bank has no writable data and no table with an address in it, because it moves when it is loaded. The linker script refuses both. `divide.c` in the working folder holds the 32-bit divisions for that reason.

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
| `aot_cc_inline` | `u32 aot_cc_inline(u32 d, u32 s1, u32 s3, u32 op, int all)` | compute flags for a constant operation | inline code in the header |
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

The C code of `qgen-emit` uses them.

| Macro | Does | Kind | Return codes |
|---|---|---|---|
| `LOAD` | read registers from `AotState` | inline code in the header | none |
| `WRITE_BACK_AND_RETURN` | write registers to `AotState` and return | return to the runtime | the code set before |
| `COUNT` | count the instructions of a block | inline code in the header | none |
| `FIP` | mark the current Guest instruction, and count its step with `AOT_PAGED` | inline code in the header | none |
| `TAIL` | with `AOT_PAGED`, leave before a block near the end of a page or with more instructions than steps left | return to the interpreter | `AOT_INTERP` |
| `SEG` | check an offset against the segment limit | return to the interpreter | `AOT_INTERP` |
| `SEG_NONE` | leave when the segment is unknown | return to the interpreter | `AOT_INTERP` |
| `LEAVE` | leave with `eip` already set | return to the runtime. In a Bank, return to the border | `AOT_LEAVE`, in a Bank `AOT_CONTINUE` |
| `JUMP_OUT` | leave to an address without a label | return to the runtime. In a Bank, return to the border | `AOT_LEAVE`, in a Bank `AOT_CONTINUE` |
| `CHAIN` | continue in another translated function | return to the runtime. In a Bank, the same as `JUMP_OUT` | `AOT_CHAIN`, in a Bank `AOT_CONTINUE` |
| `LEFT` | in a Bank, note how many instructions of the block are left, so that `INTERP` gives them back to the budget | inline code in the header | none |
| `BACK` | jump back, or leave without steps left | inline code in the header | `AOT_LEAVE` |
| `INTERP` | leave before a Guest instruction | return to the interpreter | `AOT_INTERP` |
| `NATIVE_IRET` | run IRET | call into the runtime | `AOT_LEAVE`, `AOT_INTERP` |
| `NATIVE_INT` | enter a real-mode interrupt handler | call into the runtime | `AOT_LEAVE`, `AOT_INTERP` |
| `NATIVE_POPF` | run POPF | call into the runtime | `AOT_LEAVE`, `AOT_INTERP` |
| `NATIVE_STI` | run STI | call into the runtime | `AOT_INTERP` |
| `AOT_READ` | call a read and test its status | return to the interpreter | `AOT_INTERP` |
| `AOT_WRITE` | call a write and test its status | return to the interpreter | `AOT_INTERP` |
| `PORT_READ` | run IN | call into the runtime | `AOT_LEAVE`, `AOT_INTERP` |
| `PORT_WRITE` | run OUT | call into the runtime | `AOT_LEAVE`, `AOT_INTERP` |
| `REP_SLOT` | run a repeated string instruction | call into the runtime. | `AOT_INTERP` |
| `SET_FLAGS` | set the Guest flags | call into the runtime | `AOT_INTERP` |
| `SET16` | write the low half of a register | inline code in the header | none |
| `AOT_REFUND` | take back the step of an interpreted instruction | inline code in the header | none |
| `AOT_NI` | count native instructions | inline code in the header | none |
| `RS` | segment distance between Translation and loaded program | inline code in the header | none |
