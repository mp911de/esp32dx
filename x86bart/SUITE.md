# BART

BART turns a whole Guest program into native code for the Device. This page says what BART is, what is decided and what is built. The order of work is in [PLAN.md](PLAN.md).

## The parts

Each part is a C program with a stored file between it and the next. The commands are in [CLI.md](CLI.md).

| Part | Job |
|---|---|
| CLE | Reads a Guest program and writes its CLE file: what the program is. |
| QGen | Reads the CLE file and writes the Translation IR: what its code does. |
| LISA | Applies a Tier to the Translation IR. |
| FRINC | Takes the CLE file and the Translation IR and writes the Bartfile. |

## Decisions

The owner made these. The records are [requirements.adoc](../docs/requirements.adoc) and ADR [0009](../docs/adr/0009-x86-translation-through-c.md), [0010](../docs/adr/0010-bart-is-three-parts-with-a-stored-ir.md), [0011](../docs/adr/0011-lisa-optimizes-in-tiers.md) and [0012](../docs/adr/0012-one-translator-for-all-guest-code.md).

| Topic | Decision |
|---|---|
| Parts | Four parts, each in C. No new Python in the pipeline. |
| Translation | The whole program is translated. Nothing is picked by profiling, and no recorded run is needed. |
| QEMU | QEMU 8.0.5 decodes the x86 code. Its code is not changed. Our glue links against it. An upgrade is not planned. |
| Translation IR | A stored text file. It carries no QEMU types. It may carry QEMU's `cc_op` numbers and register names. |
| CLE file | Binary, with no magic and no version. The layout is in [DESIGN.md](cle/DESIGN.md). |
| FRINC | It takes the CLE file and the Translation IR. The Translation IR names its CLE file by CRC. No tool compares the two yet. |
| Back end | A switch on `frinc`: `--backend=c` through the cross compiler, or `--backend=direct`. |
| Tiers | LISA applies Passes in Tiers, Fusion included. The Tiers are named in `lisa/tiers.def`. Tier `none` applies no Pass, and `--tier 0` selects it. The baseline comes first. |
| Pass acceptance | Each Pass is accepted on all inputs by the rules of ADR 0011. |
| Scope | Every kind of Guest program: plain DOS programs, drivers, the DOS kernel, boot code, Windows in 16-bit and 32-bit protected mode. All through QGen. The first step is plain DOS COM and MZ. |
| EMM386 | Native code runs with DOS low or high, with and without EMM386. In V86 mode this holds for every DOS program, not only for the DOS kernel. |
| Hard limit | The baseline needs at most 8 RISC-V instructions per x86 instruction. With Tiers at most 4. Both hold for the instructions run and for the instructions in the module, checks included. |
| Size | A Translation stays in proportion to its program. Banks are never split to meet a limit. |
| Stale code | A Translation that no longer matches the code in Guest memory is never run. The interpreter runs that code. |
| Speed | Speed is stated only from paired runs on the Device. |
| Tiny386 | A change to the CPU structure of tiny386 is the owner's call. |

### Bartfile

| Topic | Decision |
|---|---|
| One file | One Bartfile per Guest program, `win.exe.bart` for `win.exe`, however large. It holds one or more Banks. |
| Sizes | Every size is one unsigned 32-bit integer. A limit is a tuning value and not part of the format. |
| Integrity | One CRC in the header over everything after the header. A Bartfile is valid as a whole or not at all. |
| Program | The header holds a CRC of the Guest program and the firmware version. The Device checks the firmware version. It does not check the CRC of the Guest program. A function runs only while its own bytes in Guest memory match. |
| No signature | No keys, no signing, no cryptography. |
| No program bytes | A Bartfile holds no copied bytes of the Guest program, recognition samples included. |
| Place | The files lie directly in `/sdcard/bart/cache`. The reader does not look into subfolders. The place is the same for every Disk image. |
| Entry map | It stays in memory while in use, as small as possible. The least recently used one goes first. |

