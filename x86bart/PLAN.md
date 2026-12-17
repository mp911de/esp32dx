# Make x86bart a static translator for DOS binaries

Proposed, awaiting Mark's clearance. A user supplies a binary and gets a relocatable RISC-V object, a runtime header, and a coverage report. The first release targets 16-bit DOS programs on a 386. The host still supplies the PC. The test of generality is translating a previously unseen program without editing x86bart, collecting a trace, or rebuilding ESP386DX.

Land A, B, C, D, E, F in order. Only A branches from trunk. Each dependent unit gets its own branch and worktree off its verified predecessor. No independent implementation branches. The existing programs share the same generator and comparison path.

| Unit | Needs | Files in scope, relative to x86bart unless stated | Mark reviews |
|---|---|---|---|
| A. Recover the baseline | Trunk | qgen scripts, firmware-patches, ../firmware/{cmake,patches}, build definitions, tests | Integration and missing inputs |
| B. Establish an oracle | A | runtime/aot_verify.h, tests, qgen/pf*.sh | Any reference disagreement |
| C. Share the translation inputs | B | tools, qgen generation scripts, profiles, tests | |
| D. Translate once | C | qgen/src, tools, tests, ../firmware/patches/qemu | Backend selection |
| E. Separate machine and module | D | runtime, adapters, tests, ../firmware/{cmake,patches} | Runtime interface |
| F. Publish the command | E | CLI, build definitions, README.adoc, tests, superseded scripts | CLI and release scope |

## What users get

Proposed command line, with a configured RV32 compiler and ABI matching the host.

```sh
x86bart inspect sample.exe
x86bart translate hello.com --target esp32p4 -o hello.o
x86bart translate sample.exe --target esp32p4 -o sample.o
x86bart translate wolf3d.exe --profile profiles/wolf3d.toml --trace run/trace.txt --target esp32p4 -o wolf.o
x86bart verify sample.exe --runner tiny386 --until dos-exit
```

Inspect reports format, entry, stack source, fixups, and any reason to refuse the image. Translate writes a linkable object plus a matching header and JSON report beside it. Include the required runtime ABI, ISA, compiler flags, entry points, guarded ranges, and each fallback address and reason. Report discovered blocks separately from observed execution. No claim of full coverage from a trace.

Verification regenerates host code for the same module and runs the original x86 and translated paths on the same inputs. Label host and RV32 results separately. Fail on missing evidence, zero translated work, mismatches, timeout, malformed input, unsupported format, or tool failure. Reject a partial translation on `--no-fallback` if any reachable exit needs interpretation or has an unresolved target. Publish no partial output on failure.

| Input | First release |
|---|---|
| DOS COM | Explicit COM format or .com suffix. Load at PSP offset 0100h. The host supplies the PSP and initial registers. |
| DOS MZ | Validate header, declared file size, entry, relocation words, and segment arithmetic. Map the load module relative to its load segment. Accept conventional unpacked real-mode images. |
| Existing workloads | Retain Wolf3D's tested unpacking path, TopBench's captured image import, and PFTEST.COM. Require a matching original image for profiles. Preserve guarded virtual 8086 execution under EMM386. |
| Outside scope | Unknown packers, overlays without a loader, NE, PE, ELF, 32-bit protected-mode translation, and x86-64. Reject detected incompatible containers. Interpret unsupported execution modes in the PC host. No stand-alone DOS replacement. |

The target is an object linked into a host. Guest relocation changes x86 segment values. The RISC-V linker resolves native symbols. Keep those operations separate. A second target needs its own ABI and execution checks.

## Which code earns its place

