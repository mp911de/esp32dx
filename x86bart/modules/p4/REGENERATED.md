# Regenerated modules on ESP386DX, December 18, 2026

The board reported ESP32-P4 rev 1.3, two HP cores at 360 MHz, the p4pc+radio profile and 16 MB guest RAM. USB readback matched the partition table, factory offset 0x90000 and loader ELF fingerprint. The application-only flash command compared the entire 2,424,320-byte arena image with flash and skipped writing it. SD uploads were read back before activation. Measurements below are from this session.

| TopBench SD state | Seven current scores | Median |
|---|---|---:|
| Regenerated generation 5 | 814, 814, 801, 832, 815, 819, 816 | 815 |
| File removed, catalog refreshed | 61, 60, 61, 59, 61, 61, 61 | 61 |
| Same file reinstalled, catalog refreshed | 816, 817, 813, 815, 821, 808, 824 | 816 |

DOS stayed on the realtime benchmark throughout. UART reported generation 5 at guest segment shift +13 and 3,602,125 calls at the first unload. First activation took 470.074 ms. Generation 5 used fresh DOS captures and historical placement hints.

| Wolf3D module and boot | Guest page flips | Measured seconds | Guest FPS |
|---|---:|---:|---:|
| Fresh generation 1, plain DOS | 663 | 22.171106 | 29.90 |
| Installed generation 4, plain DOS | 936 | 24.248382 | 38.60 |
| Installed generation 4, EMM386 | 736 | 24.173267 | 30.45 |

Two independent rebuilds of generation 1 produced identical RV32 payloads and passed the 32-state x86 comparison of one block. The board activated generation 1 in 401.614 ms. Restoring generation 4 changed only the SD file. Each timed turn held Right. The calculation sums flips and elapsed microseconds between USB markers, excluding the first two reports. We discarded an initial EMM386 turn that began during startup and repeated it after three consecutive gameplay intervals. These guest page-flip counts exclude display scanout measurement. The previously reported 40.52 and 38.35 FPS belong to [earlier runs](RESULTS.md).

In the slower EMM386 turn the loader checked page mappings 666 times/s, versus 233 times/s in the earlier 38.35 FPS turn. Mixer time rose from 8.21% to 12.16%. A previous 30.86 FPS run also made 666 checks/s. All three runs had zero mapping refusals. The counters combine TLB generation changes and virtual-8086 exits, so they cannot attribute the extra checks or their cost. The 40 FPS EMM386 goal remains open.

## File-derived modules and handoff

The P4 application changed once for this trial. Differential flashing rewrote 313 of 592 application sectors at factory offset `0x90000` and esptool verified the result. Application SHA-256 `a6a9a93ba5ca8089cbe9659a778b8067e555370040865b07b6dee6b68de58d44`. The board subsequently reported a running guest over USB. TopBench and Wolf3D measurements above preceded this flash.

| Guest file | Signed SD bytes | MOV sites | x86/RV32 state comparisons at two load addresses |
|---|---:|---:|---:|
| COMMAND.COM | 66,276 | 63 | 126 |
| CAT.EXE | 80,384 | 163 | 326 |
| MONKEY.EXE | 181,664 | 408 | 816 |
| WIN.COM | 69,584 | 117 | 234 |

Each comparison also ran with a modified guest opcode and verified that dispatch returned with guest state intact. These counts apply to immediate-to-register MOV instructions. DOS kernel work uses a separate experimental image slice. Windows protected-mode execution remains a separate milestone.

While staging a disposable disk on the preceding arena firmware, on-board ZIP extraction panicked in the service job. The saved dump shows invalid TLSF block metadata when miniz freed its read buffer. The original corrupting write is unknown.

The 64 MiB uncompressed disk transfer also failed. The new firmware's dump identifies a five-second CPU0 idle watchdog while the ESP-Hosted radio writer waited on an SDIO transmit-credit transaction. The writer had spent over 400 ms in clock-command acceptance. The dump cannot account for the full watchdog interval. We used the existing `baseline.img` instead. Its four executables matched the host inputs byte for byte. All four signed modules and the DOS batch floppy were uploaded individually and read back successfully.

The six installed candidates were COMMAND.COM, CAT.EXE, MONKEY.EXE, WIN.COM, TopBench and Wolf3D. Each test booted the same disk with EMM386, ran `command /c a:\movtest.bat` to the `BART-SHELL-Z` result and launched the next program from DOS. No catalog refresh occurred between the shell and application. The board executed native code in virtual-8086 mode for all four file-derived modules.

| P4 workload | Native calls | Cold activation | Executable page allocation | Guest result |
|---|---:|---:|---:|---|
| COMMAND.COM | 27 initial, 16 child | 86.18 ms for child | 128 KiB | Batch result `BART-SHELL-Z` |
| Alley Cat | 6,246 | 86.79 ms | 128 KiB | Title, instructions, game, cat moved right |
| Monkey Island | 94,299 | 103.71 ms | 192 KiB | Reached the dock, selected Open |
| Windows for Workgroups 3.11 | 21 | 87.75 ms | 128 KiB | Program Manager reached, native calls attributable to WIN.COM only |

Calls are differences in cumulative UART counters between handoffs or explicit final refreshes. Wall times include reading and verifying each SD payload. Each file-derived call executes one MOV. All other instructions fell back to the interpreter. No audio measurement was taken on these runs.

On the handoff firmware the regenerated TopBench generation 5 scored 811, 815, 807, 808, 806, 808 and 845, median **808**. The previously optimized Wolf3D generation 4 made **892 flips in 22.123898 s, 40.32 FPS** in plain DOS and **846 flips in 22.125061 s, 38.24 FPS** under EMM386. Both tests used six installed candidates. The latter turn checked guest page mappings 232.50 times/s. The fast EMM386 profile recurred, but the counters do not establish its cause. Both benchmark modules still depend on historical inputs.

For the kernel test we booted a disposable DOS=LOW floppy with unaltered DOS 6.22 system files. The edition-specific MSDOS.SYS slice occupied 24,964 signed bytes and one 64 KiB executable page. Cold activation took 80.16 ms. It made 511 native calls from boot to unload, including 429 in reports between the post-boot batch markers. DIR and VER completed and the batch printed `BART-SHELL-Z`. DOS=HIGH resident execution, device drivers and NE DLLs remain outside this result.

We ejected the floppy and repeated the batch with both DOS modules removed from the catalog. No module activated. The final DIR rows, version and batch result matched. The board finished at the DOS prompt on its original `sbt-wolf.img`, with the floppy ejected. Six modules remain eligible for activation. The kernel slice and alternate TopBench and Wolf3D payloads are staged under filenames starting with `mr`. The two captured crash dumps and UART logs are under `firmware/build/bart-device-zrRue3`. The six device screenshots are in `firmware/build/proof/bart-sd-handoff.png`.