## What is built

Checked against the code. The state of each command against its contract is in the State table of [CLI.md](CLI.md).

| Thing | State | Where |
|---|---|---|
| CLE | Built for COM and MZ, with LZEXE, PKLITE, DIET, UPX, aPACK, WWPack, AINEXE, UCEXE, EXEPACK, SLR and ProPack, for flat drivers and ROMs with `--format driver` and `--format rom`, for Windows NE programs, for the 32-bit code objects of LE, W3, PMW1 and CauseWay 3P files, compressed 3P included, and of programs bound to DOS/4G or DOS/4GW with `--format le`, for the DOS kernel with `--format kernel`, and for IO.SYS of MS-DOS 6.22 with `--format boot`. The CLE file holds the CRC-32 of the program file. An MZ file that also holds LE, W3, PMW1 or 3P is read as LE only with `--format le`. | `cle/`, program `cle/clets.c` |
| QGen, x86 to Translation IR | Built for 16-bit real mode. No QEMU patch is applied. The line `cle` of the Translation IR, before `range`, holds the CRC-32 of the CLE file in eight hex digits, the value in the last 4 bytes of that file. QGen always writes it and LISA keeps it. The reader of the library `ir` also takes a file without it, such as the fixtures of LISA. | `qgen/src/glue.c`, `qgen/src/adapter.c` |
| QGen, Translation IR to C | Built as the program `qgen-emit`. CLI.md has no such tool. When a divide fails, the code hands the interpreter the address of the divide. The test `lisa.divide` checks this on the Mac. | `qgen/src/emit.c`, `qgen/src/emit-main.c` |
| Translation IR format | Built as the library `ir`. QGen and LISA link it. `count` takes one step for each Guest instruction of a joined block, as the interpreter does. `covers` marks a code range that a block holds from elsewhere. The reader refuses this mark in a program with segments. `built` names one move that the program builds as code at run time. The Tier `built` writes it. The direct back end makes its fast loop from it and prints one line on stderr when the block for such code has no `built`. `fetch` reads an operand of the instruction from the bytes of the program in Guest memory. `fetch_to` reads a relative operand the same way and gives the address it names. `place` makes a pointer from a linear address, and `peek` reads through it without a range check. The function CRC leaves these bytes out. The block with key `ffff0000` of a DOS program runs code that the program built. `qgen-emit` lists each code range of a function, its blocks and their marks. The check for changed code compares these ranges only. | `ir/` |
| LISA | Built. 252 Passes: 97 change the Translation IR, 155 only report. Eight Tiers hold the Passes that change, eleven survey Tiers the ones that report. No Tier holds all Passes that change. The Tier `loops` changes nothing in a program with segments, because its Passes are checked for RAM below `0xa0000` only. No Translation with a Tier has been measured. | `lisa/passes/`, `lisa/passes.def`, `lisa/tiers.def`, `lisa/tier.c` |
| LISA items | Each Pass comes from one idea in a source, such as QEMU, Bochs or a paper. The ideas are listed with their Pass. | `lisa/items.adoc`, `lisa/items/` |
| LISA checks | Built. `firmware/tools/check-host.sh` runs them as the host check `lisa`. Each Pass has one input it must match and one it must leave alone. Each Pass of the Tier `loops` also has an input with segments that it must leave alone. A Pass that changes is also run twice, and CBMC compares its input block with its output block for every register value, with one broken variant that must fail. A finished proof is kept in the build folder under a hash of its input, the proof sources and the CBMC version, and runs again only when one of them changes. It also compares the registers, the steps and the `insn` mark at every store, and at every load that can fault. A load can fault unless earlier stores of the block cover all its bytes and it lies below the end of RAM at `0xa0000`. For a block that joins others, the proof steps through the input blocks until both have taken the same number of steps. It cannot model `div`, `idiv`, `rcl` and `rcr`. The items are checked against the Passes, and clang-tidy runs. | `lisa/CMakeLists.txt`, `lisa/test.c`, `lisa/fixtures/`, `lisa/proofs/`, `tests/check-lisa.py` |
| FRINC | Built with two back ends for every kind of program. The row "Back end `direct`" describes that one. `--backend=c` writes the code with the emitter of `qgen-emit`, compiles it with the cross compiler, links it and packs the same Bartfile. [ABI.md](ABI.md) describes its Bank. The reader of the library `ir` refuses a block that starts outside the range. The program named `frinc` still reads program files for `tests/frinc.py`, which is the job of `clets`. | `frinc/frinc.c`, `frinc/direct.c`, `frinc/main.c` |
| Bartfile | Built. Format 21, described in [ABI.md](ABI.md): a header, one row per segment, one CRC per function, streams that describe the code, and one Bank. Three kinds of address cover DOS programs, 16-bit protected mode and 32-bit programs. The CRC covers everything after the CRC field, so also the CRC of the program and the firmware version in the header. A program is recognised in memory by CRCs over its functions. A function runs only while its bytes match its CRC. The reader keeps an index of about 1/100 of the expanded address tables. | `frinc/bartfile.h`, `frinc/bartfile-dos.c`, `modules/dos-bartfile.h` |
| Program bytes | A Bartfile holds none. | `frinc/frinc.c`, `modules/dos-bartfile.h` |
| Runtime | Built. It enters and leaves translated code and checks memory access. The check for changed code follows all ranges of a function. | `runtime/aot_run.h`, `runtime/aot_gen.h` |
| V86 mode, EMM386 | Built. In V86 mode native code runs when the IOPL is 3 and the first 768 KB are mapped to themselves, present, writable, accessed and dirty. An accepted map is checked again after the TLB is cleared, a refused map also after each exit from V86 mode. In the HMA a function runs when each page of its code ranges is mapped to itself. The test `enter` of the Mac emulator checks both. It also compares `POPF`, `IRET` and `STI` in V86 mode, and these and `INT` in real mode, with the interpreter for each IOPL, interrupt flag and NT flag on the stack. `INT` in V86 mode goes to the interpreter. An `IRET` in V86 mode whose stack page is missing reports the same fault and address as the interpreter. `firmware/tools/check-host.sh` runs `enter` and `smc-notify` as the host check `runtime`. The speed under EMM386 is not measured on the Device. | `runtime/aot_run.h`, `modules/map.h`, `modules/hma.h`, `tests/enter.c` |
| Loader on the Device | Built in the firmware variants with `+bart`. The arena is 2 MB of PSRAM. A program takes one block of it in steps of 1 KB: its tables, header and streams, then its Bank. The 4 MB window from `0x4a000000` shows the arena between 1 MB and 3 MB, all the time, so every address within 1 MB of a Bank stays mapped. The rest of the window shows page 0 of the arena, whose first 1 KB holds the runtime ABI table. A second task reads and checks a file while the Guest goes on. When a program does not fit, it takes the block whose programs ran the fewest Guest instructions lately, and only if it ran a quarter more than they did together. A program that had to yield comes back only if it also ran 4 more instructions for each byte of its file. When there is none, the new program waits 1 million instructions and is interpreted. | `modules/p4/loader.c`, `modules/bartfile-arena.h`, `modules/dos-bartfile.h` |
| Firmware | The variants with `+bart` contain the runtime. | `firmware/components/machine/translation.cmake` |
| Protected mode | 16-bit protected mode is built in QGen for Windows NE programs: `clets` writes a CLE file with segments, `qgen` translates each segment and writes Translation IR with a `segments` line. Segment loads, far calls and far returns are translated as system operations, which call `aot_system` of the runtime. Every instruction with a byte the Windows loader changes is left to the interpreter. `frinc` builds a Bartfile from this IR. The Mac emulator loads every Bartfile of its modules folder and runs the translated code of a segment at privilege level 3 with paging on. Translated code takes one step per instruction, as the fast path of the interpreter does. It hands an instruction to the interpreter where the interpreter leaves its fast path: a block that reaches the last 15 bytes of a page, a memory access that crosses a page or is not plain RAM, and a block with more instructions than steps left before the deadline. The deadline is checked once per block, at its start. A store into translated bytes is also left to the interpreter. A function waits until all pages of its code ranges are marked accessed. Until then the interpreter runs its instructions. 32-bit protected mode is built in QGen for the Windows 386 drivers, which are LE and W3 files. `clets --format le` makes one segment of each 32-bit code object. The Translation IR has the line `segments N flat32`, and the key of a block is the segment number times `0x100000` plus the offset in the object. A service call with INT 20h is one block of 6 bytes. The VMM replaces it with an indirect call or jump, and the block runs that one natively. Until then the interpreter runs it. Segment loads are system operations here too. String instructions with REP and every instruction with a byte the loader changes are left to the interpreter. The Mac emulator runs this code at privilege level 0, with or without paging. `DOOM.EXE` runs there without paging. Programs bound to PMODE/W, compressed by PMWLITE or not, run there too. A program bound to CauseWay runs at privilege level 3 with paging on. A program runs a function at privilege level 3 only when each page it holds of that function is open to level 3. Pages first accepted at level 0 are checked again at the first entry from level 3. The test `le-patch` compares this with the interpreter. | `cle/ne.c`, `cle/le.c`, `cle/pmw1.c`, `cle/causeway.c`, `qgen/src/glue.c`, `qgen/src/adapter.c`, `frinc/frinc.c`, `modules/dos-bartfile.h`, `runtime/aot_gen.h`, `emulator/arm64/guest.py` |
| Code starts | QGen follows the code from the entries of the CLE file, or from a start list. It also follows a near jump or call through a table of offsets in the code segment, when every path to it compares the index with a constant upper limit. It reads back over jumps, moves, pushed values and memory cells. After an interrupt it takes every register as unknown but SP, SS and CS. A value that the code pushed before the interrupt and pops after it is still known. INT 25h and 26h leave one word on the stack. After a call it takes AX and SP as unknown, because the called code may end with `ret n`. A value pushed before a call and popped after it is therefore not followed. It assumes that a call changes no other register, and that neither a call nor an interrupt changes a value on the stack that the code reads back through BP or a pop. The table entries within that limit become starts. A handler becomes a start when the code stores its constant offset into an interrupt vector. Its segment is the one the same block stores. A handler also becomes a start when the code sets it with INT 21h, a known AH of 25h and a constant DX. Its segment is DS. When either segment cannot be read, it is the CS of that block. Vectors that the PC defines as data pointers are left out. A function also becomes a start when code names it in an immediate operand. This is a relocated segment and an offset at most two instructions apart, or an offset alone in the segment of that code. An offset alone counts only directly behind other code or a return or jump, with zero bytes and NOPs skipped. The code at the address must decode up to a return, an indirect or far jump, a known function or an interrupt of the floating point emulator. It must not hold an invalid instruction or a zero word, and it must not run into the middle of a known function. A relocated segment behind an offset in bytes that no known code covers names a function in the same way, and there the code may also end at any known start. A relocated segment with an offset may also name an instruction inside known code. Such a start may be wrong. It then costs bytes only, because the reader enters code only at addresses the program reaches. When the starts from operands make the translation fail, QGen translates the program without them. Segmented programs get no such starts. An operand that the program patches is read from Guest memory: a constant offset in the code segment that the code stores to, or in a flat program an address inside an instruction. When a function writes constant bytes with gaps through one pointer and one of its writes is a return, QGen takes each run of bytes that decodes to whole instructions as a template. One block tests the bytes at CS:IP against the templates and runs them. Other bytes go to the interpreter. QGen does not read on after INT 20h, or after INT 21h with a known AH of 00h, 31h or 4Ch. It reads no recorded run. The tools that built Wolf3D and TopBench modules from recordings are deleted, so no module of them can be built. | `qgen/src/glue.c`, `qgen/src/adapter.c`, `qgen/src/table.c`, `qgen/src/vector.c` |
| Back end `direct` | Built for every kind of program. It writes RISC-V machine code from the Translation IR without the cross compiler's optimizer. A 32-bit program has one Bartfile. With paging on the reader sets `ram_end` to 0, and code finds plain memory through the page table of the interpreter. | `frinc/direct.c`, `frinc/direct-*.c` |
| Ratio Gate | The code is there. Its inputs are gone, so it does not run. | `tests/ratio/` |

