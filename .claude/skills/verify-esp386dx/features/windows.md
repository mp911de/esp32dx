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

## Driving it on the Device

Preconditions:

- The attached Disk image has Windows for Workgroups 3.11.
- Ask the owner first, because Windows writes to the Disk image. Check that `edx status` shows the Disk image that the owner named.

- **Start Windows.** Type `win` at the prompt. A screenshot shows the Program Manager.
- **Move the pointer.** Send a `mouse` step. A second screenshot shows the pointer in another place.
- **Click.** Move to the Datei menu, press the left button and release it. A screenshot shows the open menu.
- **Proof.** The three screenshots.
- **Leave Windows.** Press Alt+F4 in the Program Manager and confirm with Enter. `edx kvm text` shows the `C:\>` prompt again.
- **Enhanced mode.** The screenshots do not show paging or Virtual-8086 mode. Report `win-enhanced` as not run.

## Gotchas

- Windows runs in a graphics mode. There is no text screen after `win`, so wait on the picture.
- A mouse step with a pressed button needs a later step with button mask 0.
- Mouse moves are relative. Check a new target with a screenshot before the click.
- Leave Windows before a Guest reset.
