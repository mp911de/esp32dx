# esp386dx verification map

This folder is the maintained source for verifying what a user of the emulator sees. Read this index before driving, then use the matching feature file as the recipe.

## Baseline preconditions

- Launch has run as `SKILL.md` describes, and `drive.sh doctor` prints no `FAIL` line.
- `dos/msdos622.img` and `windows/wfw311.img` show as `ok` in the Doctor for every recipe that names the base `dos` or `windows`.
- A run name can be used once. When a recipe's name exists under `firmware/build/verify`, add an ending such as `-2` to the name and to every path in the recipe that holds it.
- A recipe with `drive.sh mac` needs the Mac process. The Doctor says whether it is built and current.
- `B` holds the absolute path of the native build: `B="$PWD/firmware/build/native"`, set at the repository root.

## Driving conventions

- Run every recipe from the repository root through `.claude/skills/verify-esp386dx/drive.sh run` or `drive.sh mac`.
- Treat every command as literal. Keep quoted text, `$'...'` strings and timings unchanged.
- Each recipe starts from a fresh copy of its base image. Nothing carries over from another run.
- In a text mode, trigger on screen text with `--after` or `--after-line`. In a graphics mode there is no text screen, so trigger with `--at-ms`.
- A time given with `--at-ms` is valid only for the same base image and the same earlier steps. Changing a typed string moves everything after it.
- Do not remove proof during cleanup.

## Proof and skip reporting

- A recipe is proven when `drive.sh` prints `verify-NAME passed` and every assertion listed in the recipe holds.
- Text proof is a line in a `*.ppm.txt` file or in `guest.log`. For a `drive.sh mac` run it is a line in a file the recipe saved from the Service interface.
- Graphics proof is a frame that shows what the recipe claims.
- Sound proof is the `Speaker:` line and what the recorded WAV contains.
- Record the run name and the `Proof:` path with every result.
- Report a recipe that cannot run with the command tried and the precondition that was not met. A missing file in `software/` is such a precondition.
- Do not report a skipped recipe as verified through a different one.

## Feature entry contract

Each feature file starts with an H1 title and one paragraph that says what the user sees. It then has exactly four H2 sections in this order.

1. `Sub-features` lists short IDs with one line each.
2. `How to get to it (user POV)` lists every way a user reaches the feature.
3. `Driving it with drive.sh` starts with `Preconditions:` and pairs each user action with an exact command and the result to observe.
4. `Gotchas` lists traps that waste or spoil a run.

Keep implementation details out of the map.

## Features

- [MS-DOS](./ms-dos.md) covers booting MS-DOS 6.22 from the hard disk, commands, the German keyboard and memory.
- [Windows](./windows.md) covers starting Windows for Workgroups 3.11, the mouse and the Datei menu.
- [Alley Cat](./alley-cat.md) covers starting the game, CGA graphics, keys and PC speaker sound.
- [Soko-Ban](./soko-ban.md) covers starting the game, the lobby, level 1 and pushing a crate.
- [Media change](./media-change.md) covers changing and taking out a floppy and a CD-ROM while the Guest runs.
- [Guest network](./guest-network.md) covers the DHCP lease and the ping to 1.1.1.1 from Windows.
- [Pre-boot screen](./pre-boot-screen.md) covers the countdown, the choice of Processor and Clock and the start of the Guest.
- [Service interface](./service-interface.md) covers the status, the screen, keys, files and the Guest reset over HTTP.
- [Device performance](./device-performance.md) covers TopBench from `perf.img` and the clock rate of the Guest, on the Mac process and on the Device.

## Not mapped yet

Each of these has a Gate under `firmware/tools`. Run the Gate.

- Maniac Mansion: `check-maniac.sh`.
- Monkey Island: `check-monkey.sh`.
- The chat program on Windows 3.11: `check-claude.sh`.
- Recorded Guest sound on the SD card: `check-capture.sh`. With `--line-out INPUT HOST` it compares the line-out of a Device with the captures.
- `check-sync.sh` verifies one picture per request while sound continues. Supply a HOST on a Device. `native/camera-check.py VIDEO` checks the panel and the line-out from a film.
- For Sound Blaster and AdLib playback, run `firmware/tools/check-sound.sh` from the repository root. It boots sound probes in the headless front end, checks recorded samples, and checks guest DMA completion with audible playback at 80% and 95% guest speed.
- Video modes and the placement on the panel and on HDMI: `check-display.sh`.
- The Exchange disc under MS-DOS: `check-exchange.sh`.
- The Disk image view: `check-diskview.sh` and `check-desktop.sh`.
- The pages of the Virtual console in a browser, with the Wi-Fi setup and the File explorer: `check-service.sh`, `check-desktop.sh` and `check-startup.sh`. They need Chrome.

Only the Device can show these: the panel and HDMI, real USB and Bluetooth devices, the Wi-Fi radio, the Ethernet socket, the SD card and the user LED.