## Checks of the back end `direct`

| Check | What it compares |
|---|---|
| `tests/verify-direct.py BUILD CLE IR --all` | runs every block of a program in the RISC-V model against the same Translation IR in C, with registers, flags, memory and steps. It also plants one wrong instruction, which must be found |
| `tests/fold.c` | the Gate `fold`. What the emitter makes of shifts, OR and masks against the direct result, for a mask with a gap and for 2 million seeded random values, with 16-bit and 32-bit registers |
| `tests/check-bartfile-map.py BUILD FILE.bart` | the index of the reader against the expanded tables, for every key and every code address, and its size |
| `emulator/arm64/check.py APP` | builds the emulator, then compares one translated run of the script in `software/APP` with the interpreter at the same CPU step ends. The Mac build of the interpreter is compiled with `FLAGS_LIKE_TRANSLATIONS`. It changes only the overflow flag of SHR, SHLD and SHRD with a count above 1, which the 386 leaves undefined. RAM, video memory, clocks and the picture after each script line must be equal. No step may end later after its deadline than the longest forward path in the Translation IR of the Bartfiles that ran, plus 18 clocks for a string instruction. Translated code must have run, and the Bartfile of the program itself where there is one. The record and `proof.png` stay in `records/APP` and are used again until the emulator, a BIOS, the disk, the script, the Translations or the checker change. A planted wrong instruction and a planted late step must be reported for each app with a flat Bartfile, again when its record changes. The wrong instruction is the first of up to 16, spread over the flat code that ran, that runs and changes RAM, video memory or clocks at the end of the run. A wrong value that is overwritten before the end is not seen |
| `tests/check-late.py BUILD CASES` | the Gate `late`. Hypothesis picks a program of `tests/glue.c`, a clock for an interrupt and a slice length. The interrupt may be raised no later than the longest forward path of the Translation IR plus 18 clocks. Registers, flags, memory and the clock of the delivery must equal the interpreter's. The Gate runs the same cases each time. `--search` picks new ones, keeps a failure under `BUILD/hypothesis` and tries it first on the next run |
| `BART_CHECK=1` with the Mac emulator | every run of a protected mode program against the interpreter, with registers, flags and stores. The report counts `checked` and `mismatches`. `check.py` starts it when RAM, video memory or clocks differ, to name the block. It does not compare real mode programs, ports, video memory, in-place RAM access, a store that only the interpreter makes, or segment limits and rights |
| `tests/check-random.py BUILD PROGRAMS` | the Gate `random`. Hypothesis draws random programs, 16-bit and 32-bit flat, of up to 110 snippets: arithmetic with carry, shifts and rotates, MUL and DIV with faults, strings, the stack, segment loads, and readers of flags after writers of flags. Registers, flags, data, faults and clocks of each snippet must equal the interpreter's at 11 slice lengths. Flags the 386 leaves undefined are masked where the two differ. Each run takes a new seed and prints it. `--seed N` repeats a run. A failure is reduced, printed as assembly and kept under `BUILD/random`, and later runs try it first until it passes. |
| `BART_ARENA=31` with the Mac emulator | the arena and the window of the Device. This is the default. A larger number of pages holds all programs at once |

