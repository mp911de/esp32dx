# Load one translated program from SD at a time

The [lab implementation](modules/README.md) runs independent TopBench and Wolf3D payloads from SD on ESP32-P4 rev 1.3. The [device report](modules/p4/RESULTS.md) records the measurements and limits. The earlier investigation and proposed gates follow for comparison.

Mark wants to change translated software without changing firmware or DOS media. That requires independent installation. It does not require simultaneous residency, a DOS loader hook, or an on-device linker. Drop all three from the first experiment. Keep the interpreter available throughout.

The first decision is whether the P4 can safely reuse a protected executable PSRAM window without consuming equivalent flash space or losing required guest memory. A successful ELF parse cannot settle that question.

## What exists

I inspected existing RV32 files with the ESP toolchain's nm and readelf. These are historical builds, not measurements of proposed modules.

| Archived build | Functions | Function symbol bytes | Six table bytes | Sum |
|---|---:|---:|---:|---:|
| TopBench rot | 898 | 2,684,926 | 327,088 | 3,012,014 |
| Wolf3D wolfaot | 557 | 2,311,062 | 219,890 | 2,530,952 |

The sums exclude alignment, unnamed constants, helpers, loader, and runtime state. A 3 MiB slot would leave only 133,714 bytes above TopBench's sum. Size the slot from a packed link. Measure peak usage during replacement too.

Evidence comes from the existing temporary directory `/private/tmp/claude-501/s/165235598069/scratchpad/night`. The two stems are `fw/build/rot/esp386dx` and `wfw-wolfaot/build/wolfaot/esp386dx`. For each ELF, sum decimal sizes from `riscv32-esp-elf-nm -S --radix=d` for `^aot_f[0-9]+$` and separately for aot_fn, hash, image, range, reloc, and segs with the aot_ prefix. Preserve the inputs before relying on temporary files in a later run.

