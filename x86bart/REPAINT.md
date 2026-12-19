# Plan: no repaint when the Guest has not touched the screen

Plan with a Mac prototype, product unchanged. Work starts on Mark's go. Labels: (m) measured on the Mac, (d) measured on the device, one run, (i) inferred, (g) guess.

## Root cause

A still screen is repainted because `video_retrace` (`firmware/components/machine/video.c:4`) sets `redraw_pending` at every retrace, and `machine_draw` (`video.c:33`) then calls `vga_refresh` without asking whether anything changed.
In 16 colours `vga_graphic_refresh` (tiny386 `vga.c:1485` to `1495`) compares each word with `s->seen`. At 640x480 that reads 2 x 153,600 bytes.

| Windows start, Mac, 12.7 Guest s | Repaints |
|---|---|
| All, without the captures of the Mac front end | 621 (m) |
| 16 colours | 583, of which 31 changed the picture (m) |
| 16 colours with the new mark | 42 (m) |

Correction: the earlier 1,394 repaints include about 780 forced captures of `native/main.c:120`. The device has no such captures.

## Decision

One flag for video memory, plus a compare of about 830 bytes of registers and palette. `vga_take_change` returns and clears both.

| Choice | Cost per Guest write | Still screen | Cursor or small window moves |
|---|---|---|---|
| **One flag** | One byte store, 0.13 ns more on 1.97 ns (m). None on the quick paths of 0028 and 0033 | No work | Full compare, as today |
| 4 KB page | Address shift and store, also on every quick path | No work | Compares only marked pages. Gains at most 0.3 s more in the Windows start (i) |
| Scan line | Address to line through start, pitch, CGA banks and split | No work | Least drawing, most code |

The flag alone meets the goal. Add pages only if unit 4 still shows more than 1.0 s of drawing.
The idea is from VirtualBox and QEMU, none of their code is used.

## What changes the picture

| Source | How it is seen |
|---|---|
| CRTC start, pitch, size, split, preset row, text cursor | Compare of CR00 to CR18 |
| Palette, attribute registers, plane mask, panning, PEL mask, blank bit | Compare |
| SR1, SR3, GR5 bits 5 and 6, GR6 bit 0, port 3D8 | Compare. Write mode, map mask and bit mask are left out, they change no picture |
| VBE on, off, size, depth, offset, DAC width, memory clear | `vbe_update_vgaregs` marks with `clear_due`. The enable register is compared |
| Cursor blink and blinking characters | Due when `cursor_blink_time` has passed in text mode |
| Reset | `machine_boot` clears video memory directly (`machine.c:181`). It sets `full_update` to 2 in every case, not only with `hold_reset` |
| Pre-boot screen | Draws on the same canvas. The Guest returns only through `machine_boot`, so the line above covers it |
| Splash, failure and storage-lost screens | Run before the Guest, or after it has stopped drawing |
| Rotation, display resume, level bar, screenshot, remote desktop, key lights | Read the published canvas, need no repaint. The screen text reader reads video memory |

## What writes video memory

| Path | Mark |
|---|---|
| `vga_mem_write`, `16`, `32`, `_string`: all modes, latches, string writes, REP in `fast/`, BIOS, disk reads by port | At entry of each function |
| Linear VBE memory in `pc.c` `iomem_write8`, `16`, `32`, `_string` | `vga_touch`. These never reach `vga.c` |
| DMA (`i8257.c:483`) | None. It writes Guest RAM only and never reaches the screen, as today |
| x86bart 0027 | Changes drawing only |
| x86bart 0028 and 0033, quick stores in `fast.h` | Quick path is off while the flag is clear. The first write takes `vga_mem_write`, which marks and turns it on |
| x86bart 0034, `vga_text_window` | Marks when it hands out a pointer for writing. The caller copies at once (`aot_run.h:230`) |

## Concurrency

The Guest task writes, marks, clears and draws, one after the other (`guest.c`, `cpu-clock.c:186`). The display task and the service only read the canvas under the framebuffer lease.
So a plain bool is enough. It is cleared before video memory is read, so a later write marks again.
If a reader holds the canvas, `machine_draw` keeps the change in `machine->video.changed` and tries again.

## Prototype results (m)

Folder `firmware/build/bart-lefull/dirty`. Missed means changed but not marked. The oracle is the old repaint and a clean second drawing.

