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

## Driving it with drive.sh

Preconditions:

- The Doctor shows `ok    dos/msdos622.img`.

- **Boot and version.** Wait for the prompt and type `ver`. The first three steps of the command below do this. The text screen shows `MS-DOS Version 6.22`.
- **Memory.** Type `mem`. The text screen shows `MS-DOS ist resident im oberen Speicherbereich (High Memory Area).`
- **Keyboard.** Type `echo KEYBOARD=yz\:-`. The line `KEYBOARD=yz\:-` comes back unchanged.
- **Write a file.** Type `echo PERSIST>c:\mark.txt`.

```
.claude/skills/verify-esp386dx/drive.sh run dos-commands dos --keyboard de \
  --after-line 'C:\>' --type $'ver\r' \
  --after 'MS-DOS Version 6.22' --capture ver.ppm \
  --after 'MS-DOS Version 6.22' --type $'mem\r' \
  --after 'High Memory Area' --capture mem.ppm \
  --after 'High Memory Area' --type $'echo PERSIST>c:\\mark.txt\recho KEYBOARD=yz\\:-\r' --delay-ms 1000 \
  --expect-line 'KEYBOARD=yz\:-' --timeout 90
```

  It prints `MATCH: KEYBOARD=yz\:-` and `verify-dos-commands passed`. `grep 'Erweiterung (XMS)' firmware/build/verify/dos-commands/mem.ppm.txt` shows `15.360K` in total.

- **Second boot.** Boot the disk the first run left and show the file. Run:

```
.claude/skills/verify-esp386dx/drive.sh run dos-reboot firmware/build/verify/dos-commands/guest.img --keyboard de \
  --after-line 'C:\>' --type $'type c:\\mark.txt\r' \
  --expect-line PERSIST --timeout 90
```

  It prints `MATCH: PERSIST` and `verify-dos-reboot passed`.

- **Proof.** Open `firmware/build/proof/verify-dos-commands.png` and `firmware/build/proof/verify-dos-reboot.png`. The first shows the version, the memory table and the echoed line. The second shows `PERSIST` after a fresh boot.

## Gotchas

- `--after-line 'C:\>'` wants a line that is only the prompt. During startup the screen shows `C:\>C:\DOS\SMARTDRV.EXE /X`, which does not match, and that is intended.
- Without `--keyboard de` the characters `y`, `z`, `\`, `:` and `-` arrive as other characters, because the Guest loads the German layout.
- The boot prints `Boot failed: could not read the boot disk` for the empty floppy drive before it boots from the hard disk. That line is normal.
- `--expect-line` on text you type matches the output line, not the command line, because the command line starts with the prompt.
- The Gate `firmware/tools/check-dos.sh` runs the same commands and also CHKDSK, SCANDISK and a boot with EMM386. Use it for those instead of a new drive.
- `--keyboard de` has to stand before the first `--type`. The front end turns the text into keys while it reads the options.
