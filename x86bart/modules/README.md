# SD module experiment

The original TopBench and Wolf3D packages use captured guest images. The DOS full-block producer below starts from a COM or MZ file. See [the P4 measurements](p4/RESULTS.md), [the original investigation](../SD-MODULES.md) and [the translator plan](../PLAN.md).

## What runs

For DOS full-block translations larger than the fixed 3 MiB slot or its 1,024 verification ranges, publish a directory of signed banks. The generator reads the original executable with the `frinc` program named in `FRINC`, built as in [the main README](../README.adoc). The output directory must be new.

```sh
python3 x86bart/tools/translate-mov.py PROGRAM.EXE banks --dos-banks \
  --qgen "$QGEN" --bios "$BIOS" --flags "$FLAGS" --key-dir "$KEYS" --work work
python3 x86bart/tests/check-dos-banks.py PROGRAM.EXE work banks "$KEYS/public.h"
```

Install the files from the directory in the SD catalog, then refresh it. For an update, replace the previous release before refreshing. Each signature covers its bank and a release ID derived from the input and every native payload. Cold activation requires a unique bank owning the observed guest CS:IP and matching guest code. The loader pins that bank while the program runs. A cross-bank exit returns to guest dispatch, where the interpreter handles nonresident code. Removing all banks restores interpreted execution. The Mac verification loader reads the existing owner key from `BART_LE_PUBLIC_KEY`. DOS bank execution has host verification only.

Keep the DOS image and executable intact. A guest reboot or the console command `bart` schedules a rescan on the guest task. The first six candidate headers from `/sdcard/b*.bin` supply untrusted discovery hints. A 16-byte match at the current guest segment triggers a full load and signature verification. The adapter then checks the relocated guest signature function, followed by each translated range on first entry. The interpreter handles other code.

One module occupies the slot at a time. No SD reads occur on ordinary translated dispatch. Discovery, signature verification and activation are synchronous and can stall the guest. The experiment retains a module until its signature disappears during inactivity, refresh or reset. DOS can leave old code in memory after exit. Refresh before switching programs when immediate retirement matters. A failed authentication disables the candidate until refresh. A stale guest signature gets three attempts per scan. A forged hint can cause work or occupy one of the six slots.

## Reproduce from archived objects

Use the ESP-IDF environment for the P4 build and the matching Ninja version. Paths below are absolute. `P4` and `NATIVE` point to the existing configured builds under `firmware/build/assets`. `M` points to this directory. `LAB` is an empty scratch directory. The scripts patch copies and create outputs outside the production builds.

The historical inputs are in the local scratch tree identified in [SD-MODULES.md](../SD-MODULES.md). Use its `night` directory as `N`. Preserve the two archives and corresponding generated sources together. The original source includes guest material and stays local.

```sh
T="$N/fw/build/rot/esp-idf/machine/libmachine.a"
W="$N/wfw-wolfaot/build/wolfaot/esp-idf/machine/libmachine.a"
F="$P4/toolchain/cflags"
python3 "$M/pack.py" "$T" "$N/src/rot" "$LAB/top" --flags "$F"
python3 "$M/pack.py" "$T" "$N/src/rot" "$LAB/top2" --flags "$F" --generation 2 --reverse
python3 "$M/pack.py" "$W" "$N/src/wolfaot" "$LAB/wolf" --flags "$F"
python3 "$M/build.py" "$P4" "$LAB/rv"
python3 "$M/p4/sign.py" "$LAB/key"
python3 "$M/p4/sign.py" "$LAB/key" "$LAB/top/module.bin" "$LAB/btop.bin"
python3 "$M/p4/sign.py" "$LAB/key" "$LAB/wolf/module.bin" "$LAB/bwolf.bin"
(cd "$P4" && python3 "$M/p4/link.py" "$LAB/key" "$LAB/rv/libmachine.a")
```

