# Media change

The user changes the floppy in drive A: or the disc in the CD-ROM drive while the Guest runs. The Guest lists the new medium on the next look, and it reports an empty drive as not ready.

## Sub-features

- `floppy-insert` shows the files of a floppy put in after boot.
- `floppy-change` shows the files of the second floppy and none of the first.
- `floppy-eject` reports drive A: as not ready after the disk is taken out.
- `cdrom-change` shows the files of the second disc and none of the first.
- `cdrom-eject` reports drive D: as not ready after the disc is taken out.
- `cdrom-change-in-read` ends a copy with the read error of DOS when the disc changes inside the read. DOS keeps no file, and the next read is from the new disc.

## How to get to it (user POV)

- Put a floppy in drive A: and type `dir a:`.
- Take the floppy out, or put another one in, and type `dir a:` again.
- Change the disc in the CD-ROM drive, or take it out, and type `dir d:`.
- Change the disc while the Guest copies a file from it.

## Driving it with drive.sh

Preconditions:

- `B` is set as the index says.
- For the floppy recipe the Doctor shows `ok    dos/msdos622.img`, and `firmware/build/native/alleycat/game.img` and `firmware/build/native/windows/disk1.img` exist. The targets `alleycat-media` and `windows-image` of Launch make them.
- The CD-ROM recipes need none of the owner's media. The `native` step of Launch makes `freedos-cdrom.img` and the two discs under `cdrom/`.
- For the change during a read, `firmware/build/native/exchange/before` and `firmware/build/native/exchange/after` exist. `cmake --build --preset native --target exchange-reference-media` in `firmware` makes them. Both hold `CHANGE.TXT` with 61,440 bytes, which DOS reads in one request, and `DISC.TXT`. Each line of the two files names its disc.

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

- **Take the disc out.** Boot FreeDOS with the first disc, list it, take the disc out, wait two seconds and list again. FreeDOS answers `drive not ready`.

```
.claude/skills/verify-esp386dx/drive.sh run cdrom-eject "$B/freedos-cdrom.img" --cdrom "$B/cdrom/first.iso" \
  --after Turkish --type $'\r' \
  --key-after 'No  - Return to DOS' --scan-codes 108,28 \
  --after 'C:\>' --type $'cls\rdir d:\r' \
  --after ALPHA --type $'echo FIRST_DONE\r' --delay-ms 1000 \
  --after FIRST_DONE --change-cdrom - \
  --after FIRST_DONE --type $'cls\rdir d:\r' --delay-ms 2000 \
  --expect 'drive not ready' --absent ALPHA --timeout 90
```

  It prints `MATCH: drive not ready` and `verify-cdrom-eject passed`.

- **Change the disc during a read.** Boot FreeDOS with the folder `before` as the disc and show `DISC.TXT`. Type the copy of `CHANGE.TXT` without Enter, arm the change to the folder `after`, then press Enter. `CHANGE.TXT` is 30 sectors from sector 21, and the copy reads it with one READ of 30 sectors. `--change-cdrom-in-read` with `--read 21,30,35` changes the disc when the drive holds sector 35 of that READ. The drive hands out sectors 21 to 35 and then fails the READ. The steps after it go on while it waits, and the run fails when the drive never holds that sector of that READ. The copy ends with `Unable to read from file 'd:\change.txt'`. FreeDOS keeps no `GOT.TXT`, and `DISC.TXT` is then the one of the new disc.

