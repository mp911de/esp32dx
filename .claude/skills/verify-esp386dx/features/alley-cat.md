# Alley Cat

The Guest runs the game Alley Cat from the MS-DOS prompt in four colour CGA graphics. The title tune plays on the PC speaker, the keyboard starts a game, and the arrow keys move the cat and make it jump.

## Sub-features

- `cat-title` shows the title screen.
- `cat-start` starts a game with the keyboard.
- `cat-move` moves the cat to the right and back to the left with the arrow keys.
- `cat-jump` makes the cat jump with the up arrow key.
- `cat-graphics` runs in BIOS mode 04 with four colours.
- `cat-sound` drives the PC speaker and records it.

## How to get to it (user POV)

- Put the floppy with `CAT.EXE` in drive A:, copy the file to C: and type `cat`.
- Press Space on the title screen, answer the two questions with `n` and `k`, and press Space again.
- Hold the right arrow key, then the left one, then the up one.

## Driving it on the Device

Preconditions:

- The SD card holds the game floppy. `edx storage list` shows it.
- The attached Disk image has MS-DOS 6.22.

- **Make a folder.** Ask the owner first, because this changes the Disk image. Type `dir c:\cattest`. Continue only when DOS does not find it, else use another name. Check that `edx status` shows the same attached disk before you write and before you delete. Type `md c:\cattest`.
- **Start the game.** Mount the floppy and type `copy a:\cat.exe c:\cattest`. Continue only when DOS reports one copied file. Type `cd \cattest` and `c:\cattest\cat`. A screenshot shows the title screen.
- **Begin a game.** Press Space, type `n`, type `k`, press Space. A screenshot shows the alley with the cat.
- **Move.** Hold the right arrow and take a screenshot: the cat is further right than before. Hold the left arrow and take a screenshot: the cat is further left again.
- **Jump.** Hold the up arrow and take a screenshot: the cat is on the fence.
- **Restore.** Run `edx floppy eject` and `edx reset`, then type `del c:\cattest\cat.exe` and `rd c:\cattest`.
- **Sound.** `cat-sound` passes only with a recording of the line-out in which the title tune is audible. Without one, report it as not run.
- **Graphics mode.** The Device does not report the BIOS mode or the number of colours. Report `cat-graphics` as not run.

## Gotchas

- Set `"layout": "de"` in an `edx kvm script`, because the Guest loads the German layout.
- The game runs in a graphics mode, so wait on the picture.
- A held key needs its own release step. Code 106 presses the right arrow and -106 releases it.
