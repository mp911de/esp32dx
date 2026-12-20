# BART suite: what survives

The suite plan (CLE, QGen, LISA, FRINC with stored files between them) and how far it is on disk. [ADR 0010](../docs/adr/0010-bart-is-three-parts-with-a-stored-ir.md) and [ADR 0011](../docs/adr/0011-lisa-optimizes-in-tiers.md) record the decisions. ADR 0010 replaces parts of [ADR 0009](../docs/adr/0009-x86-translation-through-c.md) and one point of [PLAN.md](PLAN.md).

Claims about code name their command under [Commands](#commands).

Labels: **P4** measured on the board, **Mac** measured on the host, **inferred**, **guess**. Speed counts only when it is P4.

## Mac verification

From the repository root run `python3 -B x86bart/tests/verify.py focused` for development or `python3 -B x86bart/tests/verify.py full` for the permanent Mac Gates including private media. Full is the default. The separate `historical` scope adds parity checks on supplied emitter jobs. The logs name the scope and exclusions.

Use the [build prerequisites](README.adoc), CBMC 6.11.0 and the ESP RISC-V toolchain including GCC, ar, nm and objcopy. Export `VENV` pointing to a Python environment containing Meson 1.5.2 and setuptools. Check that the environment's Python can import Meson during Ninja builds. Pinned QEMU 8.0.5 comes from the writable download cache or the manifest URL. No installation runs inside verification. Focused needs no private media. Full also needs the visible program directories under `software` and the [pinned private inputs](tests/corpus.md) in `software/.bart-corpus-v1`.

For a clean run pass `--build "$(mktemp -d)/mac"`. Repeat with the same reported build path to measure incremental cost. The default is `firmware/build/bart-verify/mac`. One process owns the build lock. Each invocation writes summary.txt and command logs under a new run directory. To reproduce a failure, rerun the Gate command in its log from the root with FRINC set to the build's frinc/frinc. A new run replaces generated fixtures. Preserve the failing inputs before rerunning.

| Gate | Diagnostic budget | Required observations |
|---|---:|---|
| Build | 65 s | Current Release binaries, QGen, standalone emitter and corruption checker. |
| Corpus | 3 s | Loader contracts including malformed driver rejection, uppercase COM, prior output preserved on failed publication, EXEPACK and PKLITE. Only full and historical check the private manifest. |
| Runtime | 2 s | Partial overlap, adjacent store, second LES read fault, RAM boundary and stub verifier rejection cases. |
| Formal | 10 s | CBMC rejects a planted stale successor and checks seven properties on one marked one-byte interpreter block with no operations. Source and target bases, relative segment, IP and successor vary. No proof covers operand text or multi-block execution. |
| Reader | 2 s | Independent CLE record construction, decoded fields and offsets, signed malformed records, legal limits, odd fixups, every bit of a 40-byte file and damage on a large image. |
| Semantics | 5 s | Six translation comparisons, fallback, disconnected roots, CALL and INT continuations, lower base 1000, driver roots and dispatch, loop reentry, SUB flags, MOVSB restart, three REP guards, SAR, ES device event and RAM, wrapped PUSH at f000. |
| Host | 2 s | All ADD byte pairs under both incoming carry values and three exits. Check six defined flags, registers, selectors, memory window, fault and guard effects. Also check one dirty EFLAGS input and a wrong restart IP. |
| RV32I | 5 s | Original and varied register assignments, host and target state, spill into adjacent memory, missing EAX store control. Report five fresh COM builds and actual text and retirement counts. |
| Linked | 3 s | A packed RV32I module executes a RAM update and chained successor, a code write veto, a read-for-write fault and a store fault through the module ABI. |
| Translation, full | 145 s | Every named program at 2000, 3900 and 6b70, both start lists, tier 0 identity, C parity at 3900, removed marks and eight invalid inputs per program. |
| Damage, full | 25 s | Keep the seeded sweep over every accepted file. The focused set alone does not establish length and position coverage. |
| Emitter, historical | 45 s | Read jobs.txt beside the build directory. Require three fields, ordered IDs j1 through j2130, distinct resolved path pairs and a common capture directory within each pair. Compare available jobs and list missing IDs. |

Exit 0 requires passing checks inside 30 seconds focused or 300 seconds otherwise. Exit 1 means failure, 2 incomplete historical replay, 3 complete but over time. Compilation counts. A cold QEMU build alone exceeds 30 seconds. No checks are dropped to reach a target.

### Corpus and claim boundaries

The driver fixture requires strategy and interrupt offsets 000a and 010f in FRINC and CLE. It supplies explicit starts, calls generated C through the emitted key, function and label, then resumes a loop at 0116 after its instruction budget expires. This bypasses the firmware lookup cache and hash table. The CALL and INT examples require native IR blocks at specific sites. They do not execute the callees or the interrupt handler.

Six 16-bit SUB cases check the result, destination upper half, exit, IP, defined arithmetic flags and carry-only query. REP MOVSB faults after zero through three completed bytes in both directions. A simulated helper checks the transfer request and supplies partial progress. The test checks the generated code's fault state and resumption. Actual copying, memory protection, fault delivery and wider transfer progress remain open.

Historical replay checks tier 0 identity and C parity only. Repeating one input pair under 2,130 IDs used to pass. The Gate now rejects that manifest and cross-directory swaps. It cannot detect copied or substituted files under plausible names. Report original replay as unverified without independent capture evidence.

Focused needs no private media. Full uses the visible software directories and [private revision 1](tests/corpus.md#translation-media). Keep these outside build and temporary folders. Exclude the blind software holdout. The [accepted program inventory](tests/accepted.txt) records source names and embedded offsets observed on the reviewed media. It is a regression baseline. Shared agreement between CLE and FRINC cannot establish that the original decision was correct. A missing or newly accepted program fails review even if counts match. Directory minima also cover negative inputs. An equal-sized substitution of unpinned negative inputs can still escape.

In the reconstruction experiment, original media, assembly sources and pinned FreeDOS archives supplied 184 of 185 different CLEs. The additional 28,715-byte CATALOG.EXE comes from plain.img. The Wolf3D namesake differs. Preserve all raw variants. No temporary decoder or generated binary is needed by these Gates. Of the 2,130 historical jobs, only four had both original files during this audit. They matched, covering 63,498 IR instructions. Full does not claim their missing start lists or memory snapshots. The original C28 and C29 counts remain historical observations.

Tier 0 has no optimization passes. Emission parity detects a split between two paths but both share an emitter. Executed fixtures supply independent observations for a small subset. Counts include incidental decoding and do not show execution. Require [pass-specific equivalence](#pass-acceptance-for-every-tier-after-tier-0) before enabling any optimization. Use [PLAN.md](PLAN.md#verification-rules-for-every-unit) for paired Device speed and hardware behavior.

### Memory exit checks

Both scopes build the [linked fixture](tests/verify-linked.py) from embedded x86 bytes using QGen, the shared memory runtime, 16-bit register accessors, ESP GCC and the module packer. The [runner](tests/verify-linked.c) executes the RV32I payload on the Mac. It fills ABI slots 0, 3, 6 and 9 with test endpoints independently of the packer's service list. Calls pass through the linked stubs. The fixture selects LOAD16 and STORE16 explicitly. It does not test the producer's decision to use them, the firmware loader, real paging or P4 timing.

The initial MOV sets AX to 1234 without changing the high half. INC of ffff produces zero, preserves carry and sets parity, auxiliary carry and zero, giving 0055. The jump skips MOV DI,7777. Executing the selected successor must leave EAX abcd1235 and DI unchanged and exit at 4466. A failed INC restarts at 0103 with the preceding MOV committed. A second-byte code overlap must veto the write. A denied read-for-write must prevent a store attempt. A denied store must follow one successful read-for-write. The initial six-instruction block consumes six of ten steps even on early exit. This is the runtime's charging policy, not a count of retired instructions.

The [REP cases](tests/verify-semantics.c) require interpretation before any copy or index update. Four bytes starting at fffe wrap to include offset 1. Two backward words starting at 1 place the second word at ffff, touching the byte at base plus 10000 hex. A count of 4000 hex dwords spans 65536 bytes. The adjacent byte at offset 4 leaves the four-byte forward restart case executable.

When the overlap predicates or REP address rules change, run `bash x86bart/tests/formal.sh rep` separately. For any byte of any iteration the [CBMC check](tests/formal-rep.c) places a single protected byte at the independently calculated address. It checks for missed overlaps across both directions, 16-bit segment, DI and nonzero count, and widths 1, 2 and 4. It does not bound false positives or prove copying, remapping, alias invalidation or fault delivery.

### Defect evidence, 2026-12-20

| Scratch injection | Permanent check that failed |
|---|---|
| Overcharge a veto or remove block charging | Linked step balance after the first block |
| Widen the AX store, omit register export, omit flag export or omit both | Linked EAX or defined flags after INC |
| Clear the successor label | Linked successor changed DI or consumed the wrong budget |
| Route LDW16 through LD16 in the macro, shared helper or module binding | Linked service sequence on the denied read-for-write |
| Ignore the read status, the write status or both | Linked unexpected store attempt or continuation past the veto |
| Drop the wrapped tail, omit the last byte of a straddling word or narrow the REP byte count to 16 bits | Emitted code called the copy helper on protected bytes 30001, 40000 or 30004 hex. The separate REP proof also failed on each change. |
| C0 lost real-mode wrap, C1 rejected high origins, C2 rejected odd fixups, C3 restricted entry count | Reader wrap, ffff origin, odd word, multiple entries |
| L4 wrong paragraph scale, L5 wrong radix, L6 doubled linear shift | Lowered far image rejected or differed from direct translation |
| F7 case-sensitive COM, F8 discarded relative CS | Uppercase COM and wrapped MZ entry |
| H9 consumed raw carry, H10 used AH, H11 cleared DI bit zero | Dirty EFLAGS, ADD formula and varied store address. Legal incoming carry was also tested separately. |
| R12 shifted CX early, R13 erased AL, R14 doubled displacement | Linked RV32I execution disagreed with the expected state at input 0 or 1 |
| Q0 lost second successor, Q1 lost nonprocedure roots, Q2 emitted logical SAR | Plain far target missing, offset 102 missing, 40000000 instead of c0000000 |
| Historical site loss and stale RAM decision, simulated on fresh output | Offset 2 missing despite successful translation. ES store changed backing RAM at b8010 without a callback. |
| Shared SUB changed to ADD, 16-bit PUSH narrowed | 7 minus 2 returned 9. Stack word was zero instead of 2000. |

All 18 earlier mutations failed again. The earlier six-case blind challenge produced five observed mismatches and one link failure. After adding the missing word-store callback, the widened store changed memory at 30101 from 55 to ab. The six submissions included repeats of the odd-fixup and low-byte loss mechanisms. The historical failures above reproduce mechanisms, not original revisions.

| Additional regression | Failure observed in the affected Gate |
|---|---|
| Duplicate, reverse, narrow or reject legal driver offsets | Expected 000a then 010f. The duplicate gave one CLE entry. Narrowing changed 010f to 000f. |
| Zero or swap labels, linearize keys, omit the backward edge | IP 010f returned SI 81 instead of 82, the swapped route returned 82 instead of 81, or a required route was absent. All three loop blocks can survive without a route at 0116. |
| Force MOV SI fallback, drop a CALL or INT continuation | Interpreter exit at 000a or missing native block at 0103 or 0102. |
| Reverse, clear or widen the borrow condition, use ADD overflow | SUB flags or carry differed, including 005 instead of 004 for 7 minus 2. |
| Preserve or overdecrement CX, ignore direction, advance SI by requested length | MOVSB restart diverged. After one completed byte CX must be 3. |
| Duplicate job pair, swap memories across directories, add a fourth column | Manifest rejected before translation. Four available original pairs still matched. Missing 2,126, exit 2. |

After freezing the tests, four of five independently supplied defects failed. Dropping nonprocedure seeds removed route 010f. A short REP length resumed at 0101 instead of 0102. SUB 0 minus 0 reported flags 54 instead of 44. A fault resumed at 0102 instead of 0100. These are hexadecimal values.

**Regression added after disclosure.** Both tools use the [same parser](cle/mz.c#L155). Checking only two terminator bytes survived the frozen suite including full translation and damage. The [new case](tests/check-corpus.py#L218) supplies 32 bytes beginning `ff ff 00 00 00 00 12 00 18 00` padded with zeros. Each tool must independently exit 1 with empty stdout. Both unchanged tools passed. Mutated FRINC printed `12 18` and mutated clets emitted a CLE, both with exit 0. The blind result remains four of five.

### Mac measurements, 2026-12-20

After adding driver rejection, incremental [focused and full](#mac-verification) runs passed in 9.03 s and 112.82 s. Full spent 97.19 s translating and 8.50 s checking damage. The counts below held. The table records the earlier frozen suite. Cold runs were not repeated.

| Scope | Elapsed | Build | Translation | Damage |
|---|---:|---:|---:|---:|
| Focused from empty build, cached downloads | 101.19 s, exit 3 | 92.33 s | Synthetic only | Reader cases only |
| Focused with built tools | 7.73 s | 0.31 s | Synthetic only | Reader cases only |
| Full from empty build, cached downloads | 227.33 s | 34.31 s | 174.89 s | 9.05 s |
| Full incremental | 111.68 s | 0.38 s | 94.69 s | 7.96 s |

Individual observations with concurrent builds and mutation runs. Cold focused passed all checks and missed the time limit. Its build overlapped two media translations. Focused semantics with built tools took 1.97 s. Both full passes covered 1,609 inputs, 389 accepted programs, 185 distinct CLE files, 1,167 loop comparisons, 2,334 supplied starts, 389 emitted C comparisons and 212 removed marks. Neither accepted any of 1,311,299 damaged records. Both counted 1,768,794 IR instructions. This total can stay constant when translated code falls back to the interpreter. Named site checks address that failure on constructed examples only.

Incremental NCSF.EXE translation took 5.11 s for 20,399 blocks, 3,994 blocks/s. The seven-byte COM to linked text took a median 54.3 ms across five builds, range 54.1 to 55.7 ms. RV32I text was 104 bytes and 26 static instructions. The two sets of 65,536 states retired 3,407,872 instructions. These figures do not predict module size or hardware speed.

The verification scripts, C fixtures, proof and damage checker grew from 1,761 to 1,909 physical lines (+148 including 10 for driver rejection). The 389-line input inventory is separate. This counts verify*.py, verify*.c, check-corpus.py, check-pklite.py, check-qgen.py, formal.c, formal.sh and cle-damage.c. No maintenance hours inferred. The removed-mark control requires an actual IR difference after successful loading.

## Exact Mac replay

The separate PFTEST check needs the [native and QGen builds](BASELINE-SOURCES.md#topbench-capture-on-the-current-mac-build), NASM, the pinned private plain DOS image, Wolf floppy and ROMs. Export NATIVE and QEMU as in the build recipe. WORK must be a new directory. Neither focused nor full executes this DOS replay.

```sh
WORK="$(mktemp -d)/pf" python3 -B x86bart/tests/verify-pf.py
```

The check prepares a trace and separate tiny386 and generated C runs. It derives the end instruction and data offsets from the NASM listing, captures the actual CS base and segment before the last INT 61h, and compares 17 words and all eight fields of every ordered record. It rejects a saturated log, missing translated faults, corruption of word 17 and a swap of two distinct records. On the Mac both runs loaded at 0xf890. All 444 comparisons across five functions agreed, including eight page faults. The separate clean check took 59.0 s with other work running.

For other workloads compile the generated sources and core together with `-DAOT_VERIFY -DAOT_VERIFY_EXACT` using [aot.sh](qgen/aot.sh) and the prepared exact-core. Use [glue.py](tools/glue.py) to stage the runtime first. Unset AOT_VERIFY_CALLS and AOT_VERIFY_FROM_CYCLE for unbounded verification. To verify a bounded window set both. Require VERIFY-BEGIN, VERIFY-LIMIT, the requested good count, zero bad and the workload's completion evidence. Calls outside the window execute without comparison. A call may cover several blocks or exit immediately.

| Mac window | First eligible CPU cycle | Matched calls | Distinct functions |
|---|---:|---:|---:|
| TopBench menu | 2610000000 | 256 | 6 |
| TopBench loop | 1000000000 | 256 | 5 |
| Wolf3D plain turn | 4118000000 | 256 | 38 |
| Wolf3D EMM386 turn | 8758000000 | 256 | 28 |
| Wolf3D EMM386 mouse route | 9048000000 | 256 | 9 |

The loop included 136 entries into function 74. The route ended at (34.543, 39.344), facing 90 degrees. The two EMM386 windows are records from before the V86 rule (Decisions). No build sets `AOT_V86` now, so they cannot be repeated. These windows were chosen to reach distinct paths. They cannot establish unobserved execution or all dispatch coverage.

Exact replay starts both paths from the same CPU and physical memory. It checks instruction count, GPRs, segment selectors and bases, IP, defined flags, final RAM, exception number, error code and CR2. Saved undefined flags are tracked at their stack addresses. Port and MMIO reads replay the translated input, writes compare in order without a second external effect. Bulk device shortcuts are disabled in exact mode. A linked scratch run rejected a changed carry, EAX high bit, one RAM bit, extra OUTs and a one-byte REP restart error. An isolated callback test replayed one read and one write with one external effect each and rejected duplication and reordering.

Limits include shared emulator services, hidden descriptor state, intermediate RAM writes, unexecuted paths, physical device timing and production RV32 execution. Exact builds charge individual instructions. Normal builds retain block accounting. The signed payloads were checked separately for dispatch, relocation and integrity. Mac simulation of linked RV32 covered selected paths only.

## Result in short

- Four components, all in C: CLE, QGen, LISA, FRINC. The CLE file and the stored text IR are the contracts between them.
- LISA keeps fusion tiers. This is the owner's decision and it stands independent of GCC results.
- The Python producers and their text rewriting of C are cruft. FRINC replaces them in C.
- Foundation first: clean up, move components into place, commit. Measuring and new passes come after.

## Status

| Step | State | Evidence |
|---|---|---|
| 1. Sort | Done | `firmware/build/bart-suite/step1-inventory.md`, 228 files [C1] |
| 2. Delete | Done. 58 of 61 listed files are gone. The other 3 are `.pyc` files that exist again. | [C1] |
| 3. Baseline | Fast set rebuilt as `tests/baseline.py`: 22 of the old 23 jobs, two fresh runs agree on 564 files. Emitter job `j2130` is lost with its inputs. The full set is not rebuilt. | [C33] |
| 4. QGen | Done, except that there is no QGen library target. | [C4], [C5] |
| 5. LISA | Done. Tier 0 only. | [C5], [C6] |
| 6. FRINC | Started. Flat and MZ reading, with all four unpackers, is in C. `translate-mov.py` and the tests read through `frinc`, and the Python readers it replaces are deleted. | [C7], [C20] |
| 7. Gates | Not started | [C8] |
| 8. Documents | ADR 0009 is trimmed to the route through C. Not started for PLAN.md line 106. README.adoc already names `frinc/unlz.c` and `qgen/src/emit.c`. | [C9] |
| CLE | `clets` writes CLE files. Flat and MZ built and in use, NE, LE and W3 designed only. Same results as the deleted Python readers. | [C10], [C18], [C20], [C26] |
| Host lint and docs paths | Pass | [C17] |
| Packer and corpus checks | Pass | [C19], [C21] |

## Ledger

### Speed, all P4

Sources read with `sed -n` and `grep -n` on the named lines. The runs themselves were not repeated.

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

Sources read the same way.

| Fact | Source |
|---|---|
| The sampled verifier counts flag differences as good and tolerates some RAM differences. "0 differences" in older documents comes from it. | PLAN.md line 195, [modules/README.md](modules/README.md) line 152 |
| No measurement separates dispatch, guards, helpers and bodies. "No evidence that GCC is the bottleneck." | PLAN.md lines 145 and 153 |
| SD against static cannot give a dispatch cost, because identical launches vary. | RESULTS.md line 37 |
| Module slot is 3 MiB. TopBench leaves 133,714 bytes. | [SD-MODULES.md](SD-MODULES.md) lines 13 to 18 |
| DOS batch: 16 of 88 failed because the lowered streams differed at the second load address. | [OS-COVERAGE.md](modules/p4/OS-COVERAGE.md) line 121 |
| The JIT gains of 1.02x to 1.11x come from an uncalibrated model. | `firmware/build/jit-study/README.md:94` |

### Earlier sessions, all Mac

Prototype sources are in `firmware/build/bart-suite/ir-proto` [C11]. None of these rows was re-run for this update. They describe the prototypes, and the code on disk is checked under [Status](#status).

| Fact | Label |
|---|---|
| Wolf3D trace: compare and branch pairs are 16% of executed instructions and already compile to one branch in the block checked. 76 to 100% of all listed pairs sit in one C block. | Mac, one run |
| A QEMU-free emitter reproduces today's C byte for byte from a stored text IR, on 2,130 inputs. | Mac |
| Glue without QEMU patches gives identical C on 2,130 inputs. A straight block over 4,096 bytes is split, synthetic input only. | Mac |
| Address-check merge: 4.4% more static RV32 instructions, 4.1% larger module. An estimate on synthetic states says 9% fewer executed in hot code. | Mac, estimate |
| The merge pass missed a segment reload after 8 register writes and wrote to raw memory instead of the video device. Wolf3D never hits it, so all Wolf3D checks passed. Reported in 132 of 2,130 inputs. | Mac |
| With the pass on, `doskernel.py` kept 12,890 of 12,985 sites and exited 0. It reads the C text [C12]. | Mac |

## Decisions

Owner decisions from this session. They are settled.

| Decision | Detail |
|---|---|
| Components | CLE, QGen, LISA, FRINC. In `x86bart/{cle,qgen,lisa,frinc}`. The QEMU adapter sits inside `qgen`. We are still finding out which parts are needed. |
| CLE | CLE Loads Everything. Guest program file in, CLE file out. Library `cle`, program `clets`, file `win.exe.cle`. Steps SPUCLR: scan, parse, unpack and check, load, reject. |
| CLE file | Binary, because CLE is the first step and is meant to run on the Device later. `frinc-dump` prints it, with the bytes only on `--verbose`. The layout is in [DESIGN.md](cle/DESIGN.md), derived from a prototype. No magic and no version, by owner decision. |
| Language | C for all four. No new Python in the pipeline. Shell only to call the build. |
| QGen | x86 to IR, and IR to C. A library and a small CLI. QEMU's front end stays essential and unmodified. |
| LISA | Analysis and optimization passes on the IR, in tiers. Fusion tiers stay. A library and a small CLI. |
| FRINC | x86 binary in, LISA applied, compiled Bartfile out. Not `translate-mov.py`. |
| IR | A stored text file. It carries no QEMU types. It may carry QEMU's `cc_op` numbers and register names (ADR 0010). |
| QEMU | Pinned at 8.0.5. An upgrade is not planned (ADR 0010). |
| Order | Foundation, cleanup and commit first. Instruction counting later. |
| V86 | With EMM386 loaded, no native code runs. No build sets `AOT_V86`. Measured on the Mac, interpreter only, Wolf3D level one over 12 guest seconds, in `firmware/build/bart-suite/emm386`: at 16 MHz 307 frames without EMM386 and 299 (NOEMS) or 298 (RAM) with it, a 3% cost. At 58 MHz 840 and 840 or 841. EMM386 gives no speedup. Checked by [check-v86.py](tests/check-v86.py). |

## What the evidence changes

The measurements do not change the decisions. They change how the work is done.

| Evidence | Consequence |
|---|---|
| A pass passed every Wolf3D check and still wrote to raw memory on other inputs. | Require pass-specific semantic evidence. Historical emitter parity cannot establish it. |
| A producer lost 95 sites and exited 0. | Require named native sites. The current Gate enforces selected synthetic sites and reports aggregate counts. |
| 10 Python files still read generated C as text [C12]. | Move discovery consumers to IR. The reference loop still reads generated C. |
| TopBench has 133,714 bytes left in the 3 MiB slot. | Each tier reports module size, and a tier that overflows the slot fails. |
| Identical launches scored 833 and 709. | Speed is reported only from paired P4 runs in alternating order. |
| The address-check merge needed two new IR primitives. | A tier may need IR additions. Those are versioned changes to the contract, made in QGen. |

The address-check merge prototype is not carried over. It was unsafe, and the per-function segment guard covers the same ground with a P4 result.

## Inventory of what exists

| Place | Content | Lines |
|---|---|---|
| `qgen` | 12 shell scripts, `CMakeLists.txt`, 5 files in `src`. No QEMU patches, no `aot.c.inc`. | 1,084 in `src` |
| `lisa` | `ir.c`, `tier.c`, `main.c`, 2 headers. A static library and the `lisa` CLI. | 406 |
| `frinc` | `main.c`, `load.c`, `unlz.c`, 2 headers. A program over `cle`. | 164 |
| `cle` | 8 C files and 3 headers. A static library and the `clets` program. | 1,137 |
| `tools` | 22 Python files: image readers, `frinc.py`, discovery, merge, producers | 4,630 |
| `tools/topbench` | 2 Python files. Not duplicates of `tools`: other constants, inputs and outputs. | 162 |
| `modules`, `modules/p4` | 9 Python files, 28 C files and headers, 9 `.diff` files | 1,135 Python, 4,213 C |
| `tests` | 17 Python files, 13 C files, 3 headers, 3 assembly files | 2,610 Python, 1,560 C |
| `runtime` | 5 C files and headers | |
| `firmware-patches` | 12 patches, 0027 to 0037 and 0048. 0048 is 0034 rebased for `modules/build.py`. | |
| Leftovers | `tools/__pycache__`, empty `tools/analysis`. No `.orig` files. | |

Counted with [C13].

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
| 8. Documents | Update PLAN.md line 106, ADR 0009 and README.adoc to the new structure. | Review. |
| Later | Instruction counting on the Mac, then tier 1 and up. | See pass acceptance. |

The CLE file format is settled. `clets` is built and `qgen` reads its file, see [Command line](#command-line). `qgen` finds further starts itself. Next inside step 6, in this order: the NE and LE readers, discovery, relocation, the producers, and the Bartfile.

Relocation moves in step 6 from a text diff of two C trees to an IR annotation. The IR has the annotation, `qgen-emit` writes C from it for any load address, and `tools/dosblocks.py`, used by `tools/translate-mov.py` and `tools/dosbanks.py`, runs `qgen` once [C33]. `tools/dosboot.py` translates for one fixed address. These still load a program at two addresses and compare the C text: `tools/doskernel.py`, `tools/merge.py`, used by `modules/wolf_irq.py` and `qgen/pfbuild.sh`, and `tools/topbench/merge.py`, used by `qgen/topbench-gen.sh` [C31].

Of the 16 of 88 DOS modules that failed, all translate today. `WINDOWS/SETUP.EXE` and `DOS/DRVSPACE.EXE` then overflow the 3 MiB module slot, which is for the Bank work [C32].

### Pass acceptance, for every tier after tier 0

- Run each acceptance input with the pass off, with it on and against original x86 under [PLAN B](PLAN.md#b-establish-an-oracle). Start from identical CPU, memory and external reads. Compare without sampling at matching guest boundaries, including affected exits and faults.
- Require equal registers, segments, IP, defined flags, changed bytes, ordered external effects, faults and restart progress. Mask only architecturally undefined bits. Resolve disputed results with hand-derived vectors. Stop at the first unexplained difference.
- Show the rewrite fired and the changed path executed natively. Record sites, translated retirements and fallback reasons separately. Reject unexercised rewrites, lost required sites, lower site count or unexplained fallback growth.
- Demonstrate a deliberately broken variant fails on the expected observable. Keep the module inside the 3 MiB slot.
- A change outside `lisa` is allowed only as a versioned IR addition.
- Speed stated only from paired P4 runs. Otherwise marked unmeasured.

## CLE design

[DESIGN.md](cle/DESIGN.md) describes `x86bart/cle`. Flat and MZ are built, with LZEXE, PKLITE, EXEPACK and SLR [C10]. It is CLE, the fourth part of BART (ADR 0010).

Comparison of the library with the Python readers, made before they were deleted [C20]:

| What | Inputs | Result |
|---|---|---|
| `load_image` against `tools/frinc.py`, all 4 flag combinations | 1,607 distinct files (347 MZ, 27 COM, 11 device driver, 1,222 other) and 12 embedded members | same image, entry, fixups, notes and rejection message. `frinc load` did not print notes for a rejected file before this switch, and does now. |
| Damaged copies of the packed files | 5,600, 100 for each of 56 packed files | same. On 79 of the 22,400 loads the Python reader died, and `frinc` rejects. |
| `mz_members.members` against `frinc.members` | 1,607 files | same, 12 members |

For LZEXE the Python reader called the C decoder, so that part was not a second implementation. Files inside compressed setup archives other than ZIP were not opened. `check-cle.py` now compares a new `frinc` with one built before a change [C18].

Three reviewers found these seven gaps in the first design. DESIGN.md now answers them. The NE and LE answers are untested. The repro scripts are copied to `firmware/build/bart-suite/container/reviewers` [C14] and were not re-run.

| Finding | Change needed |
|---|---|
| Failing the whole file is too strict: 213 of 215 NE files have a rejected segment, `SORT.EXE` needs a short-page flag. | Status per region, flags on open |
| The DOS program inside NE, LE and W3 files is unreachable, 258 such loads. | Always expose it as its own module |
| The entry loses CS:IP. Two CS:IP values give the same offset. | Keep segment and offset |
| NE fixups cannot say internal, import or additive. | Separate target kind and additive flag, keep the OS subtype |
| LE without an MZ header counts as flat, and COM and driver rules are missing, 40 driver files. | Detect `LE` and `W3` at offset 0, pass a COM or driver hint |
| File facts are lost: segment sector, long names, fixup order, member length. Sorting changes 10 LE objects. | Keep them as parsed, in file order |
| Packers stack: 6 files are PKLITE then EXEPACK. | State the order, drop the single `packer` field |

The suggestion that came with them: return parsed records as they are in the file, and let the caller decide what to reject, relocate or ignore. The bare LE, rejected segment and long name cases use constructed or altered inputs for part of their proof.

## Command line

Proposed by the owner and checked against the code. Only `clets` and `qgen` are built. The model is GCC: one driver, one tool per stage, a file between every two stages.

| Tool | In, out | Like | Today |
|---|---|---|---|
| `frinc` | input of any stage in, Bartfile out | `gcc` driver | reads files only: `load`, `driver`, `members`, `unlz` |
| `clets` | `win.exe` in, `win.exe.cle` out | angr's CLE | built, with `--format com\|exe` to override detection. `qgen` reads its output |
| `qgen` | `.cle` in, `.ir` out | `cc1` | built: `qgen IN.cle [--starts LIST] -o OUT.ir`, marked IR [C29]. The older environment form is still used [C23] |
| `lisa` | `.ir` in, `.ir` out | `opt` | `lisa IN OUT --tier N [--base SEGMENT]` |
| `qgen-emit` | `.ir` in, folder of C out | `llc` | `qgen-emit IR OUTDIR [--base SEGMENT]`, writes 16 C files, a table file and a config file |
| `$(CC)`, `ld -r` | folder in, one `.o` out | cross GCC | one linked unit per Bank |
| `frinc-pack` | `.o` in, Bartfile out | `ld` | `modules/pack.py`, `tools/dosbanks.py` |
| `frinc-dump` | CLE file or Bartfile in, text out | `objdump`, `javap` | none |

- Every tool takes `-o` for its output and `-` for stdin and stdout. Pipes end at the IR, because the C stage is a folder.
- The driver has no verbs. It starts at the stage the input suffix names. Its options: `-o FILE`, `-d DIR` for a Disk image, `-O N` for the Tier, `--emit=cle,ir,c,obj,bart`, `-x KIND`, `-v`, `-n`, `--save-temps`, `-j N`, and `--backend=c` kept free for a second back end.
- Switches for single Passes exist only in `lisa`, for development. This waits for the owner's word. A Pass is accepted per Tier, so the driver takes only the Tier.
- `qgen` builds its fixed QEMU arguments itself. The environment form still takes them from the caller.
- The IR from a CLE file is `bart-ir 2`. It names the load segment it was built at, `0x2000`, and marks the values that move with it: `!` for a segment, `^` for a linear address. `range`, block keys and `next` always move. A literal segment is not marked. `lisa` and `qgen-emit` fill the marks for `--base`, and the result is `bart-ir 1`. Without `--base`, `qgen-emit` writes C with `RS` in the marked values and links no unmarked jump in marked IR to a block. `--base` is for tests. The environment form still writes `bart-ir 1` [C29].
- Every fixup word in a translated instruction ends in a mark, or the instruction goes to the interpreter, or `qgen` fails. The case seen: `xor eax,eax` then `mov ax,SEG`, where QEMU folds the value into a plain number [C30].
- `lisa --base` refuses a segment at which the code itself would wrap.
- Without `--starts`, `qgen` starts at the entries of the CLE file and feeds the starts it finds back, with one more run for the layout above 1,024 blocks [C28].
- A `--starts` list has lines of `proc` or `entry`, segment and offset, the segment relative to the load segment. It replaces the entries of the CLE file.
- `frinc-pack` cuts Banks. The compiled code does not depend on the cut: a jump to another function already returns to the runner with a function number, and the runner calls through a table [C24]. With program-wide function numbers the code is compiled once. Today `tools/dosbanks.py` cuts the C text before compiling, at about 2.1 MB and 1,023 functions for each Bank. Banks cover ascending ranges of Guest addresses, so the cut is a cut of an ordered list.
- The Device maps code pages itself, 64 KiB each, into a fixed address [C25]. Every Bank is linked for that one address, so two Bartfiles cannot be mapped together today. How Bartfiles are linked and chosen at run time is open.

Order: the CLE file format and `clets`, then `qgen` reading it, then `-o` on every tool, then the driver, then `frinc-pack`.

## Bartfile

Owner decisions. The prototype in `firmware/build/bart-suite/bartfile` predates some of them and still uses SHA-256, a hash per Bank and a signature [C15].

| Decision | Detail |
|---|---|
| One file | One Bartfile per Guest program, `win.exe.bart` for `win.exe`, however large. |
| Banks | The parts of a Bartfile. Their boundaries are decided later. |
| Sizes | Every size is one unsigned 32-bit integer. Limits are tuning parameters, not format. |
| Program identity | A CRC of the original program in the header. No cryptographic hash. |
| Integrity | One CRC in the header over everything after the header. A Bartfile is valid as a whole or not at all. No checksum per Bank, no partial exchange, no incremental translation. |
| Place on SD | `bart/cache` mirrors the Guest directory of the program: `bart/cache/win/win.exe.bart` for `C:\WIN\WIN.EXE`. The same place whichever Disk image is active. A program with the same path and another CRC is interpreted. Revisit when this runs into a limit. |
| No signature | No keys, no signing, no cryptography. The Device checks two things: the firmware version the Bartfile was built for, and the CRC of the Guest program. Revisit when this runs into a limit. |
| Today's modules | Already follow the no-signature rule: an 80-byte envelope with one CRC-32 and the firmware version (`tools/seal.py`, `modules/envelope.h`). Identifiers that were SHA-256 are CRC-32. |
| Entry map in memory | Kept resident while in use, as small as possible, and dropped least recently used first. |

The 3 MiB slot is a firmware choice from the loader experiment, with no recorded reason. The number is written out on 20 code lines in `modules`, `tools` and `tests`, among them `modules/p4/loader.c:27` and `modules/catalog.h:23` [C16]. It is information for tuning, not a format limit.

## Open

- Which assembly files count as cruft. x86bart holds only three, all test inputs: `tests/far-jump.asm`, `tests/dos-exec.asm`, `tests/pf/pftest.asm` [C13].
- Where translated time goes on the P4. Deferred by decision until the foundation is committed.
- [Issue 0003](docs/issues/0003-find-code-starts-without-a-recording.md): discovery against "translate the whole program, no profiling". `tools/seeds.py` and `tools/topbench/seeds.py` take code starts for Wolf3D and TopBench from a memory dump and an execution trace of a real run. How much executed code static discovery from entry and fixups misses is not measured. Measure before discovery is ported, and before translation on the Device is planned.

## Contradictions with current documents

Lines checked with [C9].

| Document | Says | Now |
|---|---|---|
| PLAN.md line 106 | IR private and in memory, no optimizer framework. | IR stored as text, with a tier table in LISA. |

## Commands

Run from the repository root. `B` is `firmware/build/bart-suite`.

`B` was cleaned on 2026-12-20 and only `B/emm386` is left. Every `B/` path in this document names a file that no longer exists, so those rows are records of past runs and cannot be repeated as written.

| Id | Command | Result |
|---|---|---|
| C1 | `python3 -B` script: every row of `B/step1-inventory.md` against `os.path.exists` in `x86bart` | keep 132 of 134 present, port 31 of 33, delete 3 of 61 present. The 4 absent keep and port files are `aot.c.inc`, `unlz.py` and the 2 QEMU patches. |
| C2 | `B/baseline.sh fast` | 23 jobs: 7 agree, 16 differ. See [C22]. |
| C3 | `find B/baseline/kept -name result \| wc -l`, `wc -l B/inputs/jobs.txt` | 23 kept results. 2,130 emitter inputs. |
| C4 | `cat x86bart/qgen/CMakeLists.txt x86bart/qgen/build.sh`, `ls x86bart/qgen/src`, `grep -n 'tcg.c\|ir_write\|split' x86bart/qgen/src/adapter.c` | No patch is applied. `adapter.c` includes `tcg.c`, writes through LISA's `ir_write` and reports split blocks. Only `qgen` and `qgen-emit` programs. A fresh QEMU build was not repeated. |
| C5 | `qgen` on inputs `j1`, `j3`, `j2130`, then `lisa IN OUT --tier 0` and `cmp` | identical on 3 of 3. The previous session reported all 2,130, not repeated. |
| C6 | `lisa` on an IR with a changed header | rejected, exit 1. A wrong but well-formed value is accepted, as there is no checksum (reported, not repeated). |
| C7 | `grep -n 'frinc\.\|FRINC' x86bart/tools/translate-mov.py x86bart/tests/probe-entry.py` | `translate-mov.py` needs `FRINC` set for every DOS program it loads. `probe-entry.py` was not run. |
| C8 | `ls x86bart/qgen/*.sh`, `cat x86bart/qgen/build.sh` | `build.sh` still takes commands from `ninja -t commands` |
| C9 | `grep -n` and `sed -n` on `x86bart/PLAN.md`, `x86bart/README.adoc`, `docs/adr/0009-*` | lines as named |
| C10 | `ls x86bart/cle`, `cat x86bart/cle/cle.h` | library and `DESIGN.md` present |
| C11 | `ls B/ir-proto` | prototype sources present |
| C12 | `grep -rnE '(aot_.*read\(\)|aot.*read_text|read\(\)\.count|open\(f\)\.read|source\.read_text|path\.read_text\(\)|dosblocks\.generate\()' x86bart/tools x86bart/modules --include='*.py'` | 10 files read generated C: `dosboot.py`, `merge.py`, `topbench/merge.py`, `glue.py`, `translate-mov.py`, `dosblocks.py`, `doskernel.py`, `segments.py`, `wolf_irq.py`, `pack.py` |
| C13 | `ls` and `wc -l` per folder, `find . -name '*.asm'` | as in the tables |
| C14 | `ls B/container/reviewers/*/repro` | scripts for 3 reviewers |
| C15 | `grep -n 'SHA\|sign\|hash' B/bartfile/bartfile.c` | SHA-256, `chunk-hash`, signature |
| C16 | `grep -rnwE '0x300000\|3u << 20' x86bart/modules x86bart/tools x86bart/tests --include='*.[ch]' --include='*.py'` | 20 lines |
| C17 | `ctest --test-dir firmware/build/host -R '^(lint\.\|docs\.paths)'` | 10 of 10 pass. Ruff and shellcheck include `x86bart`. |
| C18 | `x86bart/tests/check-cle.py --frinc NEW --reference OLD --mutants 100 B/inputs/guest software` | 0 differences. A planted bug in the PKLITE fixups was reported. The check does not compare the notes of a rejected file, `check-corpus.py` does. |
| C19 | `python3 -B x86bart/tests/check-pklite.py`, `check-corpus.py` with `FRINC` set | pass, 17 corpus tests |
| C20 | All `translate` jobs of `B/baseline.py full` and `fast`, run before and after the switch, result folders compared byte for byte | 2,405 jobs, 0 differ. 1,555 succeed and 850 are rejected with the same message. 125,003 instruction sites, 118,824 basic blocks, 184,439 DOS block entries. |
| C21 | `check-packed-mz.py --image IMG` for `dos.img` and `windows.img`, `FRINC` set | 20 and 21 file images match original x86 at entry, as before |
| C22 | `B/baseline.sh fast` after the switch | 7 of 23 agree, 16 differ, the same 16 and the same 813 files as before the switch. The kept results predate the REP check in `runtime/aot_gen.h` and are not yet accepted. |
| C23 | `grep -rln 'AOT_MEM' x86bart B/baseline.py B/cle-proto` | `glue.c` reads it. Users: `tools/dosblocks.py`, `tools/translate-mov.py`, `modules/wolf_irq.py`, `tests/probe-entry.py`, `qgen/gen.sh`, `qgen/topbench-gen.sh`, `B/baseline.py`, `B/cle-proto/common.py` and `qgen.py`. |
| C24 | `grep -n 'define CHAIN\|define JUMP_OUT' x86bart/runtime/aot_gen.h`, `grep -n 'aot_fn\[f\]' x86bart/runtime/aot_run.h`, `sed -n 54,61p x86bart/tools/dosbanks.py` | `CHAIN` stores function and label and leaves the function. The runner calls `aot_fn[f]`. `dosbanks.py` turns a jump to another Bank into `JUMP_OUT`. |
| C25 | `grep -n 'define SLOT\|define PAGE\|mmu_hal_map_region' x86bart/modules/p4/loader.c`, `grep -n '0x4a000000' x86bart/modules/pack.py` | Slot `0x4a000000`, page 65,536, mapped by the loader. `pack.py` links every unit at that address. |
| C26 | `bash B/cle-proto/prove.sh` | 172 of 172 programs gave the same QGen output through `clets` at two load addresses. Measured before `--base` was removed. The damage test accepts no damaged file. |
| C27 | `bash B/cle-proto/prove.sh`, part `qgen.py`, run before `--base` was removed. It no longer runs. | 172 programs at two load addresses: the IR from the CLE file is identical to the IR from the memory image, with the entries of the file and with a start list, 344 of each. 2,752 damaged or non-CLE inputs are rejected with no output file. |
| C28 | `x86bart/tests/check-qgen.py --clets CLETS --frinc FRINC --qgen QGEN --bios PC_BIOS --lisa LISA --emit QGEN_EMIT --damage CLE_DAMAGE B/inputs/guest software` | 1,619 inputs, 390 programs, 389 distinct. The CLE file holds what `frinc load` gives. |
| C29 | the same run | At three load addresses the filled IR is identical to the IR of the loop over the memory image, 1,170 of 1,170, and 2,340 of 2,340 with start lists. `qgen-emit` writes the same C from the marked IR, 390 of 390. A removed mark is noticed, 214 of 214. 81 programs above 1,024 blocks. |
| C30 | the same run, then with the fallback removed from a copy of `adapter.c` | 4 constructed programs pass, no program of the run uses the fallback. Without it `qgen` fails on `xor eax,eax / mov ax,SEG`. |
| C31 | `grep -rn 'dosblocks\.\|merge\.py' x86bart --include='*.py' --include='*.sh'` | the files named under Ledger |
| C32 | `translate-mov.py --full-blocks` on the 16 files, `B/reloc-proto/sixteen.py` | 14 are built, packed and signed. 2 fail with `ld: slot overflow`. None was run. |
| C33 | `B/reloc-c/lower.py` with the tools before and after, `compare.py` | 464 DOS jobs. 95 succeed on both paths with 190,873 sites on both, the same tables and images, and the same C except 44 `cs_base` lines of equal value. 369 fail on both. |
| C34 | `B/reloc-c/verify.py` on Mac, verifier exact on everything x86 defines, at two load addresses | `ATTRIB`, `CHKDSK`, `MEM`, `FC`, `XCOPY`, `SUBST` and `LABEL` are clean. `WOLF3D` does not end by itself: no mismatch in 1,261,000 and 1,266,000 calls when stopped after 25 minutes. The scripts are deleted. |
| C35 | `B/reloc-c/plant.py`, `verify.py wrong label` | Caught: wrong carry, wrong AF after add, wrong OF after a shift by 1, one memory bit, wrong AF in the final flags, a wrong load-address mark. A flipped undefined AF passes. The scripts are deleted. |
| C33 | `tests/baseline.py record --tools T --inputs I --keys K --out A`, the same with `--out B`, then `tests/baseline.py diff A B`. `T` is a build of `x86bart/qgen`, `I` is `firmware/build/baseline/inputs` | 22 jobs, 564 files, 0 differ |
