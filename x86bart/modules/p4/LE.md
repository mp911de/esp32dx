# Win386 LE objects

During a 36-second WfW 3.11 startup the host executed 104,183,523 signed native guest instructions for the VMM object and 2,315,197 for IFSMGR in separate runs. Each count is an original guest instruction completed by its RV32 payload. A complete Windows translation and P4 performance remain unverified. [VMM run](../../../firmware/build/bart-leload-Rk1zQb/finalvmm-gate/installed/log), [IFSMGR run](../../../firmware/build/bart-leload-Rk1zQb/finalifs-gate/installed/log)

## Build and install

The producer accepts a standalone LE or a W3 member from a guest executable. The example uses the RISC-V GCC and objcopy on PATH and an existing signing key trusted by the firmware.

```sh
python3 x86bart/tools/le_module.py WIN386.EXE vmm.payload --member WIN386 --object 1
python3 x86bart/modules/p4/sign.py "$key_dir" vmm.payload bvmm.bin
```

Install `bvmm.bin` in the SD root and refresh the experimental module catalog with the console command `bart`. Removing the module and refreshing restores interpreted execution. The guest disk stays intact.

## Execution contract

The normal x86 decoder supplies trusted instruction boundaries in flat CPL0 protected-mode code. The module handles unprefixed 32-bit `MOV reg, imm32` with a literal, same-object relocation or verified cross-object relocation. It also handles `CLC`, `STC` and `CMC`, preserving all flags except carry. Short `JZ` and `JNZ` consume ZF, preserve every flag and return the next guest IP. Other instructions, changes to guarded bytes, absent mappings and instructions spanning physical pages use tiny386.

The signed envelope is 80 bytes, version 1, kind 4. Payload addresses refer to fixed slot `0x4a000000`. The inner ABI 4 header gives generation, guest object length, native entry at slot + 256, page-witness table and original object bytes. Its mode 8 hint contains three distinct 16-byte witnesses from the first guest object page. `h[9]` and `h[10]` give the optional cross-object record count and address. Each 88-byte record names one source instruction, the expected target addend and size, two independent source fixups with their addends and three target byte witnesses. Earlier packages with no table remain valid. Earlier loaders reject a module carrying the extra table by their extent check. [Format validation](../le-format.h), [producer](../../tools/le_module.py)