| Scenario | Repaints today | With flag | Missed | Wasted |
|---|---|---|---|---|
| Windows start and idle, 16 colours | 2,342 | 42 | 0 | 11 |
| DOS prompt, blinking cursor | 2,929 | 428 | 0 | 1 |
| Alley Cat, CGA | 2,929 | 1,221 | 0 | 11 |
| Wolf3D, page flips, 256 colours | 3,012 | 2,942 | 0 | 1,995 |
| Own probe, linear VBE memory | 972 | 41 | 0 | 0 |
| Random registers and writes, 2 x 60,000 steps | 120,000 | 84,552 | 0 | 37,800 |

The last row adds up the trees with and without the x86bart patches. Removing any one of the 19 marks and compares makes the random test fail.
A naive flag without the quick-path rule missed 8 repaints in Windows and 1 in Wolf3D. Without the marks in `pc.c` the VBE probe failed.

## Units

Order: 1, 2, 3, 4. Unit 2 needs 1. Unit 3 needs 1 and must land with it, or the x86bart firmware does not configure. Unit 4 needs 2 and 3.

### 1. vga: tell when the picture may have changed
- [ ] Files: `firmware/patches/tiny386/0031-vga-tell-when-the-picture-may-have-changed.patch` (next free number), new `firmware/native/vga-change-test.c`, `firmware/native/CMakeLists.txt`, `firmware/tools/check-picture.sh`.
- [ ] Change: `candidate.diff` in mail format with `Gate: check-picture.sh`. 55 lines. The test is `fuzz.c`.
- [ ] Unit: 60,000 random steps, 0 missed. Remove one mark by hand while building the test and see it fail. No build keeps that variant.
- [ ] Live: `check-cpu.sh`, `check-machine.sh` and `check-display.sh` pass.
- [ ] Perf: `check-perf.sh`, base first. Fails if a figure is more than 1% worse.

### 2. machine: repaint only after a change
- [ ] Files: `firmware/components/machine/video.c`, `machine.c`, `machine-internal.h`, `firmware/native/picture-machine.c`.
- [ ] Change: ask `vga_take_change` before `framebuffer_draw_begin`. With no change, clear `redraw_pending`, set `drawn_us` as today and publish nothing.
- [ ] Unit: in `picture-machine free`, a still graphics mode gets 0 new pictures in one Guest second, a text mode at most 8. This fails on the base, about 49. The whole probe drew 155 pictures before and 19 after, with the same Guest digest (m).
- [ ] Live: Windows start, DOS prompt, Alley Cat, Monkey Island. Screen and pointer follow input. Proof sheets from `check-windows.sh`, `check-dos.sh`, `check-alleycat.sh`, `check-monkey.sh`.
- [ ] Perf: 16-colour repaints in the Mac Windows start, base 583. Fails above 60.
- [ ] Mark looks at the live result before it lands. The first picture after a change comes no later than today.

### 3. x86bart: keep the quick paths honest
- [ ] Files: `x86bart/firmware-patches/0027` to `0037` and `0048`, `prepare.cmake`, documents that name the numbers.
- [ ] Change: renumber the overlays from 0040. Today 0027 and 0028 sort before 0031 and shift its lines, and the build allows no offset. Rebase 0027, 0028, 0030 and 0034. Put the flag into `vga_quick_update` and `vga_text_window`.
- [ ] Unit: the random test of unit 1 on the prepared tree, 0 missed. Without the rule it fails.
- [ ] Live: Windows start and Wolf3D turning on the Mac. Same final picture as unit 2.
- [ ] Perf: Wolf3D frames on the Mac, base first. Fails if more than 1% lower.

### 4. Device measurement, needs Mark's approval for build and flash
- [ ] Files: none kept. Unit: three Windows starts before and three after, draw time per 100 ms bin.
- [ ] Live: watch start, pointer, DOS box, reset from the Pre-boot screen, HDMI replug. No stale picture, no panic.
- [ ] Perf: base 3.3 s of 23.1 s (d). Fails above 1.0 s of drawing. Expected 0.3 to 0.7 s (i).

## Risks

- A new write path without a mark gives a stale picture and no error. The random test catches it inside `vga.c`. The VBE probe `lfb.asm` catches it in `pc.c`, add it to unit 1.
- A program that draws all the time, such as Wolf3D, gains nothing.
- Already today a code page change leaves old glyphs on screen until the text changes. The flag neither fixes nor worsens it.

## Not proven

- Device saving: 2.6 to 3.0 s (i). Most bins hold 3 or 4 repaints of about 4 ms (d), and 93% of the 16-colour repaints are not marked (m).
- Effect on the Guest through the shared L2 cache, and less display conversion. Both would add to the saving (g).
- The reset hole was found by reading. The test without that line missed nothing.
- Translated Windows modules were not run with the flag. Only their video calls were.
