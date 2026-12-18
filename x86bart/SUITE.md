# BART suite: what survives

This is a proposal. It questions the suite plan (QGen, LISA, FRINC with a stored IR) against what is already measured. No code has changed. [PLAN.md](PLAN.md) and [ADR 0009](../docs/adr/0009-x86-translation-through-c.md) stay in force until this is cleared.

Labels: **P4** measured on the board, **Mac** measured on the host, **inferred**, **guess**. Speed counts only when it is P4.

## Result in short

- Three components, all in C: QGen, LISA, FRINC. The stored text IR is the contract between them.
- LISA keeps fusion tiers. This is the owner's decision and it stands independent of GCC results.
- The Python producers and their text rewriting of C are cruft. FRINC replaces them in C.
- Foundation first: clean up, move components into place, commit. Measuring and new passes come after.

## Ledger

### Speed, all P4

| Fact | Source |
|---|---|
| TopBench: interpreter 63, translated 769, 12.21x. | [README.adoc](README.adoc) benchmarks |
| TopBench with all range checks removed: 56.15 µs against 56.44 µs per pass, about 0.6%. Repeat count not stated. | `firmware/build/topbench-native/final/README.md:28` |
| TopBench at `-O3`: no gain. At `-Os`: 70.5 µs, slower. | same file, lines 26 and 27 |
| TopBench from SD: 833 on one launch, 709 on the next, same firmware. | [RESULTS.md](modules/p4/RESULTS.md) line 25 |
| Wolf3D, translation alone against the interpreter: 4.38 against 6.18 FPS plain DOS, 1.76 against 3.36 FPS under EMM386. Translation alone is slower. | RESULTS.md lines 49 to 52 |
| Wolf3D with scaler, store watch, interrupt handler and segment guard: 40.71 against 16.14 FPS plain DOS. | RESULTS.md lines 54 to 59 |
| Adding one skipped interrupt handler cut dispatch misses from 24,327 to 150 per second. | RESULTS.md line 43 |
| Segment guard per function: 832 to 903 flips in 22.18 s. | RESULTS.md line 63 |
| Wolf3D wall time: 64.96% CPU steps, 16.09% VGA refresh, 11.13% mixing. | RESULTS.md line 61 |
| Windows start: 45.3 s with runtime and modules, 25.1 s without. One run each, and the images differ in more than the runtime. | [STARTUP.md](STARTUP.md) lines 9 to 16 |
| Idle DOS prompt with modules: 270,000 failed module lookups per second, 1.05 M interpreted instructions per second against 3.5 M after reset. Cause not separated. | STARTUP.md line 16 |

### Known limits of our own checks

| Fact | Source |
|---|---|
| The sampled verifier counts flag differences as good and tolerates some RAM differences. "0 differences" in ADR 0009 comes from it. | PLAN.md line 195, [modules/README.md](modules/README.md) line 152 |
| No measurement separates dispatch, guards, helpers and bodies. "No evidence that GCC is the bottleneck." | PLAN.md lines 145 and 153 |
| SD against static cannot give a dispatch cost, because identical launches vary. | RESULTS.md line 37 |
| Module slot is 3 MiB. TopBench leaves 133,714 bytes. | [SD-MODULES.md](SD-MODULES.md) lines 13 to 18 |
| DOS batch: 16 of 88 failed because the lowered streams differed at the second load address. | [OS-COVERAGE.md](modules/p4/OS-COVERAGE.md) line 121 |
| The JIT gains of 1.02x to 1.11x come from an uncalibrated model. | `firmware/build/jit-study/README.md:94` |

### This session, all Mac

Sources and repro scripts are saved in `firmware/build/bart-suite`.

