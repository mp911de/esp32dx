# Windows

The Guest starts the German Windows for Workgroups 3.11 in 386 enhanced mode from the MS-DOS prompt, shows the Program Manager, moves the mouse pointer and opens a menu with a click.

## Sub-features

- `win-start` reaches the Program Manager from `win`.
- `win-mouse-move` moves the pointer.
- `win-mouse-click` opens the Datei menu with the left button.
- `win-enhanced` runs with paging and Virtual-8086 mode in use.

## How to get to it (user POV)

- Type `win` at the `C:\>` prompt and press Enter.
- Move the mouse and press its left button.

## Driving it with drive.sh

Preconditions:

- The Doctor shows `ok    windows/wfw311.img`.

- **Start Windows.** Type `win`. The Program Manager is up 32 seconds of Guest time after power on.
- **Tile the groups.** Press Shift and F4. The Program Manager arranges its group windows, which gives the layout the next steps need.
- **Move the pointer.** Move right by 20, then to the Datei menu in the top left corner.
- **Click.** Press and release the left button. The Datei menu drops down.

```
.claude/skills/verify-esp386dx/drive.sh run win-menu windows --keyboard de \
  --after-line 'C:\>' --type $'win\r' \
  --at-ms 32000 --key-events 42,62,-62,-42 \
  --at-ms 36000 --capture program-manager.ppm \
  --at-ms 37000 --mouse 20,0,0,0 \
  --at-ms 38000 --capture mouse-moved.ppm \
  --at-ms 38500 --mouse -122,-68,0,0 \
  --at-ms 39000 --mouse -14,-12,0,0 \
  --at-ms 39500 --capture mouse-target.ppm \
  --at-ms 40000 --mouse 0,0,0,1 \
  --at-ms 40300 --mouse 0,0,0,0 \
  --at-ms 41000 --capture mouse-menu.ppm \
  --run-for 42
```

  It prints `RUN completed`, `Guest paging: PG_seen=1 VM_PG_seen=1` and `verify-win-menu passed`.

- **The frames show what they claim.** Run:

```
firmware/tools/check-windows.sh
```

  It plays the same steps and prints one `PASS` line for each sentence in `firmware/native/windows.claims`.

- **Proof.** Open `firmware/build/proof/verify-win-menu.png`. It shows the Program Manager, the pointer in two places and the open Datei menu.

## Gotchas

- Windows runs in a graphics mode. There is no text screen after `win`, so `--after` never fires there. Use `--at-ms`.
- The timings hold for the cached image and for these exact earlier steps. A longer typed string before `win` moves every later time.
- A mouse step with a pressed button needs a later step with BUTTONS 0, or the button stays down.
- Mouse moves are relative to where the pointer is. Reuse the moves above to reach the Datei menu, and check a new target with a capture before the click.
- `--run-for` ends the run while Windows is still open. That leaves the copy of the disk without a clean exit, so do not use this run's `guest.img` as a base.
- The Gate `firmware/tools/check-windows.sh` plays the same steps and goes on to the About dialog, the Control Panel, programs, a DOS box and a clean exit. Use it for those instead of a new drive.