Keep `lab.pem` private. Only the public key belongs in firmware. Sign the new generation with the same key. Install complete signed files at the SD root, refresh, then run the ordinary DOS command. Replace `btop.bin` with the newly signed TopBench generation and refresh. Delete it and refresh to restore interpretation. The console commands `bartoff` and `barton` switch the optimization experiment while keeping the module installed. To measure interpreter-only execution remove or rename the module and refresh.

## Layout and trust

The 80-byte outer header contains magic, envelope ABI, kind, payload length, link address and a 64-byte P-256 signature over the first 16 bytes and payload using SHA-256. A native signer has firmware privileges. The DOS executable hash or a matching guest instruction sequence cannot confer trust. The trusted producer owns the generated code and internal indices. The adapter bounds the main arrays but does not validate arbitrary native semantics, every relocation entry or every branch target. Generation numbers identify experiments and provide no rollback protection.

| Payload offset | Contents |
|---|---|
| 0–35 | Nine little-endian 32-bit words. Magic, ABI 1, generation, guest low and high bounds, function count, hash slots and shift, signature function |
| 36–63 | Six linked pointers to hash, functions, ranges, segments, guest fixups and image bytes, then payload length |
| 64–127 | Sixteen 32-bit helper slots, fifteen defined in [services.h](services.h). Firmware fills these in staging memory after authentication |
| 128–255 | Candidate image offset, segment count, 16 sample bytes and up to 51 segment candidates |
| 256 onward | RV32 code, helper trampolines, compiler arithmetic routines, tables and guest byte guards |

Target is the P4 GCC `ilp32f` ABI used by the source builds. The host resolves native addresses at link time. A guest segment delta adjusts x86 image checks and translated constants. It never relocates RISC-V code. There is no on-device ELF parser. Changing the fixed slot, helper order, state layout, target ISA or helper semantics requires a compatibility review and an ABI bump for incompatible changes. The two archived generators share a state prefix. The older TopBench object lacks the newer Wolf store guards. Treat its real-mode workload as the tested scope.

| Raw payload | Bytes | 64 KiB pages | Reserved bytes |
|---|---:|---:|---:|
| TopBench | 2,997,968 | 46 | 3,014,656 |
| TopBench with reverse object order | 3,013,084 | 46 | 3,014,656 |
| Wolf3D | 2,516,516 | 39 | 2,555,904 |
| Wolf3D with profile ordering | 2,529,628 | 39 | 2,555,904 |
| Wolf3D with profile ordering and timer interrupt handler | 2,565,576 | 40 | 2,621,440 |
| Wolf3D with guarded data and stack segments | 2,624,480 | 41 | 2,686,976 |

These are packed file lengths and calculated page rounding. The fixed slot limit is 3 MiB. The P4 adapter fast object adds 8,293 bytes of BSS over the local base fast object. That figure excludes loader and allocator overhead.

## Host checks

The Mac adapter uses trusted local dynamic libraries and an unsigned 80-byte placeholder. It exercises detection and dispatch. It does not execute RV32, authenticate an SD file or reproduce P4 timing.

```sh
python3 "$M/build.py" "$P4" "$LAB/mac" --mac "$NATIVE" --verify
python3 "$M/host.py" "$N/src/rot" "$LAB/top/module.bin" "$LAB/run/modules/btop.bin"
python3 "$M/host.py" "$N/src/wolfaot" "$LAB/wolf/module.bin" "$LAB/run/modules/bwolf.bin"
cc -std=gnu17 -O1 -Wno-everything -DUSE_FAST -DBPP=16 -DNATIVE_PROGRAMS \
  -DAOT_KEEP_CHECK -I"$LAB/mac/tiny" -I"$LAB/mac/runtime" -I"$M" \
  -Wl,-export_dynamic "$M/check.c" "$LAB/mac/runtime/aot_rt.c" -o "$LAB/check"
"$LAB/check" "$LAB/run/modules/bwolf.bin"
```

Run the Mac binary in `$LAB/run`. Use a scratch copy of each boot disk. The historical emulator expects `bios.bin` and `vgabios.bin` in `$BIOS`. The two invocations use Bash quoting.

