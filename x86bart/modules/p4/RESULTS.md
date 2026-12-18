# Loading DOS translations from SD

The final P4 trial ran both applications and accepted live updates without changing the firmware. TopBench scored 816 after replacement. Wolf3D turned at 40.52 and 40.24 FPS in plain DOS and 38.35 FPS with EMM386. These are guest page flips. The experiment used existing translations and a trusted lab key. Shipping an arbitrary DOS program still requires work on translation coverage, correctness and memory accounting.

Use one fixed virtual address and borrow physical pages for one application at a time. Leave the DOS files alone. Keep ELF as a host toolchain format. The final RV32 links contain no undefined symbols or remaining relocations. Changing the link address by 16 MiB changed 923 bytes in TopBench and 580 in Wolf3D, so blindly moving these linked bytes is unsafe. The [host experiments](../README.md) cover PIC and shared objects. Espressif's [ELF loader](https://components.espressif.com/components/espressif/elf_loader) supports P4 and streamed relocation. Those features would matter for multiple concurrent address spaces or arbitrary imports. Neither workload required them.

## Device evidence

The board ran p4pc+radio on rev 1.3 at 360 MHz, with the local display, 16 MiB guest RAM and 32 MiB physical PSRAM. Only the application at 0x90000 changed. The development image was 2,524,672 bytes, 45,840 more than the starting 2,478,832 bytes. That delta includes instrumentation and crypto. The DOS programs ran on disposable writable floppy forks. No SD payload was linked into the firmware.

| First activation | Signed SD bytes | Mapped bytes | Read phase | Signature | Total | Free PSRAM after map |
|---|---:|---:|---:|---:|---:|---:|
| TopBench | 2,998,048 | 3,014,656 | 307.092 ms | 166.201 ms | 473.858 ms | 3,048,860 |
| Wolf3D plain DOS | 2,516,596 | 2,555,904 | 254.964 ms | 150.993 ms | 406.834 ms | 3,526,992 |
| Wolf3D EMM386 | 2,516,596 | 2,555,904 | 246.058 ms | 151.027 ms | 397.803 ms | 3,527,048 |
| Wolf3D generation 4, plain DOS, second firmware | 2,624,560 | 2,686,976 | 263.766 ms | 155.133 ms | 420.127 ms | 3,499,160 |
| Wolf3D generation 4, EMM386, second firmware | 2,624,560 | 2,686,976 | 261.099 ms | 154.883 ms | 417.214 ms | 3,370,076 |

These are individual wall-clock observations. The first phase includes open, allocation, page checks and reads. Total ends after binding, cache synchronization and mapping, before guest matching. Mapped bytes exclude allocator metadata and fragmentation. File transfer over Wi-Fi took 51.93 and 39.32 seconds respectively in this run. Keep transport time separate from cold activation.

The lab checks the protection registers on both cores. A guest-core probe alternated two separately signed functions returning 42 and 43 at the same address 1,000 times without a wrong result. Four samples of 10,000 calls each took 110,016 to 111,382 cycles for the loaded function and 119,068 to 120,193 for the linked control. This measures a tight call loop. It excludes guest lookup, guard cost and helper calls. The revision lacks the requested ECDSA hardware path. Software verification worked, but the stress loop added about 77 seconds to startup. Keep that test out of release firmware.

## TopBench and replacement

The original radio firmware gave 61, 63, 63, 63, 63, 61, 65. Median 63. Firmware one with SD generation 1 gave 824, 838, 835, 833, 832, 830, 835. Median 833. A second launch gave 709, 696, 731, 712, 702, 712, 693. Median 709. Do not treat 833 as a repeatable lower bound. On this same firmware Wolf ran from its own file and accepted the generation 3 update.

On the second firmware the same seven-sample procedure on TopBench's realtime screen gave these medians. Samples were two seconds apart plus HTTP latency. The sample is the current score, above the database match.

| SD state | Score | Observation |
|---|---:|---|
| Generation 1 | 793 | Executed at segment shift +13. The optimization switch was off from the preceding Wolf control. |
| Live replacement with generation 2 | 58 | Loader rejection 2. That build grouped allocation and physical mapping failures. Interpreter continued. |
| Signed stale guest bytes | 59 | Three rejections after the hint matched, then interpreter only. |
| Module removed and directory refreshed | 58 | Only the Wolf candidate remained. |
| Generation 2 on next DOS launch | 796 | Optimization switch on. 3,013,084 payload bytes, 3,014,656 mapped, 498.156 ms to load. 13,271,165 native calls reported at unload. |

This sequence changed neither the P4 firmware nor the code on the original floppy. The previously published static score of 769 used another build. Variation across even the two identical generation 1 launches rules out inferring a precise dispatch penalty from that comparison.

The third build splits rejection 2 into allocation, missing source mapping and invalid page layout. It retains a reusable arena, described below. The earlier rejection did not distinguish those cases, so the exact cause of that particular TopBench failure remains unknown.