| Program | Bartfile bytes | Arena pages, tables and file + Bank |
|---|---|---|
| Wolf3D | 197,266 | 1 + 3 |
| MS-DOS 6.22 kernel | 174,510 | 1 + 3 |
| Doom | 480,902 | 2 + 7 |
| WIN386 | 715,920 | 5 + 9 |
| MWBACKUP | 718,010 | 7 + 8 |
| USER | 475,832 | 4 + 6 |
| GDI | 365,794 | 2 + 5 |
| KRNL386 | 206,132 | 1 + 3 |
| COMMDLG | 154,422 | 1 + 3 |
| SHELL | 86,420 | 1 + 1 |
| PROGMAN | 58,064 | 1 + 1 |
| WINA20 | 12,228 | 1 + 1 |
| VFINTD | 6,202 | 1 + 1 |

## Findings that steer the work

All of these were measured on the Mac. The inputs are gone, and no figure is repeatable. Figures are RISC-V instructions per x86 instruction unless the line says otherwise.

| No. | Finding |
|---|---|
| 1 | QGen hands over about 4.8 operations per x86 instruction and adds none. |
| 2 | Modules built through C and GCC ran 16 to 25 and held 13 to 25. |
| 3 | Memory access in place, with a lookup of constant cost for translated code, brought the run figure of Wolf3D to about 5 and of TopBench to about 9. The modules grew. |
| 4 | GCC decides where the Guest registers live. Recovery after a fault therefore needs code or stored state at each access. |
| 5 | Six attempts to shrink the module figure with GCC stayed above 15. |
| 6 | A direct emitter prototype with fixed registers reached 7.0 in the module for FC and Wolf3D, and 7.4 run for Wolf3D. FC ran 16.1, because it is entered once per 12 x86 instructions. The prototype no longer exists. |
| 7 | QGen takes data for code in some programs, seen in MEM and TopBench. |
| 8 | The utilities lose most of their run figure to entering and leaving translated code. |
| 9 | EMM386 cost Wolf3D 3% in the interpreter and gave no speedup. |