The binder searches virtual addresses at byte granularity, including unaligned VxD bases. It checks the current CR3, RAM mappings, three source object witnesses, a witness on the current mapped page, opcode and operand. A cross-object MOV must also resolve the same base from both live source fixups and match all three signed target byte ranges. Runtime-patched six-byte `INT 20h` service cells are excluded from identity witnesses. An observed IFSMGR site changed from `CD 20 86 00 01 00` to `FF 15 D8 18 01 80`, a Windows VxD dynamic link. A signing key authorizes native execution with firmware privileges. [Guard](../le-guard.h), [Windows VxD dynamic linking](https://bitsavers.trailing-edge.com/pdf/microsoft/windows_3.1/Thielen_-_Writing_Windows_Virtual_Device_Drivers_1994.pdf#page=40)

## Full instruction modules

Inner ABI `0x20004` carries every decoded instruction of one 32-bit object. Each step compares all opcode bytes with live memory and reads 32-bit operands live. A step that meets MMIO, a page split or a fault has no side effect and goes back to the interpreter. [Producer](../../tools/le32full.py), [runtime](../le-full.h)

| Claim | Result | Limit |
|---|---|---|
| Packaged | 161 of 161 code objects, 1,212,837 bytes, 441,259 sites | 34 16-bit objects in the same files are not covered |
| RV32 bytes equal the Mac build | All 441,259 sites, 77.6M trials | Compares two builds of one source, so it cannot find a wrong rule |
| Mac build equals the interpreter | 25,119 sites, 590.9M steps, 0 mismatches | Other sites never ran. System services are covered by the RAM comparison only |
| 36 s Windows start | Guest RAM and screen identical to the plain run | One scenario |
| Ring 0 32-bit instructions in that run | 91.6% native, 5.6% system service, 0.3% declined, 2.5% without owner | Without owner: emulator BIOS and code VMM builds at run time |
| Device | Not integrated and not tested | `BUILD_ESP32` leaves the runtime out. The modules need 12.9 MB |

Run with `BART_LE_FULL=check` to compare each step and `BART_LE_FULL=run` to execute natively. `python3 x86bart/tests/check-le-full-rv.py "$packages"` compares the RV32 bytes.

## Reproduce the host checks

Use a configured P4 build tree, a configured native tree, a supplied WfW 3.11 disk and fresh output directories. Only the independent retirement observer uses the two installation-specific guest ranges. The package builder and catalog receive neither range.

```sh
python3 x86bart/tests/check-le.py
python3 x86bart/tests/check-le-objects.py "$wfw_disk" "$native/_deps/tiny386-src" "$key_dir" "$packages"
python3 x86bart/modules/build.py "$p4" "$vmm_host" --mac "$native" --le-reference 0x80001000 77604
python3 x86bart/tests/check-le-installed.py "$vmm_host/esp386dx" "$native" "$wfw_disk" "$vmm_proof" --branch-fault
python3 x86bart/modules/build.py "$p4" "$ifs_host" --mac "$native" --le-reference 0x8003bba0 44792
python3 x86bart/tests/check-le-installed.py "$ifs_host/esp386dx" "$native" "$wfw_disk" "$ifs_proof" --guest-file WINDOWS/SYSTEM/IFSMGR.386 --member '' --compare-only --check-binding --branch-fault
for run in original installed damaged stale updated lifecycle; do
    python3 firmware/native/claims.py x86bart/tests/le.claims "$vmm_proof/$run" "$native/read-text" || exit 1
done
```

The batch read 91 executable objects from 31 WIN386.EXE members and 14 standalone drivers. It signed 75 packages with 8,617 candidate sites, including 275 cross-object MOVs and 3,223 carry instructions. Each site ran at two addresses against the original x86 decoder. Each carry instruction ran with both input carry values. All 23,680 complete 112-byte state comparisons and 48,460 changed-input fallback checks passed. Fifteen objects lacked suitable identity bytes and one contained no supported instructions. [Object results](../../../firmware/build/bart-A-le-unaligned-x4rRHE/extended-all/objects.tsv), [x86 and RV comparisons](../../../firmware/build/bart-A-le-unaligned-x4rRHE/extended-all.log)

| Separate WfW startup runs | Guest object retirements | Native commits |
|---|---:|---:|
| VMM, original, corrupt signature or stale object identity | 523,682,120 each | 0 each |
| VMM, installed | 523,682,120 | 9,278,275 |
| VMM, changed literal | 523,682,120 | 9,278,269 |
| VMM, hot update then removal | 523,682,120 | 4,001 |
| IFSMGR, original / installed | 6,112,628 each | 0 / 917,230 |
| IFSMGR, independently changed source or target binding | 6,112,628 each | 916,762 each |

VMM generation 2 replaced generation 1 after 506 commits. Removing the module after 4,001 commits left 523,470,422 original guest instructions to run. All 229 observed distinct VMM states matched the signed RV32 payload. Changing inputs produced 458 fallbacks. [Live lifecycle](../../../firmware/build/bart-A-le-unaligned-x4rRHE/vmm-final/lifecycle/log)

IFSMGR originally retired 3,800 immediate MOVs and 913,430 carry instructions in the measured window. The unaligned object at `0x8003bba0` committed all of them. At offset `0x98e2` an independently captured original x86 RAM dump established target base `0x80200000` from two other fixups and three target byte ranges. Changing either binding independently sent exactly 468 MOVs back to x86. All 54 observed full states matched, and 110 altered input checks declined. The signed IFSMGR object is 106,704 bytes. [Installed log](../../../firmware/build/bart-A-le-unaligned-x4rRHE/target-proof/installed/log), [source mutation](../../../firmware/build/bart-A-le-unaligned-x4rRHE/target-proof/source-changed/log), [target mutation](../../../firmware/build/bart-A-le-unaligned-x4rRHE/target-proof/target-changed/log)

With all 75 packages installed on the host the shared slot loaded a module 52 times. Seven objects committed 4,492,843 native instructions between them. The 33,554,432-cycle residency window limits reloads and also sends eligible instructions from other owners to the interpreter. Actual P4 loading time remains unmeasured. [Mixed run](../../../firmware/build/bart-A-le-unaligned-x4rRHE/extended-multi/log), [frame checks](../../../firmware/build/bart-A-le-unaligned-x4rRHE/final-ocr.log)

An earlier MOV-only P4 candidate linked the fixed-slot loader and embedded the board public key. That result predates the unaligned binder, cross-object guards and carry instructions above. [Earlier link](../../../firmware/build/bart-A-le-portable-lu3z3Q/combined-link.log), [earlier image and key](../../../firmware/build/bart-A-le-portable-lu3z3Q/combined-key.log)

## Conditional branches

The producer reads the opcode and signed displacement from the executable object and excludes bytes touched by fixups. It emits candidate translations without a trace. The interpreter establishes an instruction boundary at dispatch. The signed handler checks both input bytes and computes the next IP from the live zero flag. The regular fetch path handles the next instruction, including any page fault.

| 36-second WfW startup | Owned x86 instructions | Earlier native | Native with short JZ/JNZ | Newly native branches |
|---|---:|---:|---:|---:|
| VMM | 523,682,120 | 9,278,275 | 53,247,238 (10.17%) | 43,968,963 |
| IFSMGR | 6,112,628 | 917,230 | 1,855,579 (30.36%) | 938,349 |

Original and module runs had equal owned instruction counts and reached Program Manager. The VMM and IFSMGR packages are 277,434 and 205,448 bytes. With both packages installed, each loaded 26 times into the shared slot. Together they retired 27,858,608 guest instructions, including 22,247,959 VMM branches and 472,389 IFSMGR branches. [VMM control](../../../firmware/build/bart-lebranch-uRAqFu/vmm-off/log), [IFSMGR control](../../../firmware/build/bart-lebranch-uRAqFu/ifs-off/log), [combined VMM observer](../../../firmware/build/bart-lebranch-uRAqFu/co-vmm/log), [combined IFSMGR observer](../../../firmware/build/bart-lebranch-uRAqFu/co-ifs/log), [combined screen](../../../firmware/build/bart-lebranch-uRAqFu/co-vmm/manager.ppm).

The signed RV32 matched 15,454 original x86 state transitions across both objects at two placements, including both ZF values for every emitted branch. Replaying all observed startup samples matched 953 VMM and 141 IFSMGR states. A separate page-boundary fixture used a real emitted branch from each object, took it into an unmapped guest page and reproduced the original instruction-fetch page fault, error code, fault address and architectural state. [File-derived comparisons](../../../firmware/build/bart-lebranch-uRAqFu/static.log), [VMM live replay](../../../firmware/build/bart-lebranch-uRAqFu/vmm-replay.log), [IFSMGR live replay](../../../firmware/build/bart-lebranch-uRAqFu/ifs-replay.log), [fault results](../../../firmware/build/bart-lebranch-uRAqFu/fault.log).

The branch-capable VMM module also passed installation, changed-code, signature rejection, stale identity and removal on the host. A changed input fell back at exactly six VMM retirements. After removal at 4,596 native retirements, the interpreter finished the same 523,682,120-instruction owned window. Changing either IFSMGR cross-object witness set independently restored x86 execution for 468 MOVs. [VMM lifecycle controls](../../../firmware/build/bart-lebranch-uRAqFu/vmm-gate.log), [IFSMGR controls](../../../firmware/build/bart-lebranch-uRAqFu/ifs-gate.log).

## Register and memory MOVs

The host also supports `MOV r32,r/m32` for register sources, indirect register addresses and indirect register addresses with a signed byte displacement. SIB, absolute addresses and 32-bit displacements remain interpreted. The x86 core resolves the address and segment, translates pages and accounts for memory timing. The signed RV32 validates the opcode, ModR/M and displacement, reads four bytes from the validated RAM operand and writes the destination register. MMIO and split-page reads follow the existing x86 path. The file-derived producer takes no trace input.

| Separate host startups | Owned x86 instructions | Native | Newly native register MOVs | Newly native RAM reads |
|---|---:|---:|---:|---:|
| VMM | 523,682,120 | 104,183,523 (19.89%) | 12,897,100 | 38,039,185 |
| IFSMGR | 6,112,628 | 2,315,197 (37.88%) | 458,644 | 974 |

With both signed objects installed the host retired 53,834,062 instructions and reached Program Manager. All 16,777,216 guest RAM bytes matched original execution in each single-owner run and with both installed. Across all 126 signed object packages, 22,213 additional candidate MOV sites brought the total to 66,268 sites. All 200,524 original x86 state comparisons passed. [Mixed run and RAM comparisons](../../../firmware/build/bart-leload-Rk1zQb/verification.txt), [per-object evidence](../../../firmware/build/bart-leload-Rk1zQb/final-all/objects.tsv), [VMM live replay](../../../firmware/build/bart-leload-Rk1zQb/finalvmm-gate.log), [IFSMGR live replay](../../../firmware/build/bart-leload-Rk1zQb/finalifs-gate.log).

The signer retains outer kind 4. Inner ABI `0x10004` extends the register area with a pointer at word 9 to four validated RAM bytes. The loader accepts the original inner ABI 4. Frozen firmware `83d044a8` rejects the extended ABI during catalog scanning. Its host twin interpreted the guest with identical RAM. For the original ABI use `le_module.py --without-mov-rm32`. The branch-capable packages for that ABI retain the earlier MOV and carry behavior on the frozen host; its short branch handler requires a firmware change. [Frozen target proof](../../../firmware/build/bart-leload-Rk1zQb/branch83/keys.log), [two-file branch-only patch](../../../firmware/build/bart-leload-Rk1zQb/branch83/83d044a8-short-branches.patch), [patched host comparisons](../../../firmware/build/bart-leload-Rk1zQb/branch83/verification.log).

Build the isolated operand checker with `python3 x86bart/modules/build.py "$p4" "$checker" --mac "$native" --le-memory-check`. Place one signed package under `./modules` and run `BART_LE_PUBLIC_KEY="$key_dir/public.h" "$checker/esp386dx" modules/bvmm.bin`. It compares the ordinary catalog and dispatcher against one original x86 instruction for aligned, unaligned, split-page, absent-page, segment-limit, MMIO and changed-code inputs. Each trial compares all 16 MiB of guest RAM and the architectural state. The original and accelerated lanes reported identical page-fault address and error, identical general-protection fault and one four-byte MMIO read. [VMM checks](../../../firmware/build/bart-leload-Rk1zQb/finalfault-vmm/log), [IFSMGR checks](../../../firmware/build/bart-leload-Rk1zQb/finalfault-ifs/log).

## DOS primary and larger installed image

The branch-capable producer signed 126 object modules on the complete installation, 73 standalone LE objects and 53 W3 member objects. They contain 44,055 candidate sites, including 27,368 short conditional branches. Testing every emitted site at two placements and both ZF or CF inputs where applicable passed 156,098 independent x86 comparisons. Twenty objects lacked sufficient identity bytes. Four files had an unsupported object span and two used an unsupported page encoding. [Per-object counts and diagnostics](../../../firmware/build/bart-lebranch-uRAqFu/all/objects.tsv), [full-disk comparison](../../../firmware/build/bart-lebranch-uRAqFu/all.log).

The separate baseline installation has 47 MZ+LE files. The 14 standalone files in the WfW run above are present byte for byte. Scanning the baseline by header produced 73 signed object modules from 40 of its 47 standalone files, with 29,630 x86/RV32 comparisons. The remaining seven have per-file diagnostics. [All 47 paths](../../../firmware/build/bart-leprim-jweR66/results.tsv)

Use `translate-mov.py --dos-primary` to translate the file-backed DOS region preceding an LE header. Both versions of EMM386 and SMARTDRV produced their original DOS status output. INTERLNK help passed 24 exact block comparisons. VSERVER's DOS bootstrap reached a supplied VxD callback, with 69 exact block comparisons. The exact full-block verifier found differences in undefined flags in EMM386 and SMARTDRV. [DOS primary operations and limits](../../../firmware/build/bart-leprim-jweR66/RESULTS.md)