## What slowed Wolf3D

The [generator](../../tools/seeds.py) skipped an interrupt entry with trace kind zero. [Generation 3](../wolf_irq.py) adds that handler and a callee. While Wolf was still executing under EMM386, a signed update on SD replaced generation 1. Firmware stayed unchanged. Guest dispatch misses fell from 24,327/s to 150/s. The load took 408,447 us for a 2,565,576-byte payload mapped into 40 pages. No page-table refusals appeared during either turn.

Two other sources of interpreter work were the generated VGA column scalers and the guard that expired after 64 cycles outside the image. [The runtime trial](../README.md) recognizes bounded MOV runs and tracks stores. The switch changes both together. The test does not attribute their combined gain to either one alone.

The second application build restored the historical VGA and FM patches 0027 through 0029 missing from the starting tree. It also enabled elapsed-time probes and omitted the boot stress test. Its image is 2,420,224 bytes. For the timing trial the guest allocation ceiling borrows 394,256 bytes from the picture ceiling for VGA history, palette and allocator overhead. This is a budget transfer. It does not change the 16 MiB visible to DOS.

| Turning on level 1 | Interpreter | Module with trial switches off | Module with switches on |
|---|---:|---:|---:|
| Plain DOS, first firmware, generation 1 | 6.18 | 4.38 | 7.72 |
| EMM386, first firmware, generation 1 | 3.36 | 1.76 | 3.05 |
| EMM386, first firmware, generation 3 | same control | unmeasured | 8.36 |
| EMM386, second firmware, generation 3 | 10.47 | 12.05 | 26.40 |
| Plain DOS, second firmware, generation 3 | same control as generation 4 | unmeasured | 37.50 |
| Plain DOS, second firmware, generation 4 | 16.14 | unmeasured | 40.71 |
| EMM386, second firmware, generation 4 | 10.47 | unmeasured | 30.86 |

FPS counts guest color CRTC start-address high register writes divided by summed wall time. It does not count displayed frames. Each test held Right in `wolf3d tedlevel 0 normal nowait`, discarded the first two counter reports and retained complete intervals. Audio, display and networking remained enabled. These are sequential runs. The scene and music phase can vary. The older 12.05 and 22.06 FPS route measurements used different software and a moving route. The similar number here does not identify the cause of the earlier split.

For the second firmware with generation 3 enabled, 584 flips took 22.118 seconds. Four complete five-second timing intervals after warmup attributed 64.96% of wall time to CPU steps, 16.09% to VGA refresh and 11.13% to mixing. The timers include any preemption inside each call. There was no paired static full-application build in these runs.

In plain DOS the [segment guard](../segments.py) reduced repeated bounds checks in the hot routines. Generation 3 produced 832 flips in 22.185 seconds. Generation 4 produced 903 in 22.180 seconds. Two short stationary samples of generation 4 counted 101 flips in 2.005 and 2.008 seconds. That is not sustained 50 FPS while turning. Renaming the module out of the scan and issuing `bart` unloaded generation 4. Every retained interpreter interval then reported zero native instructions.

The SDIO radio timed out once during a screenshot and again during a module upload. USB telemetry continued. After the failed upload the previous 2,565,656-byte file remained on SD. The console rebooted the device without reflashing and the retry succeeded. The cause of the radio failures is unresolved.

Generation 4 under EMM386 reported 685 flips in 22.195 seconds. It made 14,786 page-map checks with no refusals. Plain DOS made none. Both runs reported zero changed-code rejections in the retained intervals. This rules out repeated rejection as the explanation for the remaining gap in those intervals. It does not isolate the cost of checking the map.

The historical route samples in `night/raw` have no PC trace. The median translated instructions per flip in rr-2 and rr-4 were 80,448 and 80,576. The median interpreted counts were 29,120 and 32,704. Both executed translated code. This evidence cannot tell which individual instructions were responsible for the slower launch. Use per-entry miss counts and replay the same route across multiple cold starts before attributing the entire historical split to the IRQ.

The [host controls](../README.md) include a three-pair static versus dynamic comparison and an exact block test on 32 input states. The broader sampled checks still disagree on some flags, and the audio gate exits on mixer register 0x0e even with only the interpreter. No full guest-equivalence claim follows. The P4 comparisons used the DOS programs and the hardware counters. The [screen sheet](../../../firmware/build/proof/bart-activation.png) shows TopBench and Wolf3D on the first firmware.

## Repeat launch

Root cause: the second firmware gave aligned pages back after each unload. A later guest found no sufficiently large contiguous allocation. The initial loader at loader.c lines 72 and 117 freed and then requested the mapped size again. IDF 6.1 heap/tlsf/tlsf.c lines 560 and 570 add alignment and a minimum gap before looking up the block. The repeated plain DOS launch had 6,057,000 bytes free and a reported largest block of 2,686,976 bytes, equal to the mapped extent before alignment overhead. Both activation and manual retry returned code 2. All kept intervals reported zero native instructions at 17.19 FPS. See trial/repeat-start.log, trial/repeat.log and trial/recheck.log.