| Evidence | Decision |
|---|---|
| [QEMU lift](qgen/src/aot.c.inc#L307), [block discovery](qgen/src/aot.c.inc#L333), [chaining](qgen/src/aot.c.inc#L523) | Keep the decoder, work queue, and direct edges. Isolate QEMU types and its version in one host tool. Reject unknown conditions instead of emitting the constant false at line 129. |
| [Wolf seeds](tools/seeds.py#L5), [TopBench seeds](tools/topbench/seeds.py#L3) | Keep two input importers. Wolf uses relocation records. TopBench infers candidates from snapshots. Preserve that distinction. Drop dead branches and the duplicate seed writers. |
| [Wolf merge](tools/merge.py#L15), [TopBench merge](tools/topbench/merge.py#L6) | Both inspect emitted tokens. Wolf even retains the first literal for unexplained changes. Replace inference with fixup provenance before printing C. Keep the two-load comparison as a test. |
| [Width rewrites and patched jumps](tools/merge.py#L75), [IRET rewrite](tools/glue.py#L5) | Delete text rewriting after parity. Carry instruction address and operand width directly. Preserve upper register halves unless data flow proves them dead. |
| [Entry checks](runtime/aot_run.h#L436), [memory paths](runtime/aot_run.h#L102), [state import](runtime/aot_run.h#L344) | Keep guarded entry, restartable strings, and fault handling. Move tiny386 internals, VGA, mapping, and scheduling to its adapter. Replace file-static execution state with per-machine state. |
| [Build command extraction](qgen/build.sh#L5), [native relinking](qgen/native.sh#L7), [generation failures](qgen/gen.sh#L7) | Replace scraped Ninja commands and shell eval with explicit build targets. Propagate generation failures. Retire wrappers only after migrating callers. |

## Translation pipeline

```text
COM / MZ / imported snapshot
          |
          v
Image     bytes, load origin, entry CS:IP, stack, typed fixups
          |  optional hints and profile counts
          v
Discovery work queue keyed by mode, relative CS and IP
          |  QEMU i386 decode and TCG lift
          v
Block     source spans, typed operations, effects, exits
          |  validate, group blocks, place hot functions
          v
C         functions, entry table, byte guards, module descriptor
          |  target GCC
          v
RV32 .o   + runtime ABI header + translation report
```

Start at the executable entry and follow direct calls, branches, and fallthrough. Preserve distinct segment aliases of the same linear address. A trace adds candidates and weights. It never authorizes execution. An indirect transfer dispatches by the actual guest target. An unknown target returns to the host. Unvisited bytes remain data until reached.

Keep the intermediate representation private and in memory. Start with the operations already handled by [aot_emit](qgen/src/aot.c.inc#L181). Record widths, register slices, defined flag bits, memory access kind, instruction boundaries, and explicit exits. No optimizer framework or second x86 decoder.

For example, a segment immediate covered by an MZ fixup becomes a 16-bit sum of the original word and the load segment. An equal literal elsewhere stays literal. Mark the source before TCG folds constants. If the front end cannot preserve that association, specialize the block to a checked load base or interpret it. A snapshot delta alone never proves a fixup. Do not silently reuse the first value.

Profiles may supply image identity, entry hints, observed counts, and exclusions. They cannot inject C or waive byte checks. For Wolf3D's two changing branch sites, first exit to the interpreter. If that misses the performance gate, compile separately guarded byte variants with ordinary branch semantics. Any other bytes force fallback. Keep the legacy path until this passes.

## Runtime contract

| Owner | Contract |
|---|---|
| Module | Immutable descriptor with ABI version, required host features, image spans, fixups, entry table, and generated functions. Refuse incompatible hosts before entry. |
| Machine | Owns full 32-bit registers, EIP, flags including direction, segment selectors and bases, execution mode, memory, pending events, and fault state. Bind one module instance per loaded image. |
| Adapter | Supplies checked read, write, and read-for-write operations, optional direct RAM spans, invalidation, and interpreter dispatch. Owns DOS, I/O, interrupts, paging, and device side effects. |
| Dispatcher | Run with an instruction budget. Return reason, resume CS:IP, work consumed, and fault details when present. Materialize flags at the boundary. Internal chaining must honor the same guards and budget. |

Guard the execution mode, mapping, load base, and relocated instruction bytes before entry. Cache validity only while all writers are tracked. Invalidate on guest, interpreter, DMA, or mapping changes. Recheck bytes on reentry if the host cannot track writes. A code store completes once and exits before stale code runs.

| Exit | Who acts next |
|---|---|
| Dispatch | Host looks up the next CS:IP. A miss runs the interpreter. |
| Interpret | Host runs the unconsumed instruction once. For Wolf3D's OUT, the device sees one write. Resume at the resulting PC. |
| Yield | Host services a budget boundary or pending event at the next legal instruction boundary. |
| Fault | Return vector, error code, fault address, and restart PC. Preserve completed REP iterations and their register updates. The host delivers the fault once. |
| Stop | Return control to the host with the guest stop reason. |

## Keep C as the first backend

[ADR 0009](../docs/adr/0009-x86-translation-through-c.md) records a working C route. The [benchmarks](README.adoc#_benchmarks) show different outcomes for Wolf3D turning and route execution. They do not isolate compiler quality. The existing text rewrites are a reason to change where semantics live. They give no evidence that GCC is the bottleneck.

| Choice | What it buys | What must be proved |
|---|---|---|
| C and GCC | Reuse the Mac path and P4 toolchain. GCC handles register allocation and object emission. | Check overflow, shift counts, aliasing, alignment, and high halves across host and RV32 optimization levels. |
| Direct RV32 assembly assembled into an object | Control spills, branches, and register use. | Own allocation, ABI calls, branch ranges, and relocations. Require a measured end-to-end gain. |
| QEMU TCG RISC-V backend | Reuse instruction selection. | Resolve the JIT buffer, CPU state, and helper address dependencies identified in ADR 0009. Defer until a linkable example exists. |

After clearance, inspect generated assembly and measure dispatch, guards, helpers, and translated bodies separately. Only prototype direct assembly if body cost explains the missed target. Use the same block inputs, guards, host ABI, and compiler settings. Proposed switch threshold is at least 10% lower median time on a full workload, no other workload slower by over 5%, no larger firmware, and zero semantic differences. Otherwise keep C. No backend race has run.

## Verification rules for every unit

Sequence Work into Verifiable Units puts the reference run first. Subtract Before You Add removes the duplicate script paths before adding the public CLI. Keep old and candidate builds separate until each comparison passes.

1. Record trunk first. Use the same media, toolchain, load addresses, input events, build flags, and device configuration for the candidate. Keep the original A baseline throughout. Compare with the predecessor too. A missing baseline blocks the claim.
2. Run TopBench through its menu and benchmark loop, Wolf3D level one turning and route separately under EMM386, a plain DOS run, and PFTEST. Record native entries, fallbacks by reason, and instructions executed in each engine. Require translated work in each intended region. Compare guest results and device actions, never stored binary hashes. Retain Gate proof sheets.
3. For each performance box, use five paired runs in alternating order. Fail a median time increase over 5% against either baseline. Repeat noisy comparisons before accepting. Measure host generation with elapsed time on identical inputs. Measure P4 time per TopBench pass and per Wolf3D page flip separately with the SLogic32 U3 on D2, GPIO15, at 50 MHz per [wiring](../docs/logicanalyzer.md). Record linker sizes and peak RAM. Fail if the configured budget is exceeded. Missing hardware means unverified. Device runs require separate clearance.
4. Report the first divergent input, load base, CS:IP, bytes, decoded operation, state delta, and replay command. Keep new failures separate from known [tiny386 discrepancies](../docs/requirements.adoc#L187). Block the affected native path until resolved.

## A. Recover the baseline

- [ ] Start from trunk. Limit edits to row A. Restore reproducible optional builds for the existing workloads.
- [ ] Recover trace flags and the firmware changes required by [fwbuild.sh](qgen/fwbuild.sh#L2). The active patch series ends at 0026. Reconcile 0027 through 0037 and the alternate 0034 before applying anything. Use the dependency manifest and numbered mail patches with Gate trailers. Keep translations opt-in.
- [ ] Unit check. Build twice from clean inputs. Assert generation failures stop the build and no stale module gets linked.
- [ ] Live check. Run the workload matrix with translation off and on. Record which paths actually execute. Run the ordinary native Gates with translation disabled.
- [ ] Performance check. Establish the paired trunk measurements above using the recovered legacy build. Historical scores are context only. Stop if the legacy build cannot be reproduced.

## B. Establish an oracle

- [ ] After A, edit row B only. Add strict replay beside sampled diagnostics. [The verifier](runtime/aot_verify.h#L18) tolerates some RAM differences, samples busy functions, searches forward for a matching state, and counts flag differences as good runs at lines 88 to 98.
- [ ] Unit check. Clone the same initial CPU and memory. Run original x86 in tiny386 and generated code to the same instruction boundary. Compare full registers, segments, IP, defined flags, changed bytes, ordered I/O, faults, and REP progress. Mask only architecturally undefined bits for that operation. Never mask arbitrary RAM. Replay external reads and capture writes without repeating real device effects.
- [ ] Demonstrate failure on an incorrect carry, a high-half clobber, one changed RAM bit, a duplicate OUT, and an off-by-one REP restart. Check hand-derived x86 vectors independently of tiny386 for disputed cases. Unresolved differences block acceptance.
- [ ] Live check. Run the matrix without sampling on bounded replay windows. Run [pf.sh](qgen/pf.sh) with the verified binary. Compare all 17 result words and ordered fault records in [pftest.asm](tests/pf/pftest.asm#L371). Require native faults. The completion line alone proves no fault semantics.
- [ ] Performance check. Apply the P4 limits with verification disabled. Record strict replay elapsed time separately.

## C. Share the translation inputs

- [ ] After B, edit row C only. Add COM and MZ readers that produce the same Image as the snapshot importer. Seed discovery at the executable entry without a trace. Replace duplicated seed and merge machinery with one path. Keep workload data and import rules separate. Remove dead branches, hard-coded paths, and shell failure masking.
- [ ] Unit check. Cover three-field and four-field traces, CS aliases, malformed records, COM origin, MZ bounds, and an ambiguous relocation. Reject unexplained differences or explicitly fall back.
- [ ] Live check. Regenerate both workloads and PFTEST in clean directories. Compare B's replay and coverage reports. Explain each lost entry before removing old scripts.
- [ ] Performance check. Apply host generation and P4 limits.

## D. Translate once

- [ ] After C, edit row D only. Introduce the private block representation at the TCG boundary. Emit C once. Replace token differencing, register regexes, jump substitution, and IRET patching as each equivalent operation passes. Retain the old generation path for comparison until parity.
- [ ] Unit check. Translate a fixture with equal fixed and relocated literals. Run it at three legal load bases, including one unseen during generation. Test wrapping arithmetic, unknown helpers, segment aliases, upper halves, and changed branch bytes.
- [ ] Live check. Run B against host C and the same vectors compiled for RV32 on a target runner. Compare state after each exit. Recheck the workload matrix and exercise both Wolf branch variants and an unknown byte.
- [ ] Performance check. Apply host and P4 limits. Review the backend evidence before committing to another emitter.

## E. Separate machine and module

- [ ] After D, edit row E only. Move PC policy into the tiny386 adapter. Link the same module to a minimal test host with memory and exit callbacks.
- [ ] Unit check. Interleave two machines at different load bases. Check independent state, incompatible ABI rejection, mapping changes, DMA, code stores, budget exhaustion, and a fault midway through REP.
- [ ] Live check. Run a small arithmetic COM through both hosts to the same guest exit. Run the matrix through tiny386 and the full native Gate workflow. Check DOS and Windows still boot with translation enabled and unrelated programs stay interpreted.
- [ ] Performance check. Apply P4 limits. Compare adapter overhead and memory against A before accepting the interface.

## F. Publish the command

- [ ] After E, edit row F only. Expose inspect, translate, and verify. Compile and combine generated units into one relocatable object. Check its RISC-V machine type, ABI, and unresolved symbols against the adapter contract. Replace remaining build wrappers. Document dependencies, supported modes, and fallback diagnostics. Resolve the generator and runtime provenance questions in ADR 0009 before redistribution.
- [ ] Unit check. Reject a truncated MZ, incompatible container, unavailable compiler, stale profile, and unresolved strict exit. Require a diagnostic and nonzero status.
- [ ] Live check. Use a held-out COM and a multi-segment MZ with a far call and relocation. Translate both without profiles or traces in a clean directory outside ESP386DX. Link the objects into the test host, execute on RV32, and match the original x86 exit state and observable output. Require the far call to execute natively. Repeat the workload matrix.
- [ ] Performance check. Apply host and P4 limits. Record cold CLI time, object size, and peak memory. Mark reviews the actual CLI transcript and remaining fallbacks before release.
