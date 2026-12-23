# esp386dx verification map

This folder is the maintained source for verifying what a user of the emulator sees. Read this index before driving, then use the matching feature file as the recipe.

## Baseline preconditions

- The firmware under test is on the Device, as [SKILL.md](../SKILL.md) describes.
- `edx status` answers.
- The Disk image and media that a recipe names are on the SD card.

## Driving conventions

- Drive the Device with `edx`.
- In a text mode, wait on screen text. In a graphics mode there is no text screen, so wait on the picture.
- Do not remove proof during cleanup.

## Proof and skip reporting

- A recipe is proven when every assertion listed in the recipe holds.
- Text proof is a saved `edx kvm text`. Graphics proof is a screenshot that shows what the recipe claims.
- Report a recipe that cannot run with the command tried and the precondition that was not met.
- Do not report a skipped recipe as verified through a different one.

## Feature entry contract

Each feature file starts with an H1 title and one paragraph that says what the user sees. It then has exactly four H2 sections in this order.

1. `Sub-features` lists short IDs with one line each.
2. `How to get to it (user POV)` lists every way a user reaches the feature.
3. `Driving it on the Device` starts with `Preconditions:` and pairs each user action with the result to observe.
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
- [Device performance](./device-performance.md) covers TopBench from `perf.img` and the clock rate of the Guest.

## Not mapped yet

Maniac Mansion, Monkey Island, the chat program on Windows 3.11, recorded and played Guest sound, video modes, the Disk image view and the pages of the Virtual console have no recipe. Drive them on the Device with `edx` and a browser.

Some things need a person at the Device: the panel and HDMI, real USB and Bluetooth devices, the Wi-Fi radio, the Ethernet socket, the SD card and the user LED.