The [revised loader](loader.c) asks for 3 MiB on the first candidate and retains it from the first successful load until device reboot. It maps only the active extent. Unloading still removes the executable mapping and dispatch entries. Rejecting a first candidate releases the temporary allocation. This trades reclaimable memory between programs for predictable replacement. The first allocation can still fail, and the general memory budget must account explicitly for this arena before release.

The third application image occupied 2,424,320 bytes. The device reported 16 MiB guest RAM, both PMP checks passed and the staging arena started at 0x49a20000. The active virtual address remained 0x4a000000. The same DOS session accepted both replacements below without a reset.

| TopBench generation | Load ms | Seven live scores | Median |
|---|---:|---|---:|
| 2 | 506.313 | 817, 822, 809, 837, 826, 821, 818 | 821 |
| 1 | 521.796 | 816, 805, 805, 824, 809, 813, 786 | 809 |
| 2 | 502.204 | 819, 814, 816, 817, 797, 823, 808 | 816 |

This deliberate downgrade also confirms there is no anti-rollback policy. Signing authorizes code. It does not impose release order.

Wolf generation 4 then used the same arena. The first plain DOS turn measured 898 flips in 22.162 seconds, **40.52 FPS**. All five consecutive live refreshes loaded and activated the module, taking 417.147 to 425.158 ms each. Free PSRAM at the fifth activation was 2,906,928 bytes. The next guest boot used EMM386 and measured 852 flips in 22.214 seconds, **38.35 FPS**. The first firmware needed a different physical allocation on every switch. The retained arena required no new allocation for these switches.

The faster EMM386 run logged 5,184 map checks in 22.214 seconds, versus 14,786 in 22.195 seconds on the second image. Mixer time also changed from 12.17% to 8.21%. These are correlations. The test did not control interrupt rate or mixer workload across launches.

On returning to plain DOS after EMM386, the same generation 4 file activated at shift zero in 421.677 ms. The run counted 892 flips in 22.165 seconds, **40.24 FPS**, and 74,794,003 native guest instructions. This is the sequence that previously fell back to interpretation. The final image logs are in `arena/test2.log`, `arena/cycle.log`, `arena/{plain,emm,repeat}.log` and the last three activations in `top-device.log`. Use the sum of flips divided by the sum of microseconds times one million, skipping the first two reports in each turn log.

## Deployment

Use the [build commands](../README.md). The first lab image used `link.py --stress` with the switch after both paths. This variant needs the five test files emitted by signing-key initialization, xta.bin, xtb.bin, xtbad.bin, xtabi.bin and xtcut.bin, at the SD root before boot. The probe runs on every full boot. Its temporary stack is 16,384 bytes. The default omits the probe. The optional `--timing` wraps CPU step, VGA refresh and mixer calls with elapsed-time counters.

Install signed btop.bin or bwolf.bin at the SD root through the existing file service. Finish the upload before issuing the USB console command `bart`. The current lab refreshes the directory at a guest safe point, also on guest reset. It scans up to six candidates and activates on matching code in memory. An absent file requires a refresh to retire a resident copy. The interpreter handles unmatched execution. A synchronous cold load pauses the guest. For interactive updates, prefetch the next candidate from the storage task or accept the measured cold pause. Avoid per-function SD demand reads until ordered traces show a benefit.

## Boundaries

The firmware uses the [IDF cache synchronization API](https://docs.espressif.com/projects/esp-idf/en/latest/esp32p4/api-reference/system/mm_sync.html), private MMU reservation and the P4 HAL. A scratch build replaces the application PMP layout for this specific 32 MiB board with empty LP text. The 4 MiB aligned RX window starts at 0x4a000000. The alias at 0x8a000000 is denied. Payloads are capped at 3 MiB. The loader allocates whole aligned 64 KiB pages, authenticates bytes, fills 15 helper slots, writes back and invalidates, removes the writable mapping, maps RX, checks every mapping and executes fence.i. Only the pinned guest core runs modules. Unload restores the writable staging mapping for reuse. No general cross-core execution or DMA isolation claim follows.

Treat a signing key as firmware authority. The unsigned discovery hint can trigger work but cannot authorize a jump. Verification covers the 16-byte envelope prefix and the exact payload. The lab rejects bad signatures, incompatible ABI and short reads. It trusts the producer's internal tables and code. No revocation, rollback policy or sandbox is implemented. An older valid signature alone says nothing about whether the current guest bytes match. Keep guest relocation and code guards independent of native authentication.

Local run artifacts are under `firmware/build/bart` and `firmware/build/bart-mod`. Keep private keys and original guest material local.
