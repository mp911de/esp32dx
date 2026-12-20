# Milestone A source recovery

## TopBench capture on the current Mac build

From the repository root, use the [QGen prerequisites](SUITE.md#mac-verification), Ninja, ndisasm, a writable dependency cache and the pinned private perf.img, plain.img, bios.bin and vgabios.bin in software/.bart-corpus-v1. Keep this recovery outside the routine Gates.

```sh
set -e
work=$(mktemp -d)
export NATIVE="$work/native" QEMU="$work/qgen/_deps/qemu-src"
(cd firmware && cmake --preset native -B "$NATIVE")
cmake --build "$NATIVE" --target esp386dx-native
cmake -G Ninja -S x86bart/qgen -B "$work/qgen" -DCMAKE_BUILD_TYPE=Release
cmake --build "$work/qgen" --target qgen-program
for run in first second; do
    WORK="$work/$run" python3 -B x86bart/tests/recover-topbench.py
done
python3 -B x86bart/tests/recover-topbench.py --compare "$work/first" "$work/second"
```

The [capture](tests/recover-topbench.py) puts the historical trace hook into a private copy of the current interpreter. The old [link command](qgen/native.sh) adds a second VGA object alongside the current archive, causing 15 duplicate symbols. Only the CPU object needs replacing for this trace.

All four scenes boot DOS. Leave the menu idle for its trace. For the loop, exit to DOS and run `topbench -l`. Attach plain.img as a hard disk for the second loop, still booting the floppy. The DOS memory block owner and PSP identify image bases 21e90 and 21f60, 13 paragraphs apart. The separate realtime run checks seven score and timing screens and the return to the menu. Using that run as the menu trace added 11 starts.

Without exclusions, the segment word 33a5 becomes 33b2 at offsets 6466 and 647f. Decoding across these words changed the instruction counts at 21e9:6464 and 21e9:647f from 4 and 3 to 2 and 1. Both merges failed in part 4. The two explicit exclusions remove those block labels and one dispatch entry at 6464. They are legacy policy, not a general relocation rule.

The comparison checks the sets of proc and entry rows in seeds.txt, E keys in gen/aot_tab.inc and L labels in gen/aot_gen*.c across both runs and loads after removing the segment shift. Inspect merge diagnostics separately for unexplained constants and image differences. The empty hot.txt puts all procedures in cold files. A separate control with the archived 99 hot procedures preserved the site sets. Historical placement, packing, translated execution and speed remain separate claims.

On 2026-12-20 two concurrent recoveries took 43.07 and 43.30 seconds with native and QGen tools built. The 12,776 menu and 15,678 loop trace rows within the program range matched the archive. Both loads matched all 819 starts, 7,081 dispatch entries and 14,565 block labels. Both merges reported zero unexplained constants and zero other image differences. These are observations. Equal sets across runs alone cannot detect a consistent omission.

## Wolf3D capture on the current Mac build

Use the native and QGen build commands above through the qgen-program target. Wolf3D needs Pillow, ndisasm and the pinned private plain.img, wolf-fd.img, bios.bin and vgabios.bin. The [recovery script](tests/recover-wolf.py) checks all ten game files on the floppy against the installed copies in plain.img. No archived RAM, trace or firmware build is needed.

```sh
cmake --build "$work/qgen" --target frinc
for run in wolf1 wolf2; do
    WORK="$work/$run" python3 -B x86bart/tests/recover-wolf.py
done
python3 -B x86bart/tests/recover-wolf.py --compare "$work/wolf1" "$work/wolf2"
```

Only [the plain DOS turn](qgen/real.sh) boots the guest. The capture checks three different door positions and locates the WOLF3D PSP at 0f89. Its image starts at 0f99:0000. FRINC unpacks the floppy executable. The check compares the reported fixup words plus the load segment against guest RAM. [Seed generation](tools/seeds.py) synthesizes the second image at 0fa6:0000 using those same fixups. Checking both loads cannot detect a fixup omitted from the list. A changed relocation bit and a frozen view each failed their check.

On 2026-12-20 two concurrent clean captures through C generation and glue took 32.32 and 31.99 seconds with tools built. Both checked 2,297 fixups. The merge reported 2,114 in range, zero other image differences and zero unexplained constants. Both loads matched the archived 452 starts, 3,269 dispatch entries and 8,081 block labels. The 52 hot functions matched the archived night/src/wolfaot selection. The comparison command checks starts, entries and labels. The archive and hot function comparisons were separate measurements.

The two new traces agreed on 16,578 addresses after seed filtering. Against the archived t1 trace, 85 shared addresses had different visit counts and one extra address, 0f99:12b8, appeared once. It has kind zero inside the unchanged block at 0f99:12b3. The trace hook counts attempts before execution. These observations establish neither native retirement nor EMM386 behavior. Packing, the three self-modifying exclusions and the two generated branch rewrites still need execution evidence.

## Archived source profiles

Run from the repository root with the prewarmed dependency cache. Each profile gets a fresh source directory. CMake reads the tiny386 pin and verifies the archive, then applies each patch with the repository's exact patch function.

```sh
root=$PWD
work=$(mktemp -d)
for profile in topbench-trace wolf-trace firmware; do
    mkdir "$work/$profile"
    (cd "$work/$profile" &&
        cmake -DPROFILE="$profile" -P "$root/x86bart/firmware-patches/prepare.cmake") || exit 1
done
```

| Profile | Historical inputs | Source verification |
|---|---|---|
| topbench-trace | Production 0001–0025, archived native-dispatch 0026 from aot/fw, then topbench-trace.diff. | All source files match aot/t386. With AOT_TRACE the tracer writes three fields per row in trace.txt. The emulator needs the explicit memory dump option for mem.bin. |
| wolf-trace | Production 0001–0026, archived 0027–0033, native-dispatch 0034 with the VM exit counter, then wolf-trace.diff. | All source files match wolfaot/t386. With AOT_TRACE the exit hook writes trace.txt, mem.bin, cpu.txt and emm.txt. Each trace row has four fields including the count of visits before execution. |
| firmware | Production 0001–0026, archived 0027–0033, local 0034–0037. | All source files match night/wfw-wolftime/build/wolftime/_deps/tiny386-src. The machine-translated-sources.diff applies with zero offset to the current firmware CMake source. |

The archive is tiny386 revision d74b3a708d84f8598ad92615762168eeb56cd6cc. Source comparisons excluded Finder metadata. The historical directory names above are relative to the scratch root identified in [the SD investigation](SD-MODULES.md). The optional overlays leave the normal firmware build separate.

0027–0033 are the archived VGA, FM synthesis and interpreter optimizations from night/wfw-wolftime. Three patches numbered 0034 exist in night. The wfw-wolftime variant combines native dispatch and VM exit accounting. Applying the fwa variant followed by wolfaot/patches/t386-vm-exits.diff yielded the same tree. The wfw-p5cnt variant instruments guest instructions per VGA flip. It differs from 0035 in two hunk positions and is already represented by 0035. The Wolf trace patch belongs immediately after native-dispatch 0034. Applying it after 0037 requires an 11-line offset.

For a capture use the prepared profile's _deps/tiny386-src as T386 and compile fast/fast.c with -DAOT_TRACE. Leave AOT_NATIVE and NATIVE_PROGRAMS undefined for the capture. The archived TopBench and Wolf traces are different formats. Counts from Wolf's pre-execution hook include faulting attempts. For a translated firmware build, fwbuild.sh additionally needs generated C, runtime sources, ESP-IDF, the machine CMake overlay, and the build's recorded ESP386_TRANSLATED_FLAGS. The archived wolftime timing build used AOT_KEEP_CHECK, AOT_V86 and AOT_TIME. These source-level checks establish patch and source reproducibility. Compiler/linker identity, guest capture, generated modules and performance have separate gates.