| Fact | Label |
|---|---|
| Wolf3D trace: compare and branch pairs are 16% of executed instructions and already compile to one branch in the block checked. 76 to 100% of all listed pairs sit in one C block. | Mac, one run |
| A QEMU-free emitter reproduces today's C byte for byte from a stored text IR, on 2,130 inputs. | Mac |
| Glue without QEMU patches gives identical C on 2,130 inputs. A straight block over 4,096 bytes is split, synthetic input only. | Mac |
| Address-check merge: 4.4% more static RV32 instructions, 4.1% larger module. An estimate on synthetic states says 9% fewer executed in hot code. | Mac, estimate |
| The merge pass missed a segment reload after 8 register writes and wrote to raw memory instead of the video device. Wolf3D never hits it, so all Wolf3D checks passed. Reported in 132 of 2,130 inputs. | Mac |
| With the pass on, `doskernel.py` kept 12,890 of 12,985 sites and exited 0. It reads the C text. | Mac |

## Decisions

Owner decisions from this session. They are settled.

| Decision | Detail |
|---|---|
| Components | `x86bart/{qgen,lisa,frinc}`. The QEMU adapter sits inside `qgen`. |
| Language | C for all three. No new Python in the pipeline. Shell only to call the build. |
| QGen | x86 to IR, and IR to C. A library and a small CLI. QEMU's front end stays essential and unmodified. |
| LISA | Analysis and optimization passes on the IR, in tiers. Fusion tiers stay. A library and a small CLI. |
| FRINC | x86 binary in, LISA applied, compiled Bartfile out. Not `translate-mov.py`. |
| IR | A stored text file. It carries no QEMU types. |
| Order | Foundation, cleanup and commit first. Instruction counting later. |

## What the evidence changes

The measurements do not change the decisions. They change how the work is done.

| Evidence | Consequence |
|---|---|
| A pass passed every Wolf3D check and still wrote to raw memory on other inputs. | Every pass is checked on all 2,130 inputs with the exact verifier. |
| A producer lost 95 sites and exited 0. | Every step compares site counts and fails on a drop. |
| Six tools parse generated C as text. | No tool reads generated C. They read the IR. |
| TopBench has 133,714 bytes left in the 3 MiB slot. | Each tier reports module size, and a tier that overflows the slot fails. |
| Identical launches scored 833 and 709. | Speed is reported only from paired P4 runs in alternating order. |
| The address-check merge needed two new IR primitives. | A tier may need IR additions. Those are versioned changes to the contract, made in QGen. |

The address-check merge prototype is not carried over. It was unsafe, and the per-function segment guard covers the same ground with a P4 result.

## Inventory of what exists

| Place | Content | Lines |
|---|---|---|
| `tools` | 27 Python files: image readers, unpackers, discovery, merge, producers | 5,109 |
| `tools/topbench`, `tools/analysis` | 7 Python files, partly duplicates of `tools` | 237 |
| `modules`, `modules/p4` | 9 Python files, 28 C files and headers, 10 `.diff` files | 1,135 Python, 4,213 C |
| `tests` | 19 Python files, 14 C files, 3 assembly files | 2,999 Python, 1,709 C |
| `qgen` | 12 shell scripts, `aot.c.inc`, 2 QEMU patches | 608 C |
| Leftovers | 3 `.orig` files, 4 `__pycache__` folders | |

## Plan

Each step ends in a state that can be committed. Git is blocked for agents in this repository, so the owner commits. A step is done when its check passes on all inputs, not only Wolf3D.

