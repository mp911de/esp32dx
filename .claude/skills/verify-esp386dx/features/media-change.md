# Media change

The user changes the floppy in drive A: or the disc in the CD-ROM drive while the Guest runs. The Guest lists the new medium on the next look, and it reports an empty floppy drive as not ready.

## Sub-features

- `floppy-insert` shows the files of a floppy put in after boot.
- `floppy-change` shows the files of the second floppy and none of the first.
- `floppy-eject` reports drive A: as not ready after the disk is taken out.
- `cdrom-change` shows the files of the second disc and none of the first.

## How to get to it (user POV)

- Put a floppy in drive A: and type `dir a:`.
- Take the floppy out, or put another one in, and type `dir a:` again.
- Change the disc in the CD-ROM drive and type `dir d:`.

## Driving it with drive.sh

Preconditions:

- `B` is set as the index says.
- For the floppy recipe the Doctor shows `ok    dos/msdos622.img`, and `firmware/build/native/alleycat/game.img` and `firmware/build/native/windows/disk1.img` exist. The targets `alleycat-media` and `windows-image` of Launch make them.
- The CD-ROM recipe needs none of the owner's media.
- No run is named `floppy-change` or `cdrom-change`.

- **Insert a floppy.** Put the game floppy in and list it. The listing shows `CAT      EXE`.
- **Change the floppy.** Put Windows disk 1 in and list `setup.exe`. The listing shows `SETUP    EXE` and the label `MSWFW1`.
- **Take the floppy out.** Eject and list again. MS-DOS answers `Nicht bereit beim Lesen von Laufwerk A`.

```
.claude/skills/verify-esp386dx/drive.sh run floppy-change dos --keyboard de \
  --after-line 'C:\>' --change-floppy "$B/alleycat/game.img" \
  --after-line 'C:\>' --type $'dir a:\recho FIRST_DISK\r' \
  --after-line FIRST_DISK --capture first.ppm \
  --after-line FIRST_DISK --change-floppy "$B/windows/disk1.img" \
  --after-line FIRST_DISK --type $'cls\rdir a:setup.exe\recho SECOND_DISK\r' \
  --after-line SECOND_DISK --capture second.ppm \
  --after-line SECOND_DISK --change-floppy - \
  --after-line SECOND_DISK --type $'cls\rdir a:\r' \
  --expect 'Nicht bereit beim Lesen von Laufwerk A' --timeout 90
```

  It prints `verify-floppy-change passed`. `grep -E 'CAT +EXE|SETUP +EXE' firmware/build/verify/floppy-change/*.ppm.txt` shows `CAT` only in `first.ppm.txt` and `SETUP` only in `second.ppm.txt`.

- **Change the disc.** Boot FreeDOS with the first disc, list it, change to the second disc, wait two seconds and list again. The first listing shows `ALPHA    TXT`, the second `BRAVO    TXT`.

```
.claude/skills/verify-esp386dx/drive.sh run cdrom-change "$B/freedos-cdrom.img" --cdrom "$B/cdrom/first.iso" \
  --after Turkish --type $'\r' \
  --key-after 'No  - Return to DOS' --scan-codes 108,28 \
  --after 'C:\>' --type $'cls\rdir d:\r' \
  --after ALPHA --capture first.ppm \
  --after ALPHA --type $'echo FIRST_DONE\r' --delay-ms 1000 \
  --after FIRST_DONE --change-cdrom "$B/cdrom/second.iso" \
  --after FIRST_DONE --type $'cls\rdir d:\r' --delay-ms 2000 \
  --after BRAVO --type $'echo SECOND_DONE\r' --delay-ms 1000 \
  --expect SECOND_DONE --absent ALPHA --timeout 90
```

  It prints `MATCH: SECOND_DONE` and `verify-cdrom-change passed`. `grep -E 'ALPHA|BRAVO' firmware/build/verify/cdrom-change/*.ppm.txt` shows `ALPHA` only in `first.ppm.txt` and `BRAVO` only in `final.ppm.txt`.

- **Proof.** Open `firmware/build/proof/verify-floppy-change.png` and `firmware/build/proof/verify-cdrom-change.png`.

## Gotchas

- Under FreeDOS a `dir d:` typed in the first second after the change still lists the old disc. Its CD-ROM redirector answers from a cache. The recipe waits two seconds, and that is the documented behaviour, not a way around a fault.
- `--change-cdrom` is refused unless the run starts with `--cdrom`.
- The FreeDOS image asks for a language and offers an install. The `--after Turkish` step and the `--key-after` trigger answer both. Keep them.
- A change in the middle of a read is a known fault of the emulator core. The Guest gets sectors of both discs. Do not assert on it.
- MS-DOS with MSCDEX and the disc change is covered by the Gate `firmware/tools/check-cdrom.sh`. It needs a driver floppy that the Gate builds.
- After the eject, MS-DOS waits at `(A)bbrechen, (W)iederholen, (U)ebergehen?`. The run ends there, so do not use its `guest.img` as a base.