```bash
cd "$LAB/run"
cp "$N/../aot/run/perf.img" t.img
cp "$N/wolf-fd.img" w.img
cp "$BASELINE_IMG" d.img
"$LAB/mac/esp386dx" --bios "$BIOS/bios.bin" --vga-bios "$BIOS/vgabios.bin" \
  --floppy t.img --after 'A quick explanation' --key-events 1,-1 \
  --after 'A:\>' --type $'topbench -l\r' --run-for 65 --screenshot top.ppm
"$LAB/mac/esp386dx" --bios "$BIOS/bios.bin" --vga-bios "$BIOS/vgabios.bin" \
  --disk d.img --keyboard de --after-line 'C:\>' --change-floppy w.img \
  --after-line 'C:\>' --type $'a:\r' --after-line 'A:\>' \
  --type $'wolf3d tedlevel 0 normal nowait\r' --at-ms 150000 --capture still.ppm \
  --at-ms 150100 --key-events 77 --at-ms 156000 --capture turn.ppm \
  --run-for 161 --screenshot final.ppm
```

For the static comparison, build once per application and once without `--linked`. Use the same invocations without `--verify`, each in its own directory with just the corresponding candidate. Both variants read the same discovery hint. The linked binary takes its constants and tables from the compiler and linker, and needs no dynamic library.

```sh
python3 "$M/build.py" "$P4" "$LAB/linked-top" --mac "$NATIVE" \
  --linked "$N/src/rot" "$LAB/run/modules/btop.objects"
python3 "$M/build.py" "$P4" "$LAB/linked-wolf" --mac "$NATIVE" \
  --linked "$N/src/wolfaot" "$LAB/run/modules/bwolf.objects"
python3 "$M/build.py" "$P4" "$LAB/dynamic" --mac "$NATIVE"
cc -std=gnu17 -O1 -Wno-everything -DUSE_FAST -DBPP=16 -DNATIVE_PROGRAMS \
  -DBART_LINKED -DAOT_KEEP_CHECK -I"$LAB/linked-wolf/tiny" \
  -I"$LAB/linked-wolf/runtime" -I"$M" -Wl,-export_dynamic "$M/check.c" \
  "$LAB/linked-wolf/runtime/aot_rt.c" "$LAB/run/modules/bwolf.objects"/aot_{cold*,hot*,tab}.o \
  -o "$LAB/check-linked"
"$LAB/check-linked" linked
```

## Wolf3D experiments

The original trace contains 49,667 visits to the interrupt handler at `2ad9:0095`. Its trace kind was zero, so [seeds.py](../tools/seeds.py) skipped it. The original seed list contains just one procedure at offset 6 in that segment. [wolf_irq.py](wolf_irq.py) adds the handler and traced entries to both relocation passes. It uses the archived QEMU generator, two captured images and trace in the sibling `wolfaot` tree. It keeps existing objects, remaps calls and builds only two new functions and the updated dispatch table. This is a workload-specific translation experiment. A general generator should record interrupt destinations as procedure entries.

Use the generation 1 EMM386 verifier log with its RUNS records as `PROFILE`. The original local log is `firmware/build/bart-mod/verify-safe-wolf.log`. Generation 2 changes layout alone. Generation 3 places the new interrupt function after the first fourteen functions in that same profile.