| Step | Work | Check |
|---|---|---|
| 1. Sort | Classify every file above as keep, port to C, or delete, with its callers and the Gate that uses it. The owner clears the list. | The list names a caller or "none" for every file. |
| 2. Delete | Remove files cleared as dead, the `.orig` files and caches. | All existing x86bart checks and host lint pass unchanged. |
| 3. Baseline | Record today's output for all 2,130 inputs and all producers: C, site counts, module sizes. Outputs stay in `firmware/build`, compared by fresh runs, not stored hashes. | Two fresh runs agree. |
| 4. QGen | Split the adapter from the emitter. Store the IR. Replace both QEMU patches with glue. Blocks over 4,096 bytes are reported. | C identical to the baseline. Clean QEMU 8.0.5 build. |
| 5. LISA | Library with IR reader, writer and validator, a tier table, and tier 0 that changes nothing. CLI `lisa IN OUT --tier N`. | Tier 0 output equals its input. A corrupted IR is rejected. |
| 6. FRINC | C program that drives QGen, LISA and GCC and writes the Bartfile. Port image readers and unpackers first, then discovery, relocation, and the module producers. Fold the TopBench variants of `seeds.py` and `merge.py` into one path. One producer at a time, and its Python file is deleted in the same step. | Module equal to the Python producer's module for every input of that producer. Same site count. |
| 7. Gates | Point the Gates and `qgen/*.sh` at the three programs. Remove the shell wrappers that scrape Ninja commands. | Gates pass. Host lint passes. |
| 8. Documents | Update PLAN.md line 104, ADR 0009 and README.adoc to the new structure. | Review. |
| Later | Instruction counting on the Mac, then tier 1 and up. | See pass acceptance. |

Relocation moves in step 6 from a text diff of two C trees to an IR annotation. The 16 of 88 DOS modules that fail today are the test for that part.

### Pass acceptance, for every tier after tier 0

- Exact verifier clean on all inputs. The sampled verifier does not count.
- One deliberately broken variant of the pass is caught.
- Site count not lower, module inside the 3 MiB slot.
- A change outside `lisa` is allowed only as a versioned IR addition.
- Speed stated only from paired P4 runs. Otherwise marked unmeasured.

## Bartfile

Owner decisions. The prototype in `firmware/build/bart-suite/bartfile` predates some of them and still uses SHA-256, a hash per Bank and a signature.

| Decision | Detail |
|---|---|
| One file | One Bartfile per Guest program, `win.exe.bart` for `win.exe`, however large. |
| Banks | The parts of a Bartfile. Their boundaries are decided later. |
| Sizes | Every size is one unsigned 32-bit integer. Limits are tuning parameters, not format. |
| Program identity | A CRC of the original program in the header. No cryptographic hash. |
| Integrity | One CRC in the header over everything after the header. A Bartfile is valid as a whole or not at all. No checksum per Bank, no partial exchange, no incremental translation. |
| Place on SD | `bart/cache` mirrors the Guest directory of the program: `bart/cache/win/win.exe.bart` for `C:\WIN\WIN.EXE`. The same place whichever Disk image is active. A program with the same path and another CRC is interpreted. Revisit when this runs into a limit. |
| No signature | No keys, no signing, no cryptography. The Device checks two things: the firmware version the Bartfile was built for, and the CRC of the Guest program. Revisit when this runs into a limit. |
| Entry map in memory | Kept resident while in use, as small as possible, and dropped least recently used first. |

The 3 MiB slot is a firmware choice from the loader experiment, with no recorded reason. The number is written out in about 20 places, among them `modules/p4/loader.c:27` and `modules/catalog.h:23`. It is information for tuning, not a format limit.

## Open

- Which assembly files count as cruft. x86bart holds only three, all test inputs: `tests/far-jump.asm`, `tests/dos-exec.asm`, `tests/pf/pftest.asm`.
- Where translated time goes on the P4. Deferred by decision until the foundation is committed.

## Contradictions with current documents

| Document | Says | This proposal |
|---|---|---|
| PLAN.md line 104 | IR private and in memory, no optimizer framework. | IR stored as text, with a tier table in LISA. |
| ADR 0009 | A QEMU upgrade means new patches. The model goes in `qgen/src`. | No patches. Passes live in `lisa`. |
| ADR 0009 line 21 | Translating ahead of time costs no device RAM and no device time. | The ledger shows a 3 MiB arena, 400 to 520 ms loads and a slower Windows start. |
| ADR 0009 line 5 | 0 differences. | True only for the sampled verifier. |
