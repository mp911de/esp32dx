# Windows startup timing and per-file translations

## Device, 2026-12-18

`win` to the finished desktop, guest disk `baseline.img` of 512 MB, screen polled about once a second. One run per image.

| Image | Time |
|---|---|
| Firmware that was on the board, with the BART runtime and modules | 45.3 s |
| Plain firmware with the probe | 25.1 s |
| The same with patch 0038 | 22.2 s |
| The same with the sample capture | 23.1 s |

With 0038, reads fell from 4,476 to 177 and disk time from 2.3 to 0.4 s. A read of one sector takes 353 us at the median, one of 26 sectors 1.9 ms.

The first two images differ in more than the BART runtime. At an idle DOS prompt with `sbt-wolf.img` the first ran about 1.05 M interpreted instructions per second with 270,000 failed module lookups per second, against 3.5 M right after reset. An image with the runtime and no modules would separate the causes.

| Part of 23.1 s in the capture | Time | Steps |
|---|---|---|
| Win16 | 4.2 s | 13.6 M |
| VMM | 3.2 s | 8.4 M |
| DOS kernel in the HMA | 2.6 s | 8.0 M |
| Other V86 code and BIOS | 4.6 s | 40.9 M |
| Other VxDs and EMM386 | 2.0 s | 7.7 M |
| Outside the guest CPU | About 6.6 s | Screen drawing about 3 s on the same core, the rest slice overhead, probe and other tasks |

- The guest gets about 4.8 M steps per second, 76 host cycles per step. No single block of 256 bytes holds more than about a tenth of most phases.
- Seconds 5 to 8 hold 1.8 s of the DOS kernel walking FAT entries, very likely to count free clusters.
- The internal L2 cache is set to 128 KB. 256 KB is possible and not measured.

## Mac

Measured on 2026-12-18 with `wfw311.img`, a smaller and simpler guest disk, without translation and with a disk that answers at once.

### Budget

| Part of `win` to idle | Measured | Meaning on the Device |
|---|---|---|
| Guest time | About 1.8 s at 58 M clocks per second | Upper bound for waits on guest timers |
| Instructions | 49.9 M: 25.2 real mode, 12.3 ring 0, 7.2 V86, 5.3 Win16 | CPU cost, unknown until measured |
| Hot code | 97 blocks of 256 bytes hold 95% | Few blocks are worth translating |
| Disk | 4,473 reads of one sector for 191 guest requests, 2.3 MB | One SD command per sector with the CPU stopped |
| After startup | Idle loop in VMM, V86 and the BIOS, never `HLT` | The CPU is always busy. Most steps of the 36 s comparison are this loop |

TopBench repeats a few hot loops, so translation speeds up nearly all of it. Windows startup runs varied code once and reads the disk.

The one-sector reads come from upstream `ide.c`. None of our patches cause them. [0032](../firmware/patches/tiny386/0032-ide-read-a-request-at-once.patch) reads a request at once: 5,740 reads became 407 over a 36 s run, with identical RAM, screen and disk image.

Still to challenge on the Device: each patch that touches `fast/` and the clock, by startup time with and without it.

## One translation per guest file

- `VTD.386` maps to `VTD.386.bart`. The full name stays, so `SETUP.EXE` and `SETUP.DLL` do not collide.
- The folder tree on the SD card mirrors the guest disk.
- A `.bart` file holds a signed index of objects, identity bytes and guest pages, then one block of native code per 4 KB guest page.
- The Device reads the index when the guest file loads and a block when its page first runs.

| WfW startup, 32-bit drivers | Size |
|---|---|
| All 48 files | 12.91 MB |
| The 11 files that ran | 4.03 MB |
| The 110 guest pages that ran | About 2.95 MB, estimated from average block size |
| Load slot | 3 MB |

`WIN386.EXE` alone needs 3.18 MB, so whole-file loading does not fit and paging is required. Blocks must run at any slot address and need a signature or hash each. The old block stays valid until no code runs in it.
