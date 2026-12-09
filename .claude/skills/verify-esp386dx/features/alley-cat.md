# Alley Cat

The Guest runs the game Alley Cat from the MS-DOS prompt in four colour CGA graphics. The title tune plays on the PC speaker, the keyboard starts a game, and the arrow keys move the cat.

## Sub-features

- `cat-title` shows the title screen.
- `cat-start` starts a game with the keyboard.
- `cat-move` moves the cat to the right with the arrow key.
- `cat-graphics` runs in BIOS mode 04 with four colours.
- `cat-sound` drives the PC speaker and records it.

## How to get to it (user POV)

- Put the floppy with `CAT.EXE` in drive A:, copy the file to C: and type `cat`.
- Press Space on the title screen, answer the two questions with `n` and `k`, and press Space again.
- Hold the right arrow key.

## Driving it with drive.sh

Preconditions:

- The Doctor shows `ok    dos/msdos622.img`.
- `firmware/build/native/alleycat/game.img` exists. The target `alleycat-media` of Launch makes it.
- `B` is set as the index says.
- No run is named `cat-play`.

- **Start the game.** Copy `CAT.EXE` from the floppy and run it. The title screen is up at 25 seconds of Guest time.
- **Begin a game.** Press Space, type `n`, type `k`, press Space. The alley with the cat is on screen at 37 seconds.
- **Move.** Hold the right arrow for 1.5 seconds. The cat has moved to the right.

```
.claude/skills/verify-esp386dx/drive.sh run cat-play dos --floppy "$B/alleycat/game.img" --boot disk --keyboard de \
  --wav play.wav \
  --after-line 'C:\>' --type $'copy a:\\cat.exe c:\\cat.exe\rcat\r' \
  --at-ms 25000 --capture title.ppm \
  --at-ms 27000 --key-events 57,-57 \
  --at-ms 29000 --type n \
  --at-ms 31000 --type k \
  --at-ms 35000 --key-events 57,-57 \
  --at-ms 37000 --capture started.ppm \
  --at-ms 38000 --key-events 106 --at-ms 39500 --key-events -106 \
  --at-ms 40000 --capture right.ppm \
  --run-for 41
```

  It prints `RUN completed`, a `Speaker:` line with `active_samples` and `divisor_changes` above zero, and `verify-cat-play passed`.

- **Frames match their pins.** Run:

```
(cd firmware/build/verify/cat-play && grep -E ' (title|started|right)\.ppm$' ../../../native/alleycat.sha256 | shasum -a 256 -c)
```

  It prints `OK` for all three frames.

- **Graphics mode.** Run `grep '^Frame:' firmware/build/verify/cat-play/guest.log | tail -n 1`. It shows `BIOS_mode=04 colours=4`.
- **Proof.** Open `firmware/build/proof/verify-cat-play.png`. It shows the title, the alley and the cat further right. The sound is in `firmware/build/verify/cat-play/play.wav`.

## Gotchas

- `--boot disk` is needed, because the game floppy is in the drive at power on and is not bootable.
- The game runs in a graphics mode. Use `--at-ms`, there is no text screen to trigger on.
- A held key needs its own release step. `--key-events 106` presses and `--key-events -106` releases.
- Whether the tune sounds right is for the owner's ears. The run proves that sound is produced, not that it is the right tune. The Gate `firmware/tools/check-alleycat.sh` pins the whole WAV of a 49 second run.
- The WAV grows by about 10 MB for each minute of Guest time.