```sh
python3 "$M/pack.py" "$W" "$N/src/wolfaot" "$LAB/wolf2" --flags "$F" \
  --generation 2 --profile "$PROFILE"
python3 "$M/wolf_irq.py" "$N" "$LAB/irq" --flags "$F"
python3 "$M/pack.py" "$LAB/irq/wolf.a" "$LAB/irq/generated" "$LAB/wolf3" \
  --flags "$F" --generation 3 --profile "$PROFILE" --insert 14 558
python3 "$M/host.py" "$LAB/irq/generated" "$LAB/wolf3/module.bin" "$LAB/trial/modules/bwolf.bin"
python3 "$M/segments.py" "$LAB/irq" "$LAB/segments" --flags "$F" \
  --functions 260 241 242 238 244 245 25 259 258 263 247 520 264 364 558
python3 "$M/pack.py" "$LAB/segments/wolf.a" "$LAB/segments/generated" "$LAB/wolf4" \
  --flags "$F" --generation 4 --profile "$PROFILE" --insert 14 558
PYTHONDONTWRITEBYTECODE=1 PYTHONPATH="$N/../rvq" python3 "$M/rvcheck.py" \
  "$LAB/check" "$LAB/run/modules/bwolf.bin" "$LAB/wolf/module.elf" \
  "$LAB/wolf3/module.elf" "$LAB/wolf4/module.elf"
P="$N/../correct/past/wfw-wolfaot-fixed/patches/tiny386"
python3 "$M/build.py" "$P4" "$LAB/rv-trial" --historical "$P"
python3 "$M/build.py" "$P4" "$LAB/mac-trial" --historical "$P" --mac "$NATIVE"
```

The merger reports one unexplained temporary name difference in generator part 3. The two additions come from parts 5 and 7. The existing functions stay as compiled in the archived library. Rebuilding the entire translation from those inputs is unverified.

Generation 4 specializes hot functions when DS or SS remains invariant. The entry guard requires the entire 16-bit span plus the widest access to fit in RAM above the code image. Only immediately adjacent, bounded address expressions use direct accesses. On failure it runs the original function. The twelve most visited RV32 paths shrink from 80,688 to 28,860 bytes in aggregate, excluding fallback copies. This prototype matches the archived C syntax. A translator should prove the addressing constraints on its intermediate representation.

The optional historical build applies patches 0027 to 0029 to a scratch copy. They skip unchanged 256-colour cells, store plain planar bytes directly and synthesize OPL audio in blocks. The build regenerates the FM tables and routes both translated and live MOV stores through the planar helper. Patches 0030 to 0033 stay out. Direct RAM writes would need the code invalidation checks.

## Findings and limits

Local evidence is under `firmware/build/bart-mod`. All results in this section are host measurements.

