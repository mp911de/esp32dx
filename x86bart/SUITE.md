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
| Code ranges | A row of the range table of the DOS kernel module holds an end address below 2 MiB and the number of the next row. A module has at most 2048 rows. |
| Kernel module reference | `bhma.bin` of `MSDOS.SYS` on the emulator disk layer `5a9f547b` has the SHA-256 `ec566bdcf3412decea4e721cf6435503bca72b317abbae34915729a669ad443b` with firmware version 0.1.0 and the toolchain `esp-15.2.0_20251204`. Both are part of the bytes. A change to `frinc/kernel.c` that must not change the module is checked with `shasum -a 256`. |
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
| Program | The header holds a CRC of the Guest program and the firmware version. The Device checks both. A program with another CRC is interpreted. |
| No signature | No keys, no signing, no cryptography. |
| No program bytes | A Bartfile holds no copied bytes of the Guest program, recognition samples included. |
| Place | `bart/cache` mirrors the Guest path: `bart/cache/win/win.exe.bart` for `C:\WIN\WIN.EXE`. The place is the same for every Disk image. |
| Entry map | It stays in memory while in use, as small as possible. The least recently used one goes first. |

## What is built

Checked against the code. The state of each command against its contract is in the State table of [CLI.md](CLI.md).

| Thing | State | Where |
|---|---|---|
| CLE | Built for COM and MZ, with LZEXE, PKLITE, DIET, UPX, aPACK, WWPack, AINEXE, UCEXE, EXEPACK and SLR, for Windows NE programs, for the 32-bit code objects of LE, W3, PMW1 and CauseWay 3P files, compressed 3P included, and of programs bound to DOS/4G or DOS/4GW with `--format le`, and for the DOS kernel with `--format kernel`. The CLE file holds the CRC-32 of the program file. An MZ file that also holds LE, W3, PMW1 or 3P is read as LE only with `--format le`. | `cle/`, program `cle/clets.c` |
| QGen, x86 to Translation IR | Built for 16-bit real mode. No QEMU patch is applied. The line `cle` of the Translation IR, before `range`, holds the CRC-32 of the CLE file in eight hex digits, the value in the last 4 bytes of that file. QGen always writes it and LISA keeps it. The reader of the library `ir` also takes a file without it, such as the fixtures of LISA. | `qgen/src/glue.c`, `qgen/src/adapter.c` |
| QGen, Translation IR to C | Built as the program `qgen-emit`. CLI.md has no such tool. When a divide fails, the code hands the interpreter the address of the divide. The test `lisa.divide` checks this on the Mac. | `qgen/src/emit.c`, `qgen/src/emit-main.c` |
| Translation IR format | Built as the library `ir`. QGen and LISA link it. `count` takes one step for each Guest instruction of a joined block, as the interpreter does. `covers` marks a code range that a block holds from elsewhere. The reader refuses this mark in a program with segments. `qgen-emit` lists each code range of a function, its blocks and their marks. The check for changed code compares these ranges only. | `ir/` |
| LISA | Built. 251 Passes: 96 change the Translation IR, 155 only report. Seven Tiers hold the Passes that change, eleven survey Tiers the ones that report. No Tier holds all Passes that change. The Tier `loops` changes nothing in a program with segments, because its Passes are checked for RAM below `0xa0000` only. No Translation with a Tier has been measured. | `lisa/passes/`, `lisa/passes.def`, `lisa/tiers.def`, `lisa/tier.c` |
| LISA items | Each Pass comes from one idea in a source, such as QEMU, Bochs or a paper. The ideas are listed with their Pass. | `lisa/items.adoc`, `lisa/items/` |
| LISA checks | Built. `firmware/tools/check-host.sh` runs them as the host check `lisa`. Each Pass has one input it must match and one it must leave alone. Each Pass of the Tier `loops` also has an input with segments that it must leave alone. A Pass that changes is also run twice, and CBMC compares its input block with its output block for every register value, with one broken variant that must fail. A finished proof is kept in the build folder under a hash of its input, the proof sources and the CBMC version, and runs again only when one of them changes. It also compares the registers, the steps and the `insn` mark at every store, and at every load that can fault. A load can fault unless earlier stores of the block cover all its bytes and it lies below the end of RAM at `0xa0000`. For a block that joins others, the proof steps through the input blocks until both have taken the same number of steps. It cannot model `div`, `idiv`, `rcl` and `rcr`. The items are checked against the Passes, and clang-tidy runs. | `lisa/CMakeLists.txt`, `lisa/test.c`, `lisa/fixtures/`, `lisa/proofs/`, `tests/check-lisa.py` |
| FRINC | Built for a program with segments, which is a Windows NE program or an LE or W3 program, and for the MS-DOS 6.22 kernel. `frinc` writes the code with the emitter of `qgen-emit`, compiles it with the cross compiler, links it and packs the Bartfile. For the kernel it writes the older module format in place of a Bartfile. It refuses every other program without segments. It also refuses a kernel whose Translation IR has a block without an entry in the entry table, a block that reaches outside the kernel, or an interrupt shadow that leaves its function. An interrupt shadow is a `STI` or a load of SS together with the next instruction. The reader of the library `ir` refuses a block that starts outside the range. The program named `frinc` still reads program files for `tools/frinc.py`, which is the job of `clets`. | `frinc/frinc.c`, `frinc/kernel.c`, `frinc/main.c` |
| Bartfile | Built for a program with segments. The layout is in `frinc/bartfile.h`: a header, one row per code segment, the translated byte ranges with 32-bit offsets, the entry map, one row per function with its address, its ranges and a CRC over them, and one Bank. The format is 4. Its header marks a flat 32-bit program. The CRC covers everything after the CRC field, so also the CRC of the program and the firmware version in the header. A segment of an NE program is recognised in memory by a CRC over its translated bytes. An object of an LE program is found by its linear address, and a function of it runs only while its bytes match its CRC. The module of the DOS kernel has an 80-byte envelope that holds one CRC-32 and the firmware version. It has a table of code ranges, one row for each function and one more for each further range of it. A row holds an end address below 2 MiB and the number of the next row, below 2048. `frinc` refuses more than 2048 rows. | `frinc/bartfile.h`, `frinc/kernel.c`, `modules/ne-blocks.h`, `modules/envelope.h` |
| Program bytes | A Bartfile holds none. The module of the DOS kernel holds a copy of the program image. This breaks the Bartfile decision. | `modules/module.h`, `modules/catalog.h` |
| Runtime | Built. It enters and leaves translated code and checks memory access. The check for changed code follows all ranges of a function. The boot code in `modules/boot-guard.h` does not: at a function with more than one range it unloads the boot module, and the interpreter runs from there. | `runtime/aot_run.h`, `runtime/aot_gen.h` |
| V86 mode, EMM386 | Built. In V86 mode native code runs when the IOPL is 3 and the first 768 KB are mapped to themselves, present, writable, accessed and dirty. An accepted map is checked again after the TLB is cleared, a refused map also after each exit from V86 mode. In the HMA a function runs when each page of its code ranges is mapped to itself. The test `enter` of the Mac emulator checks both. It also compares `POPF`, `IRET` and `STI` in V86 mode, and these and `INT` in real mode, with the interpreter for each IOPL, interrupt flag and NT flag on the stack. `INT` in V86 mode goes to the interpreter. An `IRET` in V86 mode whose stack page is missing reports the same fault and address as the interpreter. The V86 flag checks of `POPF`, `IRET` and `STI` run for `kernel-gen.h` too. `firmware/tools/check-host.sh` runs `enter` and `smc-notify` as the host check `runtime`. The speed under EMM386 is not measured on the Device. | `runtime/aot_run.h`, `modules/map.h`, `modules/hma.h`, `tests/enter.c` |
| Loader on the Device | Not built. | |
| Firmware | The firmware build does not contain the runtime. | |
| Protected mode | 16-bit protected mode is built in QGen for Windows NE programs: `clets` writes a CLE file with segments, `qgen` translates each segment and writes Translation IR with a `segments` line. Segment loads, far calls, far returns and every instruction with a byte the Windows loader changes are left to the interpreter. `frinc` builds a Bartfile from this IR. The Mac emulator loads every Bartfile of its modules folder and runs the translated code of a segment at privilege level 3 with paging on. Translated code takes one step per instruction, as the fast path of the interpreter does. It hands an instruction to the interpreter where the interpreter leaves its fast path: a block that reaches the last 15 bytes of a page, a memory access that crosses a page or is not plain RAM, and a block with more instructions than steps left before the deadline. The deadline is checked once per block, at its start. A store into translated bytes is also left to the interpreter. A function waits until all pages of its code ranges are marked accessed. Until then the interpreter runs its instructions. The Device does not load a Bartfile. 32-bit protected mode is built in QGen for the Windows 386 drivers, which are LE and W3 files. `clets --format le` makes one segment of each 32-bit code object. The Translation IR has the line `segments N flat32`, and the key of a block is the segment number times `0x100000` plus the offset in the object. A service call with INT 20h is one block of 6 bytes for the interpreter. String instructions with REP, INT 20h, segment loads and every instruction with a byte the loader changes are left to the interpreter. The Mac emulator runs this code at privilege level 0, with or without paging. `DOOM.EXE` runs there without paging. Programs bound to PMODE/W, compressed by PMWLITE or not, run there too. A program bound to CauseWay runs at privilege level 3 with paging on. For the DOS kernel the Mac emulator uses `clets`, `qgen`, `lisa` with Tier `loops`, and `frinc`. | `cle/ne.c`, `cle/le.c`, `cle/pmw1.c`, `cle/causeway.c`, `qgen/src/glue.c`, `qgen/src/adapter.c`, `frinc/frinc.c`, `modules/ne-blocks.h`, `runtime/aot_gen.h`, `emulator/arm64/guest.py` |
| Code starts | QGen follows the code from the entries of the CLE file, or from a start list. It also follows a near jump or call through a table of offsets in the code segment, when every path to it compares the index with a constant upper limit. It reads back over jumps, moves, pushed values and memory cells. After an interrupt it takes every register as unknown but SP, SS and CS. A value that the code pushed before the interrupt and pops after it is still known. INT 25h and 26h leave one word on the stack. After a call it takes AX and SP as unknown, because the called code may end with `ret n`. A value pushed before a call and popped after it is therefore not followed. It assumes that a call changes no other register, and that neither a call nor an interrupt changes a value on the stack that the code reads back through BP or a pop. The table entries within that limit become starts. A handler becomes a start when the code stores its constant offset into an interrupt vector. Its segment is the one the same block stores. A handler also becomes a start when the code sets it with INT 21h, a known AH of 25h and a constant DX. Its segment is DS. When either segment cannot be read, it is the CS of that block. Vectors that the PC defines as data pointers are left out. QGen does not read on after INT 20h, or after INT 21h with a known AH of 00h, 31h or 4Ch. It reads no recorded run. The tools that built Wolf3D and TopBench modules from recordings are deleted, so no module of them can be built. | `qgen/src/glue.c`, `qgen/src/adapter.c`, `qgen/src/table.c`, `qgen/src/vector.c` |
| Back end `direct` | Not built. | |
| Ratio Gate | The code is there. Its inputs are gone, so it does not run. | `tests/ratio/` |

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
| Bartfiles at run time | Every Bank is linked for one fixed address (`frinc/bartfile.h`). Two Bartfiles cannot be ready together that way on the Device. The Mac emulator gives each Bartfile its own memory and has all of them ready. How Bartfiles are linked and chosen while running on the Device is not decided. |
| Entry lookup | The size and form of the table from a Guest address to its entry is [issue 0002](docs/issues/0002-tune-the-entry-lookup.md). |
| Guest code patches | Moving two tiny386 patches into LISA Passes is [issue 0001](docs/issues/0001-move-guest-code-patches-to-lisa.md). |
| DOS programs inside Windows | They run in V86 mode. Native code runs there only if Windows maps the first 768 KB to themselves. This is not tested. |
