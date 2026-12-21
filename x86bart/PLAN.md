# Make x86bart a static translator for DOS binaries

The [SD module experiment](modules/README.md) used existing translated TopBench and Wolf3D objects. The Mac Gates now rebuild both. The general translator remains proposed. A user supplies a binary and gets a relocatable RISC-V object, a runtime header, and a coverage report. For ESP386DX, the host packs a Bartfile for installation on SD. The first release targets 16-bit DOS programs on a 386. The host still supplies the PC. The test of generality is translating a previously unseen program without editing x86bart, collecting a trace, or rebuilding ESP386DX.

## Baseline work first

1. Run the [ratio Gates](SUITE.md#baseline-ratio-gates) with focused verification. Keep the image Gate separate until step 3. Mark sets the limits.
2. Continue from the [in-place measurements](docs/variant3.md). Measure oversized candidates on the Mac. Use both distances from `check.py limit` and count improvements of at least 0.1 RV instructions per x86 instruction. Investigate the remaining per-site fault exits and register spills. Preserve step counting, restart state, memory effects, self-modifying code checks and execution coverage. Require linked equivalence on changed paths, constant-cost lookup and a release module within 3 MiB. No Bank splitting to meet a limit.
3. Remove the image and header samples. Replace their use in recognition and relocated code validation. Reject stale Guest code after a load, remap or write. Require the image Gate and review the format for smaller fragments.
4. Fix QGen discovery. Separate MEM's option table and buffer from startup code. Keep real patches in Wolf3D protected. Recheck named sites, data overlaps and veto counts with the same workloads.
5. Reprice entry and exit for CHKDSK, FC and MEM after the veto changes. Compare dispatch and state transfer separately. Mark decides changes to tiny386's CPU structure and all Device work. Fusion comes later in LISA Tiers.

## Wider release plan

The [Bartfile decisions](SUITE.md#bartfile) supersede earlier references below to signing, keys and recognition samples. Historical experiment results describe their original formats.

Start the corpus and reference runs (P) alongside baseline recovery (A). Run B through F in order. G tests the frozen F release against executables selected independently in P. Existing SD measurements cover part of E. Keep the static build for paired measurements. A missing historical input blocks the corresponding baseline claim. Record the gap and continue independent corpus and interpreter checks.

| Unit | Needs | Files in scope, relative to x86bart unless stated | Mark reviews |
|---|---|---|---|
| P. Select corpus and record x86 behaviour | Trunk | tests, test media manifest and guest scenarios | Corpus strata and observable results before selection |
| A. Recover the baseline | Trunk | qgen scripts, firmware-patches, ../firmware/{cmake,patches}, build definitions, tests | Integration and missing inputs |
| B. Establish an oracle | A | runtime/aot_verify.h, tests, qgen/pf*.sh | Any reference disagreement |
| C. Share the translation inputs | B | tools, qgen generation scripts, profiles, tests | |
| D. Translate once | C | qgen/src, tools, tests, ../firmware/patches/qemu | Backend selection |
| E. Separate machine and module | D | runtime, adapters, tests, ../firmware/{cmake,patches} | Runtime interface |
| F. Publish the command | E, P development cases | CLI, build definitions, README.adoc, tests, superseded scripts | CLI and release scope |
| G. Blind installation | P, F | tests, run reports | Compatibility claim and exceptions |
| H. Translate the installed workloads | P inventory, B oracle, E runtime, F packaging | image loaders, translated modules and workload gates | Per-component native execution and remaining interpreted code |

The scope is every kind of Guest program ([ADR 0012](../docs/adr/0012-one-translator-for-all-guest-code.md)). The first step is conventional unpacked 16-bit COM and MZ. Arbitrary input means the producer accepts an unknown file for inspection and reports its disposition. Count successful acceleration, correct partial execution, total fallback, rejection and divergence separately. A DOS process reaching its exit entirely in the interpreter earns zero translation credit.

## What the SD results establish

On one experimental firmware with 16 MiB guest RAM, replacement produced a TopBench median of 816. Wolf3D turning produced 40.52 and 40.24 guest flips/s in plain DOS and 38.35 under EMM386. Removal restored interpretation. The final loader retains a 3 MiB arena after first activation. First allocation, concurrent residency and reproducible packages from original media remain open. The 32-state RV32 comparison exercises one block. Sampled verification still reports flag differences. The host mixer checker has since been corrected and both interpreter routes pass. [Device results](modules/p4/RESULTS.md), [RV32 check](modules/rvcheck.py), [interpreter replays](tests/reference-runs.md).

## Inputs to recover or retire

| Consumer | Dependency in the current path | Evidence required to retire it |
|---|---|---|
| Generator build | Patched QEMU 8.0.5, configured i386-softmmu tree, Meson environment, scraped Ninja compile and link commands, QEMU PC BIOS directory. [Build](qgen/build.sh), [generation](qgen/gen.sh) | Recreate the host generator from pinned inputs in a clean directory. Record tools and flags. |
| Wolf image and discovery | Packed original, unpacker layout, unpacked bytes and fixups, captured conventional RAM, trace with counts, fixed load segment and second base 13 paragraphs away, hand-picked entries and exclusions. [Unpacker](frinc/unlz.c), [seeds](tools/seeds.py), [placement probe](tools/place.py) | Derive the image and fixups from supplied media. Test the packer separately. Move traces to optional coverage inputs. |
| TopBench discovery | Menu and loop traces, two RAM dumps from different boots, fixed segment range and displacement, guessed far calls and prologues, optional bad.txt. [Seeds](tools/topbench/seeds.py), [driver](qgen/topbench-gen.sh) | Recreate the imported baseline separately. Establish which file bytes and loader fixups explain the running image before claiming file-only support. |
| Code generation | Two generated C trees, token delta inference, fixed hot segment, skipped bytes, branch variants, register-width and IRET rewrites. [Wolf merge](tools/merge.py), [TopBench merge](tools/topbench/merge.py), [glue](tools/glue.py) | Trace every relocated operand to a loader fixup. Check unrecognized operations and ambiguous code at interpreter exits. |
| SD payload | Historical rot and wolfaot machine archives, matching generated headers, tables and member names, compiler flags, RV32 tools, helper order, state layout and fixed native link address. [Packer](modules/pack.py), [build recipe](modules/README.md) | Generate the link inputs from the file in the same invocation. Record target and ABI. Reproduce the unsigned payload in two clean directories and authenticate both signed packages. |
| Wolf optimizations | Archived generator and two memory images, timer handler segment and IP, function IDs, RUNS profile, manual placement, generated scalers and segment rewrites. [IRQ](modules/wolf_irq.py), [segments](modules/segments.py), [scaler](modules/scaler.h) | Run with all hints absent. Check each optional optimization separately against x86 and an untuned performance control. |
| Firmware adapter | Configured Mac and IDF builds, compile database, original archives, source substitutions, historical tiny386, VGA and sound patches, board-specific memory mapping and lab trust key. [Build](modules/build.py), [P4 link](modules/p4/link.py), [firmware recipe](qgen/fwbuild.sh) | Build one adapter through the normal build system. Change the installed application using only the signed SD file. |
| Reference runs | DOS and EMM386 disk images, BIOS and VGA ROM, workload data, keyboard routes, historical trace build flags, PFTEST assembler and boot disk, external RV simulator and fixed Wolf register layout. [Run](qgen/run.sh), [PFTEST](qgen/pfbuild.sh), [RV vectors](modules/rvcheck.py) | Record supplied media versions, build recipes and scripted inputs. Keep run-only inputs outside the producer. Resolve defined AF/OF differences per instruction. |

In A, record each file and tool actually opened during a clean rebuild, its producer, version and purpose. Repeat with historical scratch directories unavailable. An undeclared read fails reproducibility. The table covers the visible build paths. Dependencies inside missing artifacts remain unknown until that run.

## What users get

Proposed command line, with a configured RV32 compiler and ABI matching the host.

```sh
x86bart inspect sample.exe
x86bart translate hello.com --target esp32p4 -o hello.o
x86bart translate sample.exe --target esp32p4 -o sample.o
x86bart translate wolf3d.exe --profile profiles/wolf3d.toml --trace run/trace.txt --target esp32p4 -o wolf.o
x86bart pack sample.o --target esp32p4 --generation 1 -o bsample.bin
x86bart verify sample.exe --module bsample.bin --runner rv32 --until dos-exit
```

Inspect reports format, entry, stack source, fixups, and any reason to refuse the image. Translate writes a linkable object plus a matching header and JSON report beside it. Include the required runtime ABI, ISA, compiler flags, entry points, guarded ranges, and each fallback address and reason. Report discovered blocks separately from observed execution. No claim of full coverage from a trace.

Release verification takes the original executable and its signed package. Authenticate the package, map its RV32 payload at the declared address, bind the firmware helper ABI and execute its dispatch entries on the target runner. Replay the same external inputs against the original x86. Host-generated C remains a diagnostic. Report host and RV32 results separately. Fail on missing evidence, zero translated work, mismatches, timeout, malformed input, unsupported format, or tool failure. Reject a partial translation on `--no-fallback` if any reachable exit needs interpretation or has an unresolved target. Publish no partial output on failure.

| Input | First release |
|---|---|
| DOS COM | Explicit COM format or .com suffix. Load at PSP offset 0100h. The host supplies the PSP and initial registers. |
| DOS MZ | Validate header, declared file size, entry, relocation words, and segment arithmetic. Map the load module relative to its load segment. Accept conventional unpacked real-mode images. |
| Existing workloads | Retain Wolf3D's tested unpacking path, TopBench's captured image import, and PFTEST.COM. Require a matching original image for profiles. Under EMM386 no native code runs ([SUITE.md](SUITE.md), Decisions). |
| Outside scope | Unknown packers, overlays without a loader, PE, ELF, and x86-64. NE, LE and protected-mode translation are in scope since 2026-12-20 ([ADR 0012](../docs/adr/0012-one-translator-for-all-guest-code.md)) and not built yet. Reject detected incompatible containers. Interpret unsupported execution modes in the PC host. No stand-alone DOS replacement. |

The target is an object linked into a host. Guest relocation changes x86 segment values. The RISC-V linker resolves native symbols. Keep those operations separate. A second target needs its own ABI and execution checks.

## Which code earns its place

| Evidence | Decision |
|---|---|
| [QEMU lift](qgen/src/adapter.c), [block discovery](qgen/src/adapter.c), [chaining](qgen/src/emit.c) | Keep the decoder, work queue, and direct edges. Isolate QEMU types and its version in one host tool. Reject unknown conditions instead of emitting the constant false at line 129. |
| [Wolf seeds](tools/seeds.py#L5), [TopBench seeds](tools/topbench/seeds.py#L3) | Keep two input importers. Wolf uses relocation records. TopBench infers candidates from snapshots. Preserve that distinction. Drop dead branches and the duplicate seed writers. |
| [Wolf merge](tools/merge.py#L15), [TopBench merge](tools/topbench/merge.py#L6) | Both inspect emitted tokens. Wolf even retains the first literal for unexplained changes. Replace inference with fixup provenance before printing C. Keep the two-load comparison as a test. |
| [Width rewrites and patched jumps](tools/merge.py#L75), [IRET rewrite](tools/glue.py#L5) | Delete text rewriting after parity. Carry instruction address and operand width directly. Preserve upper register halves unless data flow proves them dead. |
| [Entry checks](runtime/aot_run.h#L436), [memory paths](runtime/aot_run.h#L102), [state import](runtime/aot_run.h#L344) | Keep guarded entry, restartable strings, and fault handling. Move tiny386 internals, VGA, mapping, and scheduling to its adapter. Replace file-static execution state with per-machine state. |
| [Build command extraction](qgen/build.sh#L5), [native relinking](qgen/native.sh#L7), [generation failures](qgen/gen.sh#L7) | Replace scraped Ninja commands and shell eval with explicit build targets. Propagate generation failures. Retire wrappers only after migrating callers. |

## Translation pipeline

BART now has four parts: CLE, QGen, LISA and FRINC ([ADR 0010](../docs/adr/0010-bart-is-three-parts-with-a-stored-ir.md)). CLE reads the Guest program file and writes the CLE file. QGen reads that file. The Translation IR is a stored text file, which replaces "private and in memory" below. The tools and their command lines are in [SUITE.md](SUITE.md#command-line). The rest of this section describes the pipeline before that split.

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

Keep the original observations independent of seed selection. Record interrupt vector and destination at guest interrupt delivery. Treat confirmed application handlers as procedure entries even without a call marker. Preserve legacy kind-zero observations with unknown origin. Zero alone cannot identify an interrupt.

Before compiling firmware, compare every observed application CS:IP with emitted instruction boundaries and check each observed transfer target against the generated dispatch table. A translated instruction inside a block may still lack an entry. Report missing code, missing entries and exclusions separately, with reasons and visit counts. Rank gaps by visits. Without a trace, mark observed coverage unavailable.

Keep the intermediate representation private and in memory. Start with the operations already handled by [aot_emit](qgen/src/adapter.c). Record widths, register slices, defined flag bits, memory access kind, instruction boundaries, and explicit exits. No optimizer framework or second x86 decoder.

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

## Decisions for resident code and shared libraries

The first unit of correctness is a guest basic block with explicit entry and restart points. The emitter can group blocks into C functions for speed. An interrupt or computed jump can enter a second block in that group. Verify that entry directly. Choose the SD transfer unit separately after recording ordered entry sequences and native sizes.

| Decide now | Experiment that would justify more machinery |
|---|---|
| Give each translation an immutable image identity and target ABI. Bind a guest instance to its current mapping, mode and relocated bytes. Track native residency separately. A short signature only selects a candidate. | Load two files with the same prefix at the same guest address in succession. Reload one at a second base. Reject stale entries and confirm the right instance executes. |
| Start with one host-linked slot and one guest execution thread. Cross-module calls, callbacks, interrupts and returns pass through guest state and dispatch. Retire mappings at a guest safe point after native execution returns. | After G, keep a TSR installed while a foreground program calls it and receives a nested interrupt. Compare stack, return PC, interrupt order and both programs' native entries. Measure slot replacement stalls before choosing multiple slots or PIC. |
| Guest writes through aliases, DMA writes and remapping can change instruction bytes. Until all writers are observable, guard each affected entry or interpret. End chaining before executing a modified successor. | Run an overlay at the same address twice with different code. Modify the next instruction through a segment alias. Require the replacement to execute once and stale native entries to remain unused. |
| Preserve 16 MiB guest RAM. Treat the native arena as a separate measured budget. | Replay ordered demand against candidate cache sizes, including 256 KiB and the whole-module control. Count SD reads, bytes, stall time and peak RAM. Then measure on P4. Call totals alone cannot predict residency. |
| Keep DOS and Windows responsible for loading guest software. Keep protected-mode semantics outside the initial real-mode adapter. The current far-call emitter computes a segment base by shifting the selector. [Emitter](qgen/src/emit.c) | After the TSR test, accelerate a resident DOS service called by two clients. Then test one Win16 NE DLL export called through an interpreted EXE, including a callback into the EXE, selector limits, data segment state, segment discard and reload. Require original x86 results before expanding NE support. |

Open questions include how much useful code file-only discovery reaches, whether guest loader events reliably identify instance retirement, whether guard costs fit the speed budget, and how much shared DOS or Win16 code runs in representative sessions. Measure interpreted PCs by owning image first when choosing an OS component. A protected-mode decoder, guest import resolver, native dynamic linker and demand pager each need evidence from a workload.

## Keep C as the first backend

[ADR 0009](../docs/adr/0009-x86-translation-through-c.md) records a working C route. The [benchmarks](README.adoc#_benchmarks) show different outcomes for Wolf3D turning and route execution. They do not isolate compiler quality. The existing text rewrites are a reason to change where semantics live. They give no evidence that GCC is the bottleneck.

| Choice | What it buys | What must be proved |
|---|---|---|
| C and GCC | Reuse the Mac path and P4 toolchain. GCC handles register allocation and object emission. | Check overflow, shift counts, aliasing, alignment, and high halves across host and RV32 optimization levels. |
| Direct RV32 assembly assembled into an object | Control spills, branches, and register use. | Own allocation, ABI calls, branch ranges, and relocations. Require a measured end-to-end gain. |
| QEMU TCG RISC-V backend | Reuse instruction selection. | Resolve the JIT buffer, CPU state, and helper address dependencies identified in ADR 0009. Defer until a linkable example exists. |

After clearance, inspect generated assembly and measure dispatch, guards, helpers, and translated bodies separately. Only prototype direct assembly if body cost explains the missed target. Use the same block inputs, guards, host ABI, and compiler settings. Proposed switch threshold is at least 10% lower median time on a full workload, no other workload slower by over 5%, no larger firmware, and zero semantic differences. Otherwise keep C. No backend race has run.

## Verification rules for every unit

Use the [Mac Gates](SUITE.md#mac-verification) from the repository root. Run `python3 -B x86bart/tests/verify.py focused` during development and `python3 -B x86bart/tests/verify.py full` before accepting a change. The targets are 30 seconds with built tools and 300 seconds including a fresh build with cached dependencies. Full adds translation and damage checks on private media. Both scopes execute selected fixtures. Require a separate witness for any changed behavior outside those fixtures.

Before changing memory exits, require the [linked RV32I and REP witnesses](SUITE.md#memory-exit-checks). For a changed guard run `bash x86bart/tests/formal.sh rep` as well. The linked fixture checks production block charges. Exact replay counts individual instructions. Preserve both contracts and compare the affected production paths against original x86 with the change off and on. Require the actual successor, restart state and ordered effects, including denied accesses. Replay PFTEST for fault changes.

Keep historical replay separate. The `historical` scope compares the supplied seed and memory pairs. Baseline A also needs evidence of how the original pairs were captured. Job IDs and matching output alone cannot establish their origin.

Keep the named positive programs, rejected inputs and explicit execution witnesses. Review any change to [accepted.txt](tests/accepted.txt) against source media and loader behavior before editing the list. A newly accepted program needs review too. Preserve private media outside the build tree. Do not equate identical CLE bytes with identical loader paths, discovery roots or executed sites.

Before removing a check, run the failure it detects through the proposed alternative and retain its counterexample. Compare the same work in clean and incremental runs. Report skipped claims, the first divergent state, binary size, translation throughput, pipeline time and retired instructions separately. The one-block proof and the tier 0 round trip leave optimization equivalence open.

Keep the reference and candidate builds separate. Remove duplicate script paths before adding the public CLI.

| Evidence | Acceptance |
|---|---|
| Permanent Mac Gates | Both scopes pass within their stated budgets without dropping inputs or checks. Keep a minimal regression for each distinct failure. For a fix, show it fails on the original and passes on the fix. Derive the expected result independently of shared code. |
| Each changed path | Name the wrong outcome and demonstrate the path was exercised. For discovery, compare expected roots and sites. For execution, record input, load base, guest CS:IP, translated retirement, exit state and fallbacks by reason. An emitted site or interpreter-only result earns no native execution credit. Block unexplained coverage losses. |
| Each optimization | Meet [pass acceptance](SUITE.md#pass-acceptance-for-every-tier-after-tier-0) on the affected paths. Keep workload traces and paired measurements with the change. Add a permanent case only for a distinct failure mode. |

For workload and performance claims, use these controls.

1. Record trunk first. Use the same media, toolchain, load addresses, input events, build flags, and device configuration for the candidate. Keep the original A baseline throughout. Compare with the predecessor too. A missing baseline blocks the claim.
2. Run TopBench through its menu and benchmark loop, Wolf3D level one turning and route in plain DOS, the same under EMM386, and PFTEST. Record native entries, fallbacks by reason, and instructions executed in each engine. Require translated work in each intended region, except under EMM386, where no native code runs and the native instruction count must be 0 ([SUITE.md](SUITE.md), Decisions). Compare guest results and device actions, never stored binary hashes. Retain Gate proof sheets.
3. Use five paired runs in alternating order. For TopBench, take the median of seven realtime score samples per run using the [recorded procedure](modules/p4/RESULTS.md#topbench-and-replacement). Fail a median score decrease over 5% against either baseline. For elapsed-time comparisons, fail a median increase over 5%. Measure host generation on identical inputs and Wolf3D time per guest page flip on D2, GPIO15, at 50 MHz per [wiring](../docs/logicanalyzer.md). Repeat noisy comparisons. Record linker sizes and peak RAM. Fail if the configured budget is exceeded. Missing hardware means unverified. Device runs require separate clearance.
4. Report the first divergent input, load base, CS:IP, bytes, decoded operation, state delta, and replay command. Keep new failures separate from known [tiny386 discrepancies](../docs/requirements.adoc#L187). Block the affected native path until resolved.

During host replay, group fallback episodes by initial guest CS:IP and reason. Count misses and instructions interpreted until native execution resumes. Rank by interpreted work and flag addresses absent from training. Compare the same route across cold starts. Aggregate native counts alone cannot explain a slow run.

## P. Select the compatibility corpus

- [x] Pin [corpus revision 1](tests/corpus.md) independently of translator output. Nine development executables have verified input identities, provenance, guest setup and proposed behaviour checks. The independent custodian sealed the blind COM and multi-segment MZ. The manifest lists coverage gaps and unknown compiler details.

| Group | Proposed inputs | Observable pass condition |
|---|---|---|
| Existing controls | TopBench, Wolf3D plain and EMM386, PFTEST | Complete the benchmark, perform the scripted turn, reproduce fault records. Under EMM386 the turn runs with 0 native instructions. Keep score and timing separate from correctness. |
| Small COM | Handwritten assembly with indirect branches, a small-model tool built for COM, and a DOS filter using redirected input | Compare exit status and exact output on two inputs. Exercise the indirect target on the second input. |
| Segmented MZ | A C utility with far data, a Pascal program with far procedures, and an assembly file copier crossing a 64 KiB boundary | Compare output records and file bytes. Confirm the selected far procedure and cross-segment copy run natively at two load bases. |
| Mixed execution | A changed instruction, an unpacking stub, and an overlay pair | Match guest output and memory. Record the first guarded exit, interpreted work and any native reentry. Report unsupported formats separately. |
| Blind release | At least one real COM utility and one independently sourced multi-segment MZ from outside the development programs and their variants | Run G on both. Reserve another unseen executable for a future release after a failure is diagnosed. |

- [x] Unit check. The [host check](tests/check-corpus.py) verified the development inputs and ran the Alley Cat jump-frame control. Its MZ extent checks rejected invalid headers and a relocation table extending beyond the header. The pinned SORT.EXE also declares 13 bytes beyond EOF.
- [x] Live check. [Host replays](tests/reference-runs.md) passed for all nine development executables. Wolf3D turns, stops and exits the replay with status 0 under plain DOS and EMM386. Both traces include the ignored SB16 mixer write. The blind pair stays sealed until G.
- [ ] Performance check. Five host interpreter runs of TopBench scored 223 on all 35 samples. Median host time was 1.600 s for the 70 s guest script. Guest instruction counts, remaining workload timings and paired translated comparisons are open. Use identical configurations for each pair.

## A. Recover the baseline

- [ ] Start from trunk. Limit edits to row A. Restore reproducible optional builds for the existing workloads.
- [x] Propagate emulator and timeout failures through cleanup in [run.sh](qgen/run.sh) and each calling gate. Host probes through pf.sh, real.sh and emm.sh returned 0 for success, 1 for emulator failure and 142 for SIGALRM. The pfbuild.sh probe with stubbed build steps preserved all three statuses and reached the downstream build step only on success.
- [x] Preserve generator failures through both legacy producers and the PF build. Host probes returned 0, 37 and 142 for success, generator failure and timeout. A failed object compilation skipped the link and returned 41 in the compiler probe.
- [ ] Starting with the original TopBench and Wolf3D media, regenerate the legacy inputs in an empty build directory. List each capture that requires executing DOS. Record separately whether regenerating the input, translating it, and packing it succeeded. Packaging the archived objects covers only the last step.
  - [x] [TopBench capture and generation](BASELINE-SOURCES.md#topbench-capture-on-the-current-mac-build). Two clean Mac runs recovered the 13-paragraph shift, returned to the menu after seven scores and matched archived starts, dispatch entries and block labels at both loads. Two explicit exclusions remain necessary for the legacy merge. Shared scalar helpers pack at 3,036,752 bytes. Mac replay covered menu and loop windows. Historical placement and P4 execution remain open.
  - [x] [Wolf3D capture and generation](BASELINE-SOURCES.md#wolf3d-capture-on-the-current-mac-build). Two clean plain DOS captures matched archived starts, dispatch entries, block labels and hot function selection. The second load is synthetic. Trace counts differed from history. Shared scalar helpers pack at 1,420,268 bytes. Mac replay covered plain DOS and EMM386 windows. P4 execution remains open.
- [x] Recover trace flags and the firmware changes required by [fwbuild.sh](qgen/fwbuild.sh#L2). The three optional [source profiles](BASELINE-SOURCES.md) reproduce their archived source trees from the pinned archive and exact patches. Fresh module builds and execution have separate checks.
- [ ] Unit check. Build twice from clean inputs. Assert generation failures stop the build and no stale module gets linked.
- [ ] Live check. Run the workload matrix with translation off and on. Record which paths actually execute. Run the ordinary native Gates with translation disabled.
- [ ] Performance check. Establish paired measurements using the recovered legacy build. Keep each unavailable comparison open and identify its missing input.

## B. Establish an oracle

[Mac execution evidence](SUITE.md#exact-mac-replay) qualifies the generated C path for the recorded windows. A blocked code write at 0f89:0265 exposed an extra reference step. Exact builds now count at each instruction and refund a vetoed store. The ordinary module retains block charging. No claim of full workload or P4 equivalence.

- [ ] After A, edit row B only. Qualify the [existing AOT_VERIFY_EXACT mode](runtime/aot_verify.h) against the checks below. Extend it only for demonstrated gaps. The [stub CPU checks](tests/check-runtime.py) and sampled diagnostics cannot establish end-to-end replay.
- [x] Unit check. Clone the same initial CPU and memory. Run original x86 in tiny386 and generated code to the same instruction boundary. Compare full registers, segments, IP, defined flags, changed bytes, ordered I/O, faults, and REP progress. Mask only architecturally undefined bits for that operation. Never mask arbitrary RAM. Replay external reads and capture writes without repeating real device effects.
- [x] Demonstrate failure on an incorrect carry, a high-half clobber, one changed RAM bit, a duplicate OUT, and an off-by-one REP restart. Check hand-derived x86 vectors independently of tiny386 for disputed cases. Unresolved differences block acceptance.
- [x] Live check. Run the matrix without sampling on bounded replay windows. In both runs capture PFTEST guest memory immediately before its final INT 61h. Resolve `results`, `nlog` and `log` from the fixture's assembler listing and actual load base. Compare all 17 words, the record count and every ordered fault record. Require a translated faulting instruction. Changing word 17 alone or swapping two distinct fault records must fail the check. [PFTEST](tests/pf/pftest.asm#L408)
- [ ] Performance check. Apply the P4 limits with verification disabled. Record strict replay elapsed time separately.

## C. Share the translation inputs

- [ ] After B, edit row C only. Add COM and MZ readers that produce the same Image as the snapshot importer. Seed discovery at the executable entry without a trace. Replace duplicated seed and merge machinery with one path. Keep workload data and import rules separate. Remove dead branches, hard-coded paths, and shell failure masking.
- [ ] Unit check. Cover three-field and four-field traces, CS aliases, malformed records, COM origin, MZ bounds, and an ambiguous relocation. Reject unexplained differences or explicitly fall back.
- [ ] Offline regression. The [Wolf3D trace](modules/README.md#wolf3d-experiments) recorded 49,667 visits to `2ad9:0095`. [seeds.py](tools/seeds.py#L26) dropped the kind-zero handler. Require the report to expose that gap against the original output. Supply the confirmed interrupt destination and require a dispatch entry at both load bases without a Wolf-specific generator rule. Keep an unrelated kind-zero observation as a negative control.
- [ ] Live check. Regenerate both workloads and PFTEST in clean directories. Compare B's replay and coverage reports. Explain each lost entry before removing old scripts.
- [ ] Performance check. Apply host generation and P4 limits.

## D. Translate once

- [ ] Classify each observed interrupt destination by the guest mode at delivery. Require dispatch and native entry for observed application handlers in supported modes, subject to a recorded profile exemption. Verify Wolf3D entry through IRET under plain DOS. Under EMM386 no native code runs. For PFTEST's 32-bit protected-mode handler, require interpreted delivery exactly once and the same return state as x86. Report interpreted handlers by reason.
- [ ] Test hoisting bounds checks across accesses through invariant data and stack segments. Prove the full offset and access width are safe, preserve the original path for a rejected guard and compare both against the same x86 block. Retire the experimental generated-C rewrites once the intermediate representation covers them.
- [ ] After C, edit row D only. Introduce the private block representation at the TCG boundary. Emit C once. Replace token differencing, register regexes, jump substitution, and IRET patching as each equivalent operation passes. Retain the old generation path for comparison until parity.
- [ ] Unit check. Translate a fixture with equal fixed and relocated literals. Run it at three legal load bases, including one unseen during generation. Test wrapping arithmetic, unknown helpers, segment aliases, upper halves, and changed branch bytes.
- [ ] Live check. Run B against host C and the same vectors compiled for RV32 on a target runner. Compare state after each exit. Recheck the workload matrix and exercise both Wolf branch variants and an unknown byte.
- [ ] Performance check. Apply host and P4 limits. Review the backend evidence before committing to another emitter.

## E. Separate machine and module

The [SD trial](modules/p4/RESULTS.md) demonstrated the fixed slot and application replacement with existing translations. Keep its measured costs as a baseline. The checks below also cover production risks left open by the trial.

- [ ] With existing objects, validate a bounded executable PSRAM window while keeping 16 MiB guest RAM. Measure SD load, signature verification, cache synchronization, first dispatch, steady state, replacement and reclamation separately.
- [ ] With one firmware image, activate two SD translations against unchanged DOS media, update one, remove it and confirm zero native calls for that application. Reject stale guest bytes, truncated payloads, corrupt signatures and incompatible ABIs. Interrupt an update before replacement and prove the prior complete file remains available.
- [ ] Keep guest segment fixups separate from native placement. Require byte guards after interpreted and DMA writes, map changes and overlays. Verify the return from a run-time-generated scaler against the interpreter, including ordered VGA writes.
- [ ] After D, move PC policy into the tiny386 adapter. Link the same module to a minimal test host with memory and exit callbacks.
- [ ] Unit check. Interleave two machines at different load bases. Check independent state, incompatible ABI rejection, mapping changes, DMA, code stores, budget exhaustion, and a fault midway through REP.
- [ ] Live check. Run a small arithmetic COM through both hosts to the same guest exit. Run the matrix through tiny386 and the full native Gate workflow. Check DOS and Windows still boot with translation enabled and unrelated programs stay interpreted.
- [ ] Performance check. Apply P4 limits. Compare adapter overhead and memory against A before accepting the interface.

## F. Publish the command

- [ ] Add host-side packing and signing. Pin ABI, ISA, import order, execution address and bounds. Keep keys outside the firmware tree and SD. Document the install, refresh, replacement and removal workflow.
- [ ] After E, edit row F only. Expose inspect, translate, and verify. Compile and combine generated units into one relocatable object. Check its RISC-V machine type, ABI, and unresolved symbols against the adapter contract. Replace remaining build wrappers. Document dependencies, supported modes, and fallback diagnostics. Resolve the generator and runtime provenance questions in ADR 0009 before redistribution.
- [ ] Unit check. Reject a truncated MZ, incompatible container, unavailable compiler, stale profile, and unresolved strict exit. Require a diagnostic and nonzero status.
- [ ] Live check. Use development COM and MZ cases from P to exercise the CLI and installation workflow. Repeat the workload matrix. Freeze the translator, runtime ABI, firmware and command line before releasing the blind media.
- [ ] Performance check. Apply host and P4 limits. Record cold CLI time, object size, and peak memory. Mark reviews the actual CLI transcript and remaining fallbacks before release.

## G. Install an unseen executable

- [ ] After P and F, supply each withheld original to the frozen CLI in a clean directory. Use the same command for both formats with only paths changed. Permit declared toolchain inputs and the signing key. Any per-file hint, captured image, profile, source edit or firmware rebuild fails this trial.
- [ ] Unit check. Translate twice at different host paths. Compare unsigned payloads directly. Inspect the emitted entries and fixups. Verify each signature and reject a truncated package.
- [ ] Live check. Replay the authenticated RV32 payload against original x86 at two legal guest load bases. Compare B's state at matched instruction boundaries, exit status, files and console output. Install that same signed package on SD and confirm the activated package identity matches the replay record. Run the original guest command on the frozen P4 firmware. Require matching guest output and native execution of the result-producing operation. Remove the module, refresh, then repeat with identical output and zero native entries.
- [ ] Performance check. Publish cold translation and load time, payload size, peak memory, native and interpreted guest instructions, and paired workload times. Require the configured 16 MiB guest RAM throughout. Use F's paired controls for regression. A blind workload earns a speedup claim only from its own paired measurement.
- [ ] Record each first attempt, including failures. Once a failure informs a fix, move that program into the development corpus and select a fresh blind case. Publish results per format and workload. Keep unsupported modes and remaining coverage gaps visible.

## H. Translate the installed workloads

The target includes MS-DOS 6.22, Windows for Workgroups 3.11, Alley Cat, Wolf3D and The Secret of Monkey Island. Track the first-release COM/MZ contract separately from the additional loaders and CPU modes those systems need. Use the same translator for all five. Keep guest media intact and modules outside firmware.

The DOS and Windows completion criterion is 100% of the installed executable code, including EXE, DLL and SYS files. For each file, track its loadable code, fixups, entry discovery, native output, verified instructions and unresolved regions. For each exercise, compare the ordered instruction stream with independent x86 execution, attribute every instruction to its loaded owner, and count native and interpreted instructions. An unexercised entry remains unverified even when another route reaches 100%. [Measurements and artifacts](modules/p4/OS-COVERAGE.md)

Establish the original's owner and segment independently of the translator's recognition bytes. In WinPopup, both the emitter and an early reference collector missed the same live segment. Their totals agreed while excluding original instructions. Keep unmatched executable selectors in the ledger until Windows loader records or a separately verified mapping identifies them.

Replay the actual guest clock and device inputs when comparing boots. At midnight the original DOS bootstrap repeated one LOOP 16,384 times. At noon it visited more distinct instructions and read CMOS through port 71h. Check each run against the original at the same clock, disk and handoff, recording distinct instruction starts and dynamic counts separately.

- [x] Inventory the five local FAT images. Run `python3 -B x86bart/tests/workload-inventory.py` from the repository root. The current images contain 1,310 file entries including shared files. The manifest identifies input bytes, boot sectors, DOS system files, device headers, packed images and Windows containers. Keep unresolved files and compressed members visible.
- [x] Probe static discovery from each program's file entry at two legal load bases. Record [block counts and the Monkey Island relocation discrepancy](tests/translation-runs.md).
- [x] Build signed experimental modules directly from CAT.EXE, MONKEY.EXE, COMMAND.COM and WIN.COM with one [MOV producer](tools/translate-mov.py). Its 751 discovered instruction sites passed 1,502 x86/RV32 state comparisons at two load addresses. Keep native coverage and outcomes per workload in the [P4 run report](modules/p4/REGENERATED.md).
- [x] Verify DOS-to-application handoff on one P4 firmware with six SD modules installed. With EMM386 active, the command processor ran the batch, Alley Cat moved right, Monkey Island accepted Open at the dock and WIN.COM reached Program Manager. UART attributed native calls to each executable, including the real-mode Windows launcher.
- [x] Run translated resident MS-DOS 6.22 code above 1 MiB and translated Win16 USER.EXE code in paged ring 3 on one P4 firmware. Verify two DOS file services and a Calculator interaction against x86. Record the [device results, screenshots and instruction coverage](modules/p4/DOS-WIN16.md).
- [x] Install and remove signed translations of FIND.EXE, IFSHLP.SYS, WINVER.EXE and an MMSYSTEM.DLL export on one P4 firmware. Match the DOS search results, driver reply records, Windows version dialog and WAV duration with the interpreter controls. Attribute native retirements to each module. [Device screenshots](../firmware/build/proof/bart-installed-dos-win16.png), [counts](../firmware/build/bart-os-coverage-PGi7Nb/p4-repaired.log).
- [x] Update one of two independently installed modules during one DOS=HIGH session. CHOICE retired 12 instructions before the update, 345 afterward and zero after removal. FIND remained installed and retired 8,714 instructions on both searches. [Device log](../firmware/build/bart-os-coverage-PGi7Nb/sd-cycle/device.log).
- [x] Discover NE internal far-transfer targets directly from the file and verify a previously unrooted segment. WINPOPUP.EXE segment 2 retired all 214 original instructions on its observed path in signed RV32. The baseline scan reached 394 additional code segments. [Execution ledger](../firmware/build/bart-os-coverage-PGi7Nb/ne-inventory/verified.log).
- [x] Verify two multi-segment Windows owners on one P4 firmware. Calculator returned 391 with USER.EXE and GDI.EXE across 20 and eight segments and in the empty-catalog control. The Clock module advanced with 19,672 native retirements and zero fallbacks. [Paired screens and counters](modules/p4/OS-COVERAGE.md).
- [x] Run two independently installed segments from one unchanged WfW executable on P4. Notepad displayed the typed document in both runs. Its two signed segments retired 7,349 and 2,155 instructions on the device. The host accounted separately for 10,918 original EXE instructions in its typing scenario. [Hardware screenshots](../firmware/build/proof/bart-dosboot-notepad.png), [host differential](../firmware/build/bart-frame3-release/RESULTS.md).
- [ ] Generalize resident-image identity and module selection beyond verified resident DOS and Windows modules. COMMAND.COM retains resident and transient portions at different addresses. Verify handoff when multiple resident images have overlapping or identical code bytes.
- [x] Run signed VMM and IFSMGR protected-mode conditional branches independently on the same P4 firmware. Windows reached the enhanced-mode version dialog with either SD module and with the catalog empty. [Screenshots and counters](../firmware/build/proof/bart-dos-windows-branches.png).
- [ ] Represent NE fixups by segment and type. At the WfW Program Manager checkpoint two USER.EXE segment-selector operands contained NE relocation-chain links on disk and runtime selectors in memory. Confirm selector generation, privilege, paging and fetch rights before dispatch.
- [ ] Verify file-derived COM and MZ modules at two load addresses against original x86. Exercise Alley Cat movement and sound, Wolf3D without EMM386 natively and with EMM386 interpreted, and the Monkey Island interpreter executing game scripts. Include a playable Monkey Island scene beyond the opening quiz.
- [ ] Translate the DOS boot and resident paths, command processor, loaded drivers and utilities. Attribute native execution of a DOS service to its owner across two client processes. Verify actual service output, interrupts and resident lifetime.
- [ ] Translate the Windows loader, NE code segments, DLLs and enhanced-mode drivers. The installed WIN386.EXE contains 31 LE members in a W3 container. Verify selector-based fetch, privilege transitions, paging, callbacks and discard/reload against x86. Exercise an application through USER, GDI, the kernel and a loaded driver.
- [ ] Report each component's discovery, generation, packaging, native execution and guarded exits separately. Require matching guest behaviour and native execution in each claimed component. Report unvisited paths, unknown inputs and interpreter work. A successful boot, a generated function count or a translated launcher alone establishes no whole-system coverage.
