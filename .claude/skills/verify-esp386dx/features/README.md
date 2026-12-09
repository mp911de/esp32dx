# esp386dx verification map

This folder is the maintained source for verifying what a user of the emulator sees. Read this index before driving, then use the matching feature file as the recipe.

## Baseline preconditions

- Launch has run as `SKILL.md` describes, and `drive.sh doctor` prints no `FAIL` line.
- `dos/msdos622.img` and `windows/wfw311.img` show as `ok` in the Doctor for every recipe that names the base `dos` or `windows`.
- Each recipe uses a run name that does not exist yet under `firmware/build/verify`.
- `B` holds the absolute path of the native build: `B="$PWD/firmware/build/native"`, set at the repository root.

## Driving conventions

- Run every recipe from the repository root through `.claude/skills/verify-esp386dx/drive.sh run`.
- Treat every command as literal. Keep quoted text, `$'...'` strings and timings unchanged.
- Each recipe starts from a fresh copy of its base image. Nothing carries over from another run.
- In a text mode, trigger on screen text with `--after` or `--after-line`. In a graphics mode there is no text screen, so trigger with `--at-ms`.
- A time given with `--at-ms` is valid only for the same base image and the same earlier steps. Changing a typed string moves everything after it.
- Do not remove proof during cleanup.

## Proof and skip reporting

- A recipe is proven when `drive.sh` prints `verify-NAME passed` and every assertion listed in the recipe holds.
- Text proof is a line in a `*.ppm.txt` file or in `guest.log`.
- Graphics proof is a frame that matches its pinned hash. The recipes give the `shasum` command.
- Sound proof is the `Speaker:` line and the recorded WAV.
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
- [Media change](./media-change.md) covers changing a floppy and a CD-ROM while the Guest runs.

## Not mapped yet

- Soko-Ban, because the owner has not supplied it.
- The Guest network and the ping from Windows, because the native build has no packet backend.
- Everything on the Device: display, USB input, storage, Wi-Fi setup and the Service interface.
