---
name: verify-esp386dx
description: Drive the esp386dx 80386 PC emulator on the Mac and prove what the Guest does with frames, screen text and sound. Use when a change to the emulator core, its patches, the BIOS build or the native front end needs proof, or when a result has to be shown with a proof sheet. Covers the headless native build only, not the firmware on the Device.
---

# Verify esp386dx

The app under test is `esp386dx-native`, the headless front end of the emulator on the Mac.
One run is one process. It boots a Guest from disk images, plays a scripted list of key, mouse and media steps, writes frames, and ends by itself.
The clock is virtual, so the same command gives the same frames byte for byte.

All commands below run from the repository root.
`drive.sh` is `.claude/skills/verify-esp386dx/drive.sh`.

## What this does not cover

- The firmware on the Device. `firmware/tools/check-build.sh` proves only that it compiles.
- The window front end `firmware/build/native/esp386dx-window`. It opens a window and a sound device for the owner. Do not start it unless the owner asks.
- Soko-Ban and the Guest network. Neither is built yet.

## Launch

```
cd firmware
cmake --workflow --preset check-deps
cmake --workflow --preset native
cmake --build --preset native --target dos-image windows-image alleycat-media
```

- `check-deps` names every missing tool. A build installs nothing.
- `native` downloads the pinned archives into `~/Library/Caches/esp386dx`, applies the patches, builds the BIOS and the front end, and makes the FreeDOS images.
- The third command installs MS-DOS 6.22 and Windows for Workgroups 3.11 inside the emulator and caches the two Disk images. It needs the owner's media in `software/`. Without them it fails with `Missing local input`, and only the FreeDOS recipes can run.
- From an empty cache the three commands take about two minutes. Afterwards each takes about a second.
- Ready means all three exit with 0 and the Doctor prints no `FAIL` line.

Nothing keeps running after Launch, so there is nothing to tear down.

## Doctor

```
.claude/skills/verify-esp386dx/drive.sh doctor
```

It reads only. It exits with 1 when the front end or a BIOS file is missing, when the front end is older than its sources or patches, or when the tree is a control build that `check-patches.sh` left without one patch.
A `note` line names a Disk image that is not built and counts the front end processes that run from this build.
Run it first, and again whenever a result looks wrong.

## Drive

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
| `--capture FILE.ppm` | Writes the frame, 720 by 480, and the text screen as `FILE.ppm.txt`. |
| `--change-floppy FILE` | Puts a floppy image in drive A:. `-` takes the disk out. |
| `--change-cdrom FILE` | Changes the disc. Needs `--cdrom FILE` at the start. |

| Ending | The run passes when |
|---|---|
| `--expect TEXT --timeout S` | All steps ran and TEXT is on the text screen within S Guest seconds. `--expect-line` wants a whole line. `--absent TEXT` also wants TEXT gone. |
| `--run-for S` | All steps ran and the Guest is still running after S Guest seconds. |

| Machine option | Meaning |
|---|---|
| `--floppy FILE`, `--disk FILE`, `--cdrom FILE` | A second medium beside the one `drive.sh` gives. |
| `--boot disk` | Boot from the hard disk although a floppy is in the drive. |
| `--keyboard de` | Make `--type` send the keys of the German layout. Both Guests of the owner use it. |
| `--wav FILE` | Record the Guest's sound. |
| `--key-after TEXT --scan-codes 49,28` | One extra trigger outside the step order. The FreeDOS recipes use it to answer a prompt. |

Key codes in use: 1 Esc, 15 Tab, 28 Enter, 29 Ctrl, 42 Shift, 56 Alt, 57 Space, 59 to 68 F1 to F10, 103 Up, 105 Left, 106 Right, 108 Down. Letters follow the US rows: 16 is q, 30 is a, 44 is z.

A smoke run that needs none of the owner's media:

```
.claude/skills/verify-esp386dx/drive.sh run smoke freedos \
  --key-after 'Do you want to proceed [Y,N]?' --scan-codes 49,28 \
  --expect 'A:\>' --timeout 60
```

It ends with `MATCH: A:\> (17.630208 Guest seconds)` and `verify-smoke passed`.

The recipes for each feature are in [features/README.md](features/README.md). Read it before driving.

## Gates

The Gates under `firmware/tools` are the regression checks. Run the matching Gate before you write a new drive.

| Gate | Proves |
|---|---|
| `check-host.sh` | The lints and the document paths. |
| `check-native.sh` | FreeDOS boots to `A:\>`, and the device checks of patches 0002 to 0004. |
| `check-cpu.sh` | The CPU test suite stays in its pinned, known failing state. |
| `check-cdrom.sh` | A disc change under FreeDOS and under MS-DOS with MSCDEX. |
| `check-dos.sh` | MS-DOS 6.22 installs and runs, with HIMEM and EMM386. |
| `check-alleycat.sh` | Alley Cat starts, moves and sounds, with pinned frames and a pinned recording. |
| `check-windows.sh` | Windows for Workgroups 3.11 installs, runs programs and a DOS box, and exits clean. |
| `check-build.sh` | The three firmware presets compile. |
| `check-patches.sh` | The Gates that the patches name fail in one build without any patch. With `--each`, each patch's Gate fails without that one patch. |

A Gate writes into a fixed folder. Do not run the same Gate twice at once, and do not run a Gate while a drive runs, because a Gate rebuilds the front end.

## Evidence

A run leaves these. `drive.sh` prints the run folder as `Run:` and the proof sheet as `Proof:`.

- `firmware/build/verify/NAME/guest.log` holds each captured text screen, the `MATCH`, `FAIL no match` or `RUN completed` line, the `Speaker:` counters and the `Guest CPU:` and `Guest paging:` lines.
- `firmware/build/verify/NAME/*.ppm` and `*.ppm.txt` are the frames and their text screens. `final.ppm` is the last frame.
- `firmware/build/proof/verify-NAME.png` is the proof sheet. It tiles the run's frames in the order they were captured.

Proof standards:

- Reach the behaviour the way a user does, with keys, mouse and media. Do not write into the Disk image from the Mac to set up the state you then assert.
- Capture the state before the action and the state after it.
- Assert the output itself. In text modes that is a line of the text screen. In graphics modes it is a frame that matches its pinned hash in `firmware/native/*.sha256`, or a recorded WAV. "It started" proves nothing.
- A change on the disk counts only after a second run that boots the first run's `guest.img` and shows it. Pass that path as `BASE`.
- Report a result with its `Proof:` path. Open the sheet and look at it before you report.
- A frame that differs from its pin is a finding. Do not update a pin to make a run pass.

## Cleanup

```
.claude/skills/verify-esp386dx/drive.sh clean
```

It deletes the `guest.img` copies under `firmware/build/verify` and nothing else. Logs, frames and proof sheets stay.
`cmake -P firmware/tools/clean.cmake` deletes all of `firmware/build`, the evidence included. It is not a cleanup step.

The owner's media in `software/` and every image made from them are proprietary. They stay under `firmware/build`, which git ignores. Never upload them or paste their contents into a request to an outside service.

## Helpers

`drive.sh` is the only helper. Its three commands are `doctor`, `run` and `clean`, shown above. `firmware/tools/gate-proof.py` makes the proof sheet, and `drive.sh run` calls it.
