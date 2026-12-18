---
name: verify-esp386dx
description: Drive the esp386dx 80386 PC emulator on the Mac and prove what the Guest does with frames, screen text and sound. Use when a change to the emulator core, its patches, the BIOS build, the native front end, the Pre-boot screen or the Service interface needs proof, or when a result has to be shown with a proof sheet. Covers the headless front end, the Mac process, and on the Device the Gates that take a HOST and how to flash a test image and put the old one back.
---

# Verify esp386dx

There are two programs under test.

- `esp386dx-native` is the headless front end of the emulator on the Mac. One run is one process. It boots a Guest from disk images, plays a scripted list of key, mouse and media steps, writes frames, and ends by itself. The clock is virtual, so the same command gives the same frames byte for byte.
- The Mac process is the firmware's application built for the Mac. It shows the Pre-boot screen, runs the Guest in real time and serves the Service interface over HTTP. A run starts it, drives it through HTTP calls and stops it.

All commands below run from the repository root.
`drive.sh` is `.claude/skills/verify-esp386dx/drive.sh`.

## What this does not cover

- The firmware on the Device, except what [On the Device](#on-the-device) lists. `firmware/tools/check-build.sh` proves only that it compiles.
- The window front end `firmware/build/native/esp386dx-window`. It opens a window and a sound device for the owner. Do not start it unless the owner asks.
- The pages of the Virtual console in a browser. The Gates drive them with Chrome.

## Launch

```
cd firmware
cmake --workflow --preset check-deps
cmake --workflow --preset native
cmake --build --preset native --target dos-image windows-image alleycat-media sokoban-media winnet-image
tools/idf-run.sh cmake --workflow --preset mac
```

- `check-deps` names every missing tool. A build installs nothing.
- `native` downloads the pinned archives into `~/Library/Caches/esp386dx`, applies the patches, builds the BIOS and the front end, and makes the FreeDOS images.
- The third command installs MS-DOS 6.22 and Windows for Workgroups 3.11 inside the emulator, caches the Disk images and builds the game floppies. It needs the owner's media in `software/`. Without them it fails with `Missing local input`, and only the FreeDOS recipes can run.
- The fourth command builds the Mac process `firmware/build/mac/esp386dx.elf`. It needs ESP-IDF, which `check-deps` names when it is missing.
- Ready means all four exit with 0 and the Doctor prints no `FAIL` line.

Nothing keeps running after Launch, so there is nothing to tear down.

## Doctor

```
.claude/skills/verify-esp386dx/drive.sh doctor
```

It reads only. It exits with 1 when the front end or a BIOS file is missing, when the front end or the Mac process is older than its sources or patches, or when the port for the Mac process is taken.
A `note` line names a Disk image or a Mac process that is not built and counts the processes that run from this build.
Run it first, and again whenever a result looks wrong.

## Drive the headless front end

```
.claude/skills/verify-esp386dx/drive.sh run NAME BASE [front end arguments...]
```

- `NAME` is the run's name, lower case letters, digits and dashes. The run folder is `firmware/build/verify/NAME`. A name that exists is refused.
- `BASE` is `freedos`, `dos`, `windows`, or the path of an image. `drive.sh` copies it to `guest.img` in the run folder and boots the copy. A file of 1,474,560 bytes goes in as the floppy, any other size as the hard disk.
- `drive.sh` runs the front end inside the run folder. Give captures as plain file names and other files as absolute paths.
- `drive.sh` adds `--bios`, `--vga-bios`, the image and `--screenshot final.ppm`. Do not pass these.
- The exit code is 0 when the run ended the way its ending option asked for.

Every front end option takes exactly one value. A step is one trigger followed by one action. Steps run in the order given, and a trigger is watched only after the step before it is done.

| Trigger | Fires when |
|---|---|
| `--after TEXT` | TEXT is anywhere on the text screen. |
| `--after-line TEXT` | One line of the text screen equals TEXT. |
| `--at-ms N` | N milliseconds of Guest time have passed since power on. |

| Action | Effect |
|---|---|
| `--type STRING` | Types STRING. `$'...\r'` ends a line with Enter. `--delay-ms N` right after it waits N ms before the first key. The default is 100. |
| `--key-events 56,62,-62,-56` | Presses and releases keys by Linux key code. A negative code is a release. |
| `--mouse DX,DY,WHEEL,BUTTONS` | Moves the mouse and sets the buttons. Negative DX and DY move left and up. BUTTONS 1 is the left button, 0 releases it. |
| `--hid-keyboard REPORTS` | Sends USB keyboard reports. A report is 16 hex digits, reports are separated by commas, and `*N` after a report sends it N times. `--every-ms N` right after it sets the time between reports. The default is 50. |
| `--hid-mouse REPORTS` | The same for USB mouse reports. |
| `--capture FILE.ppm` | Writes the frame, 720 by 480, and the text screen as `FILE.ppm.txt`. |
| `--change-floppy FILE` | Puts a floppy image in drive A:. `-` takes the disk out. |
| `--change-cdrom FILE` | Changes the disc. `-` takes the disc out. A folder goes in as a disc with the folder's files. Needs `--cdrom` at the start. |
| `--change-cdrom-in-read FILE` | Changes the disc as `--change-cdrom` does, at a named sector of a named READ. `--read START,COUNT,SECTOR` right after it names both and is required: the READ of COUNT sectors from sector START, and the sector the drive holds when the disc changes. The step's trigger arms it, and the steps after it go on while it waits. The run does not pass before the change. |

| Ending | The run passes when |
|---|---|
| `--expect TEXT --timeout S` | All steps ran and TEXT is on the text screen within S Guest seconds. `--expect-line` wants a whole line. `--absent TEXT` also wants TEXT gone. |
| `--run-for S` | All steps ran and the Guest is still running after S Guest seconds. |

| Machine option | Meaning |
|---|---|
| `--floppy FILE`, `--disk FILE`, `--cdrom FILE` | A second medium beside the one `drive.sh` gives. `--cdrom` also takes a folder. |
| `--speed default`, `16mhz`, `33mhz`, `40mhz` | The Clock of the Guest. |
| `--fpu on`, `off` | The Processor with or without a 387. The default is without. |
| `--network peer --pcap FILE` | Puts a simulated peer on the Guest's network card and records the wire. |
| `--slice-us N` | The length of one time slice of the Machine. The network recipe pins it. |
| `--boot disk` | Boot from the hard disk although a floppy is in the drive. |
| `--keyboard de` | Make `--type` send the keys of the German layout. Both Guests of the owner use it. |
| `--wav FILE` | Record the Guest's sound. |
| `--sound none`, `adlib`, `sbpro`, `sb16` | The sound card of the Guest. The default is `sb16`. For `sbpro` set `BLASTER=A220 I5 D1 T4` in the Guest. |
| `--key-after TEXT --scan-codes 49,28` | One extra trigger outside the step order. The FreeDOS recipes use it to answer a prompt. |

Key codes in use: 1 Esc, 15 Tab, 28 Enter, 29 Ctrl, 42 Shift, 56 Alt, 57 Space, 59 to 68 F1 to F10, 103 Up, 105 Left, 106 Right, 108 Down. Letters follow the US rows: 16 is q, 30 is a, 44 is z.

A smoke run that needs none of the owner's media:

```
.claude/skills/verify-esp386dx/drive.sh run smoke freedos \
  --key-after 'Do you want to proceed [Y,N]?' --scan-codes 49,28 \
  --expect 'A:\>' --timeout 60
```

It ends with a line that starts with `MATCH: A:\>` and with `verify-smoke passed`.

## Drive the Mac process

```
.claude/skills/verify-esp386dx/drive.sh mac NAME BASE preboot|running COMMAND [ARGUMENTS...]
```

- `NAME` and `BASE` mean the same as for `run`. The copy `guest.img` goes in as the hard disk, or as the floppy when it has the size of one.
- `drive.sh` starts the Mac process with the run folder's `storage` folder and `settings` file, on a free port.
- With `preboot` the COMMAND starts while the Pre-boot screen counts down. With `running`, `drive.sh` first presses Tab and Enter there and waits until the Guest runs.
- COMMAND runs inside the run folder. Save what the proof needs as files there.
- `drive.sh` stops the Mac process when COMMAND ends. The exit code is 0 when COMMAND ended with 0 and the Mac process ended cleanly.

COMMAND is most often `bash -c '...'` that begins with `. "$MAC_API"`. That gives these functions.

| Function | Effect |
|---|---|
| `api METHOD PATH [curl arguments...]` | Calls `/api/v1/PATH` of the Service interface and prints the answer. |
| `keys 47,-47,28,-28` | Presses and releases keys by Linux key code. |
| `await PATH TEXT` | Waits up to 60 seconds until the answer of `GET PATH` holds TEXT. `await_line` wants a whole line. |

| Path | Gives or does |
|---|---|
| `GET status` | The state of the Guest as JSON: `state` is `preboot` or `running`, with `speed`, `fpu`, `counting` and `clock`, the Guest clocks since the Guest started. |
| `GET screen.txt`, `GET screen.jpg` | The Guest's screen as text and as a picture. |
| `POST input/keys?codes=...`, `POST input/mouse?dx=..&dy=..&buttons=..` | Keys and mouse for the Guest. |
| `GET files?path=/`, `GET` and `PUT files/content?path=/NAME` | The files on the storage. |
| `POST guest/reset` | Resets the Guest. |

The recipes for each feature are in [features/README.md](features/README.md). Read it before driving.

## Gates

The Gates are the regression checks. Run in `firmware`, `cmake --workflow --preset gates` builds what changed and runs all of them side by side. Each feature file names the Gate that covers the same feature with longer runs, by its script `firmware/tools/check-NAME.sh`. Run that Gate before you write a new drive:

```bash
cmake --workflow --preset native
ctest --preset gates -R '^NAME$'
```

Do not call a `check-NAME.sh` script directly. It builds nothing, so it can pass on an old binary. The exception is a Gate with a HOST, because `ctest` passes none. Build first, then call it.

A Gate writes into a fixed folder and makes the built Guest images read-only while it runs. Do not run the Gates twice at once, and do not run them while a drive runs.

In a sandbox that cannot start a browser, list processes or mount a disk image, only the Gates of the headless front end can be judged. Report the others as not run, not as failed.

## On the Device

These Gates take the address of the Device. They reset the Guest and leave drive A: empty. `check-capture.sh` and `check-sync.sh` refuse to run while drive A: is in use.

| Gate | Claim |
|---|---|
| `check-perf.sh --speed 16mhz HOST` | The clock rate, see [features/device-performance.md](features/device-performance.md). |
| `check-capture.sh [--line-out INPUT] HOST` | The recorded Guest sound is complete and in time. |
| `check-sync.sh HOST` | Each refresh shows one picture while the Guest sound continues. |

A Gate with a HOST tests the image that is on the Device. To test a change, flash it:

1. Ask the owner for each flash. One yes covers one flash and the restore after it.
2. Ask the other sessions whether one uses the board, and wait for its answer. Get the path of the image that is on it.
3. Compare two files with the flash: `firmware/tools/idf-run.sh esptool verify-flash 0x8000 BUILD/partition_table/partition-table.bin 0x90000 OLD_IMAGE`. `BUILD` is the build folder of the test image. This restarts the Device. Stop when one differs: without the same partition table the test image may not start, and without the old image you cannot put it back.
4. Write only the application, `esptool write-flash 0x90000 FILE`. This keeps the settings on the Device. Wait until `GET status` answers.
5. Run the check.
6. Write the old image back, verify it, and check that `GET status` shows the disk, the drive and the Clock as before. Tell the other sessions.

## Evidence

A run leaves these. `drive.sh` prints the run folder as `Run:` and the proof sheet as `Proof:`.

- `firmware/build/verify/NAME/guest.log` holds each captured text screen, the `MATCH`, `FAIL no match` or `RUN completed` line, the `Speaker:` counters and the `Guest CPU:` and `Guest paging:` lines.
- `firmware/build/verify/NAME/*.ppm` and `*.ppm.txt` are the frames and their text screens. `final.ppm` is the last frame.
- `firmware/build/proof/verify-NAME.png` is the proof sheet. It tiles the run's frames in the order they were captured.
- A `drive.sh mac` run leaves `device.log`, the `storage` folder, the `settings` file and the files COMMAND saved, all in the run folder. It has no proof sheet. Its picture proof is a `screen.jpg` that COMMAND saved.

Proof standards:

- Reach the behaviour the way a user does, with keys, mouse and media. Do not write into the Disk image from the Mac to set up the state you then assert.
- Capture the state before the action and the state after it.
- Assert the output itself. In text modes that is a line of the text screen. In graphics modes it is what the frame shows: the video mode, and named areas with their colours. In a recording it is what can be heard: presence, gaps, pitch and length. "It started" proves nothing.
- A change on the disk counts only after a second run that boots the first run's `guest.img` and shows it. Pass that path as `BASE`.
- Report a result with its `Proof:` path, or with the saved picture of a `drive.sh mac` run. Open it and look at it before you report.
- State the claim first and assert only that. Do not compare an image or a recording with a hash or a stored copy. See `docs/adr/0008-proofs-assert-claims-not-hashes.md`.
- A claim that fails is a finding. Do not loosen it to make a run pass.

## Cleanup

```
.claude/skills/verify-esp386dx/drive.sh clean
```

It deletes the `guest.img` copies under `firmware/build/verify` and nothing else. Logs, frames and proof sheets stay.
`cmake -P firmware/tools/clean.cmake` deletes all of `firmware/build`, the evidence included. It is not a cleanup step.

The owner's media in `software/` and every image made from them are proprietary. They stay under `firmware/build`, which git ignores. Never upload them or paste their contents into a request to an outside service.
