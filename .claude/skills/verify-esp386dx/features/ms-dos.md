# MS-DOS

The Guest boots the German MS-DOS 6.22 from its hard disk to the `C:\>` prompt, runs commands typed on a German keyboard, and has HIMEM loaded with DOS in the high memory area.

## Sub-features

- `dos-boot` reaches the `C:\>` prompt from power on.
- `dos-command` runs `ver` and shows the version.
- `dos-memory` shows extended memory and DOS in the high memory area.
- `dos-keyboard` types the characters that sit on other keys of the German layout.
- `dos-persist` keeps a file written in one run for the next boot.

## How to get to it (user POV)

- Switch the machine on with the MS-DOS Disk image as the hard disk and no floppy in the drive.
- Type a command at the `C:\>` prompt and press Enter.

## Driving it on the Device

Preconditions:

- `edx status` answers and the attached Disk image has MS-DOS 6.22.
- Drive A: is empty. Run `edx floppy eject`, because the Guest boots from a floppy first.

- **Boot.** Run `edx reset` and wait until `edx kvm text` shows the line `C:\>`.
- **Version.** Type `ver`. The text screen shows `MS-DOS Version 6.22`.
- **Memory.** Type `mem`. The row `Erweiterung (XMS)` shows `15.360K` in total. The text screen also shows `MS-DOS ist resident im oberen Speicherbereich (High Memory Area).`
- **Keyboard.** Type `echo KEYBOARD=yz\:-`. The line `KEYBOARD=yz\:-` comes back unchanged.
- **Write a file.** Ask the owner first, because this changes the Disk image. Type `dir c:\vtest.txt`. Continue only when DOS does not find the file, else use another name. Check that `edx status` shows the same attached disk before you write and before you delete. Type `echo PERSIST>c:\vtest.txt`, reset, and type `type c:\vtest.txt`. The text screen shows `PERSIST`. Then delete this file with `del c:\vtest.txt`.

## Gotchas

- Set `"layout": "de"` in an `edx kvm script`, because the Guest loads the German layout.
- During startup the screen shows `C:\>C:\DOS\SMARTDRV.EXE /X`. Wait for a line that is only the prompt.