* TopBench's map places aot_fn at 0x484e83a0. Its aot_tab.c.obj has 898 R_RISCV_32 entries in .rela.rodata.aot_fn. Its aot_hot0.c.obj has 596 R_RISCV_CALL_PLT records in code and read-only sections, plus branches and relaxation records. Ten undefined symbols include aot_cc_all, aot_movs, and rt_rcrw. These are **input** relocations. Count remaining relocations after the host link before designing a loader.
* [The generated interface](runtime/aot_gen.h#L23) names a single program's tables. [Dispatch](runtime/aot_run.h#L517) indexes those tables and [calls native pointers](runtime/aot_run.h#L576). Compile-time sizes, cached entries, and direct helper references couple that program to the firmware. [The build](qgen/fwbuild.sh#L3) also assumes a separate patched firmware tree. An initial loader-capable firmware is necessary. A compatible AOT change should need only a new SD file.
* The existing radio map reserves 0x270000 bytes for firmware pages. The archived maps reserve 0x570000 and 0x4e0000. These builds differ beyond translation. Do not treat their subtraction as module size. The [firmware allowance](../firmware/main/memory-budget.h#L20) is 3 MiB. Its 576 KiB of unused allowance in this map is not a free executable arena. Account separately for the slot, index, state, and staging in the [whole-device budget](../firmware/main/memory-budget.c#L61). Preserve the configured guest, local display, and remote desktop. If full translations do not fit, test a host-selected hot subset with interpreter fallback before proposing a smaller guest.

## Why PSRAM needs its own test

The [board enables XIP](../firmware/sdkconfig.board.p4pc#L8). The existing radio sdkconfig enables PMP, preconfigured PSRAM protection, instruction fetch, and PSRAM rodata. Its page size is 64 KiB. In the installed IDF 6.1 tree under `~/.espressif/v6.1/esp-idf/components`, inspect these files.

| Source | Consequence |
|---|---|
| esp_hw_support/port/esp32p4/cpu_region_protect.c lines 98 to 102, 168 to 185, 272 to 276 and 330 to 346 | The protected layouts lock executable text RX and heap RW. Ordinary heap allocation grants no execution permission. The local P4 reference manual's PMP section, extracted lines 7872 to 7889, describes the lock. |
| heap/port/esp32p4/memory_layout.c lines 65 to 69 | SPIRAM lacks MALLOC_CAP_EXEC. Do not infer heap execution from boot-time XIP. |
| esp_psram/xip_impl/mmu_psram_flash_v2.c lines 61 to 104 | Boot code uses a different writable mapping to populate protected memory. This is a lead to investigate. It proves neither runtime remapping nor safe multicore replacement. |

First examine a fixed RX virtual window reserved at startup, excluded from heap and firmware payload. Test mapping authenticated PSRAM pages into it only after removing writable access. Prove mapping ownership, available PMP entries, no writable alias while live, both cores quiescent, and no added flash padding. Stop if the supported memory setup cannot provide this. Do not disable global protection. A PIC or ELF file faces the same constraint.

Use the [P4 cache synchronization guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32p4/api-reference/system/mm_sync.html) and the installed esp_mm/esp_cache_msync.c lines 96 to 154. Verify data writeback, mapping changes, instruction invalidation, and per-core instruction synchronization against the actual IDF path. Pin native execution to the guest core first. Never perform an SD read or remap while a translated frame is live.

## Which format to try

| Candidate | Experiment and rejection rule |
|---|---|
| Host-linked fixed window, preferred first | Link all internal references on the Mac at a reserved P4 address. Pass firmware services as a table. Require zero unresolved imports and zero runtime fixups. Reject if a stable address costs firmware padding or cannot be reserved. |
| Position-independent image | Link local calls PC-relative and encode table entries as offsets. Inspect GOT, jump tables, compiler helpers, gp and TLS assumptions. Run the same payload at two legal bases. Reject hidden absolute references or unhandled fixups. |
| Existing ELF loader | [Espressif lists P4](https://components.espressif.com/components/espressif/elf_loader/examples/elf_loader_example) and [offers PSRAM loading](https://github.com/espressif/esp-iot-solution/blob/master/components/elf_loader/Kconfig). Check the pinned version's accepted ELF types, relocation set, memory policy, exposed symbols, and streaming costs. Test the same function and block. Prefer it if it meets protection and resource limits with less maintenance. |

Keep ET_REL as a host input. Compare its allocatable relocations with each final link. Do not implement a general relocator for discarded debug, branch, or linker relaxation records. If fixed placement wins, even the function table can stay host-linked. DOS MZ fixups still adjust guest segment words at load time. They never patch RV32 instructions.

## Proposed deployment and ABI

```text
Mac    translate -> link for slot -> sign -> upload complete package
SD     /sdcard/bart/topbench.bart       /sdcard/bart/wolf3d.bart
DOS    original EXE or COM -> guest memory -> interpreter
P4     candidate -> authenticate -> load -> recheck guest -> dispatch
                                          mismatch -> interpret
```

Use the [SD mount](../firmware/components/storage/storage-idf.c#L258) outside all disk images. Stage a pending file, verify it, publish a complete generation, and rescan on explicit refresh. Test interrupted publication and recovery before relying on rename. Keep the last complete generation or interpret. Do not write module data or an index to onboard flash.

* **Package.** Versioned bounded header, target ISA and ABI, slot address if fixed, section offsets and lengths, entry offset, guest identity and relocation records, generation, and signature covering all metadata and payload. Reuse ELF segments if that wins. The device trusts an owner key. Authenticate the exact bytes loaded before execution. Treat SD, guest data, filenames, and upload clients as untrusted. Signing authorizes native firmware-level code. It provides no sandbox.
* **Interface.** One entry taking a versioned services table, machine state, entry index, and budget. Use fixed-width fields, size checks, required capabilities, and explicit exit reasons from [the runtime contract](PLAN.md#runtime-contract). Keep tiny386 internals private. Link pure arithmetic locally or via measured callbacks. Reject unresolved libc, compiler, and private firmware symbols. Compatible compiler changes need no firmware change. New mandatory host services do.
* **Discovery.** Index small signed candidate descriptors in RAM. Reuse [relocation-aware comparison](runtime/aot_run.h#L390) at interpreter checkpoints. Match mode, relative CS:IP, and several stable spans to infer a base. Validate all translated entry bytes with declared fixups before use, including chained edges. Ambiguous matches interpret. Match unpacked code after DOS unpacking. Unknown overlays interpret. Check EMM386 mappings and permissions. If a writer cannot be tracked, revalidate before reuse.
* **Lifetime.** One resident module, many installed. Interpret during loading. At a dispatcher boundary drain active calls, invalidate recent hits, chains, mapping state and generation, then replace the slot. Recheck guest identity after I/O. Code stores exit before stale instructions run. DMA, remapping, overlays, removal, and refresh invalidate affected state. Do not evict on a short DOS or BIOS excursion. Count misses and swaps before adding eviction policy. If the card disappears, revoke on detection and continue interpreting.

## Clearance sequence and pass criteria

1. **Host only.** Preserve archived evidence. Reproduce the static controls in an isolated lab. Compare all three links for a constant-return function and a real generated block with memory, flags, and a helper. Inventory imports, section sizes, remaining fixups, firmware delta, and projected peak PSRAM. Exercise bad lengths, wrong ABI, untrusted signatures, and partial uploads. Reject before native entry. Stop before device work.
2. **P4 memory proof, separate clearance.** Boot one experimental loader firmware. Load signed functions returning distinct values from SD into the same address, alternate 1,000 times, and check every result. Verify protections on both cores, no stale fetch, no flash-backed slot, and unchanged guest budget. Reject any design requiring a permanently writable executable region. If infeasible, report that constraint before proceeding.
3. **One translated block.** Run original x86, static translation, and SD translation from identical state. Compare registers including upper halves, defined flags, segments, CS:IP, memory writes, ordered I/O, budget exit, and fault restart. Include two DOS load bases, a code write, and a changed mapping. Require zero unexplained differences and positive native entry counts. Use [strict replay](PLAN.md#b-establish-an-oracle), since the existing verifier tolerates discrepancies.
4. **Applications.** First TopBench, then Wolf3D. Use the same loader firmware throughout the deployment demonstration. Install both separately, run A, B, then A. Replace A while installed, confirm a distinguishable new generation executes, remove A, and run the unchanged DOS program entirely interpreted. B must remain usable. Repeat after reboot. Record firmware build identity, module generation, guest-visible results, native counts, and module-related flash writes, required zero. Reject a stale guest version, corrupt payload, wrong target, and invalid signature. Test eviction during a pending load and interrupted update. Run PFTEST and compare all result words and ordered fault records.
5. **Cost.** Compare against separately recorded static controls with the same translated coverage and guest configuration. Measure SD bytes, RX pages, peak additional PSRAM and internal RAM, cold match-to-entry, refresh-to-entry, warm dispatch cycles, fallback rate, TopBench pass time, and Wolf3D turning and route frame times. Use paired runs and the [D2 GPIO15 analyzer setup](../docs/logicanalyzer.md) at 50 MHz. Apply PLAN.md's 5% median slowdown limit per workload. Report cold latency separately. Measure one complete edit, pack, upload, refresh, and execution cycle. Automate only the steps that survive.

Second pass on the design removes a persistent registry, background directory polling, and per-block SD access. The first prototype needs one explicit refresh and a bounded in-memory candidate list. No product decision about sacrificing guest RAM or weakening protection is assumed.

## Proposed edits to PLAN.md

Keep A and B as controls. Run the memory proof before C or D can delay a feasibility verdict. Pull the minimum descriptor and service boundary from E forward for the block test. Keep C and D independent of deployment. Finish E with lifecycle and isolation tests. Extend F with host packaging, SD refresh, removal, and the two-program proof. Keep the static object for comparisons. No production changes proposed until those results exist.
