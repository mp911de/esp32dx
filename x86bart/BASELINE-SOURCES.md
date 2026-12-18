# Milestone A source recovery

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