## Open points

| Point | State |
|---|---|
| How the limits are measured | The inputs of the ratio Gate are gone. `tests/ratio` still holds the code. No method is agreed. |
| Stack loads in a joined loop | A load from the stack that repeats a value stored in the same round stays. To drop it, a Pass must know that no store in between reaches that address and that the stack is RAM below `0xa0000`. The Translation IR shows neither. |
| Baseline back end | Whether the direct emitter becomes the baseline is not decided. |
| Code discovery | QGen takes data for code. It does not follow a table when the limit comes from a mask or from data, or is a signed compare. It does not follow a table in another segment or a table of far addresses. It does not follow a table when a call or an interrupt between the comparison and the jump makes the index unknown. INT 2Ah with AH 82h is the exception: DOS defines that it returns nothing, so QGen keeps every register but AX. That is how it follows the INT 21h dispatch of the DOS kernel. It takes a wrong start when a handler lies in another segment that QGen cannot read. How code starts are found without a recorded run is [issue 0003](docs/issues/0003-find-code-starts-without-a-recording.md). |
| Small programs | Entering and leaving translated code costs the utilities most of their run figure. |
| tiny386 CPU structure | A change is the owner's call. None is decided. |
| Tools | The tools are not built to CLI.md. Its State table lists each gap. |
| Bartfiles at run time | Real mode and protected mode programs are active together, a real mode program at up to three places. When the arena is full, the programs that ran the fewest instructions lately yield. The Windows programs with MWBACKUP need 62 pages, the arena has 30. |
| Entry lookup | The size and form of the table from a Guest address to its entry is [issue 0002](docs/issues/0002-tune-the-entry-lookup.md). |
| Guest code patches | Moving two tiny386 patches into LISA Passes is [issue 0001](docs/issues/0001-move-guest-code-patches-to-lisa.md). |
| DOS programs inside Windows | They run in V86 mode. Native code runs there only if Windows maps the first 768 KB to themselves. This is not tested. |
