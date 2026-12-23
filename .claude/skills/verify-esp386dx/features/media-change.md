# Media change

The user changes the floppy in drive A: or the disc in the CD-ROM drive while the Guest runs. The Guest lists the new medium on the next look, and it reports an empty drive as not ready.

## Sub-features

- `floppy-insert` shows the files of a floppy put in after boot.
- `floppy-change` shows the files of the second floppy and none of the first.
- `floppy-eject` reports drive A: as not ready after the disk is taken out.
- `cdrom-change` shows the files of the second disc and none of the first.
- `cdrom-eject` reports the CD-ROM drive as not ready after the disc is taken out.
- `cdrom-change-in-read` ends a copy with the read error of DOS when the disc changes inside the read. DOS keeps no file, and the next read is from the new disc.

## How to get to it (user POV)

- Put a floppy in drive A: and type `dir a:`.
- Take the floppy out, or put another one in, and type `dir a:` again.
- Change the disc in the CD-ROM drive, or take it out, and type `dir` with the letter of the CD-ROM drive.
- Change the disc while the Guest copies a file from it.

## Driving it on the Device

Preconditions:

- The SD card holds two floppy images, FIRST and SECOND, and two discs below `/discs`, DISC1 and DISC2. In each pair, each medium has a file that the other does not have.
- The attached Disk image has MS-DOS with a CD-ROM driver and redirector.
- `X:` is the drive letter of the virtual CD-ROM. The Guest assigns it. It is the letter that lists the files of DISC1 after `edx cdrom mount DISC1`.

- **Insert and change a floppy.** Run `edx floppy mount FIRST`, then `dir a:`. The listing shows the file of FIRST. Mount SECOND and type `dir a:` again. The listing shows the file of SECOND and not the file of FIRST.
- **Take the floppy out.** Run `edx floppy eject` and type `dir a:`. MS-DOS answers that drive A is not ready. The German MS-DOS 6.22 says `Nicht bereit beim Lesen von Laufwerk A`.
- **Change the disc.** Run `edx cdrom mount DISC1` and type `dir X:`. The listing shows the file of DISC1. Run `edx cdrom mount DISC2`, wait two seconds and type `dir X:`. The listing shows the file of DISC2 and not the file of DISC1.
- **Take the disc out.** Run `edx cdrom eject` and type `dir X:`. The drive reports that it is not ready.
- **Change during a read.** `edx` cannot name the sector at which the disc changes. Report `cdrom-change-in-read` as not run.

## Gotchas

- Set `"layout": "de"` in an `edx kvm script` when the Guest loads the German layout.
- Under FreeDOS a `dir X:` typed in the first second after the change still lists the old disc, because its redirector answers from a cache.
- After an eject, DOS waits at its Abort, Retry, Fail question. Answer it before the next command.