* `firmware/build/bart-mod/layout/results.txt` records 76,764 text bytes and 800 call relocations for both PIC and ordinary Wolf hot unit 2. A partial link stripped of debug data occupied 31,132,440 bytes. A stripped shared ELF occupied 2,543,216 bytes with 557 relative and 13 jump-slot relocations. It required importing `__divdi3` because the available libgcc referenced `__clz_tab` through a non-PIC relocation. Both fixed ELF files have zero remaining relocations.
* `verify-safe-top.log` records 372,443 accepted comparisons over 415 functions. `verify-safe-wolf.log` records 492,838 over 352, including 541,821 map checks with zero refusals. The existing oracle reported zero failed comparisons. It samples after 3,000 calls per function and tolerates some flag-related memory differences. AF and SF differed for TopBench, AF and OF for Wolf. Strict architectural equality remains open.
* `build.py --mac "$NATIVE" --verify-exact` disables sampling in the DOS block checker and compares source instruction counts, GPRs, segment selectors and bases, IP, the flags word and all guest RAM at a block exit, exact on everything x86 defines. [aot_undef.h](../runtime/aot_undef.h) holds the flag bits each instruction leaves undefined. Both verification modes fail the outer run on a detected state mismatch. Differences in flag bits that x86 leaves undefined at that point are not reported. A copy of such a bit in a register or in other memory is. Ordered I/O and hidden descriptor fields need separate checks. In the [relocatable far-jump trial](../../firmware/build/bart-os-coverage-PGi7Nb/verify-fidelity/status-exact.log), the stale module returned outer status 3 and the corrected module returned 0.
* `repro-check.log` covers five lengths of a generated MOV sequence against tiny386, including ordered VGA writes, IP, registers and flags, a patched RETF, page-table bounds and fast and slow interpreter write notification. `negative.log` shows TopBench generation 2 at simulated score 1936. ABI 99, a stale signature with a matching hint, and no module ran interpreted at 327. These scores reflect virtual clocks.
* `stats/real.log` and `irq/coverage.log` show 3,157,407 and 40,006 interpreted dispatch misses respectively over 84 seconds of guest time. Generation 3 logs `irq/verify-real.log` and `irq/verify-emm.log` show 384,494 and 496,689 accepted comparisons, zero rejected, with AF and OF differences. The new IRQ function ran 107,983 and 216,065 times.
* `lane/log2` and `lane/emm.log` show identical verifier counts and flag differences for the generation 4 Mac library. Those runs reused the generation 3 discovery header, which reports generation 3. The regenerated P4 payload in `segments/order` matched `lane/order/module.bin` byte for byte.
* `check-linked.log` and `check-call.log` cover the first 15 x86 instructions of Wolf function 241 through its call to function 238. The test executes exactly 15 steps in tiny386, then checks the corresponding native exit and remaining budget. The linked binary and the Mac libraries for generations 1, 3 and 4 matched all eight full registers, six segment bases and selectors, IP, flags and 2 MiB of RAM in 32 trials over two code bases and two data placements. This block does not perform device I/O.
* `rvcheck2.log` repeats those 32 trials for each packed Wolf ELF from generations 1, 3 and 4 using the archived `firmware/build/bart-suite/inputs/165/rvq/sim.py` instruction simulator. The simulator executes disassembled RV32 code. Each trial matched the return code, first 124 bytes of x86-checked translation state including lazy flags, and all 2 MiB of guest RAM. Generations 1 and 3 took 258 RV instructions. Generation 4 took 143 with the segment guard satisfied and 268 otherwise. These counts omit runtime dispatch and do not predict clock cycles.
* `ab.log` records three alternating pairs for generation 1, including boot and capture. Median Mac wall times in seconds were 1.1956 linked and 1.1568 dynamic for TopBench, 8.4047 and 7.8246 for Wolf3D under EMM386. Each pair matched all captured pixels and TopBench text, including simulated score 1936. Wolf3D returned the same mixer error in both cases. Ranges overlap. These timings cannot establish a speed advantage or quantify P4 dispatch cost.
* `firmware/build/bart-mod/vga/result.txt` compares generation 3 with and without the historical patches. The still and turning captures matched in both modes. Raw stereo PCM matched for 3,572,119 frames in real mode and 7,100,119 with EMM386. Both builds exited 2 on the same mixer check. WAV header lengths were unset, so the comparison used the nonempty PCM after byte 44. Concurrent Mac trials took 4.26 and 2.82 seconds respectively in real mode, 8.35 and 4.59 with EMM386. These single runs motivated testing the patches together on the P4. They do not isolate any individual patch.
* `interp.log` and `repro-run-wolf.log` both report unsupported sound mixer write 0x0e and exit 2. Both produced the two requested captures before that failure. The still frames matched. At turn time 640 pixels differed in the HUD rectangle x=314–357, y=386–431. The optimized and original translated runs matched each other at both points.
* The earlier dispatch in [aot_run.h](../runtime/aot_run.h) interprets all code outside the image. Wolf builds column scalers there and patches their return dynamically. [scaler.h](scaler.h) recognizes two specific MOV encodings at the live instruction pointer and stops at any other opcode. It accounts this work as interpreted. Existing VGA callbacks perform each write. No game address or table is built into the firmware.
* The former 64-cycle timeout both missed short writes and forced comparisons after long read-only excursions. The experiment watches the physical code range through fast TLB write misses and slow physical stores, flushes writable translations at activation and retains DMA and mode checks. In a steady interval of `fused.log` the adapter accounted 1,658,918,347 guarded bytes over 3,115 flips. In `watch.log` it accounted 49,224,758 over 2,693 flips. These counts sum requested ranges, including early exits. They do not measure memory bus traffic or establish the cause of the two historical P4 frame-rate groups.

The lab uses single-machine static state, assumes trusted generated inputs and has incomplete overlay, alias and device-write coverage. Current tests give no guarantee of safe translation for arbitrary self-modifying programs. Retain the interpreter and require a broader write and flag oracle before product use.