```
.claude/skills/verify-esp386dx/drive.sh run cdrom-change-in-read "$B/freedos-cdrom.img" --cdrom "$B/exchange/before" \
  --after Turkish --type $'\r' \
  --key-after 'No  - Return to DOS' --scan-codes 108,28 \
  --after 'C:\>' --type $'cls\rtype d:\\disc.txt\recho BEFORE_READ\r' \
  --after-line BEFORE_READ --capture before-read.ppm \
  --after-line BEFORE_READ --type $'cls\rcopy d:\\change.txt c:\\got.txt' \
  --after 'c:\got.txt' --change-cdrom-in-read "$B/exchange/after" --read 21,30,35 \
  --after 'c:\got.txt' --type $'\r' \
  --after "Unable to read from file 'd:\\change.txt'" --capture ended-read.ppm \
  --after "Unable to read from file 'd:\\change.txt'" --type $'cls\rdir d:\\\recho CHANGE_SEEN\r' --delay-ms 1000 \
  --after-line CHANGE_SEEN --type $'cls\rdir c:\\got.txt\rtype d:\\disc.txt\recho AFTER_READ\r' --delay-ms 2000 \
  --expect-line AFTER_READ --timeout 120
```

  It prints `MATCH: AFTER_READ` and `verify-cdrom-change-in-read passed`. `guest.log` holds the line `CD changed during a read: ..., the drive holds sector 35 of the READ of 30 sectors from sector 21`. In `firmware/build/verify/cdrom-change-in-read`, `before-read.ppm.txt` shows `The disc before the change`, `ended-read.ppm.txt` shows the read error, and `final.ppm.txt` shows `File not found.` and `The disc after the change`.

- **Proof.** Open `firmware/build/proof/verify-floppy-change.png`, `firmware/build/proof/verify-cdrom-change.png`, `firmware/build/proof/verify-cdrom-eject.png` and `firmware/build/proof/verify-cdrom-change-in-read.png`.

## Gotchas

- Under FreeDOS a `dir d:` typed in the first second after the change still lists the old disc. Its CD-ROM redirector answers from a cache. The recipe waits two seconds, and that is the documented behaviour, not a way around a fault.
- `--change-cdrom` is refused unless the run starts with `--cdrom`.
- The FreeDOS image asks for a language and offers an install. The `--after Turkish` step and the `--key-after` trigger answer both. Keep them.
- A change inside a READ ends that READ, unless the drive holds its last sector. The CD-ROM drive announces one sector at a time. It hands out the sector it holds at the change and fails the READ as not ready in place of the next sector. The next command reports the change once, and then the new disc reads. No byte of the new disc arrives inside the old READ. MS-DOS answers `CDR101: Nicht bereit beim Lesen von Laufwerk D`.
- A change while the drive holds the last sector of a READ leaves that READ whole. It ends with good status, and the Guest has every sector of it from the old disc. It is then a change between two requests, and the next command reports it once. With `--read 21,30,50` the copy of the recipe ends without an error under FreeDOS and with `1 Datei(en) kopiert` under MS-DOS, and `GOT.TXT` holds the 61,440 bytes of the old disc.
- A read or write on the floppy fails at the change, and the change line reports the change once.
- The Gate `firmware/tools/check-exchange.sh` asserts the change inside a request: `cd firmware && ctest --preset gates -R '^exchange$'`. At the drive registers it checks byte count by byte count, for a change in the second sector and in the last sector of a READ. From FreeDOS and MS-DOS it runs the recipe above with the change at sector 35.
- One DOS read is not always one READ. The drive's trace shows this. `copy` reads `CHANGE.TXT`, 61,440 bytes in 30 whole sectors, with one READ of 30 sectors under FreeDOS and under MS-DOS. FreeDOS `copy` read a file of 60,000 bytes with a READ of 29 sectors and a READ of 1 sector. FreeDOS `copy` reads `BIG.TXT`, 660,000 bytes, with ten READs of 30 sectors, one of 22 and one of 1, and FreeDOS `type` reads it with one READ for each sector. MS-DOS reads `BIG.TXT` with READs of 31 sectors and of 1 sector in turn. Name a READ that the Guest sends, or the step never fires.
- MS-DOS with MSCDEX and the disc change is covered by the Gate `firmware/tools/check-exchange.sh`. It needs a driver floppy that the build makes.
- After a floppy eject, MS-DOS waits at `(A)bbrechen, (W)iederholen, (U)ebergehen?`. After a disc eject, FreeDOS waits at `(A)bort, (R)etry, (F)ail?`. The run ends there, so do not use its `guest.img` as a base.
- `--cdrom` and `--change-cdrom` also take a folder. The Guest then sees the folder's files as a disc. The same Gate covers that.
