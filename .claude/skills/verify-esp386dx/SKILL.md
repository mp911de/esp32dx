---
name: verify-esp386dx
description: Prove what the esp386dx 80386 PC emulator does on the Device, with screen text and screenshots. Use when a change to the emulator core, its patches, the BIOS build, the Pre-boot screen or the Service interface needs proof. Covers the firmware build, flashing, and driving the Device with edx.
---

# Verify esp386dx

The program under test is the firmware on the Device. There is no Mac build. Build the firmware and test on the Device.

All commands run from the repository root.

## Build

```
cmake --workflow --preset check-deps
cmake --workflow --preset p4pc
firmware/tools/check-host.sh
firmware/tools/check-build.sh
```

- `check-deps` names every missing tool. A build installs nothing.
- `check-host.sh` runs the host checks. `check-build.sh` proves that each firmware variant compiles.
- The other scripts `firmware/tools/check-*.sh` need the native build, which is gone. Report them as not run.
- A check that fails is a finding. Report it with its output.

## Flash

[README.adoc](../../../README.adoc) describes flashing, the presets and how to name the port.

```
cmake --workflow --preset p4pc-flash
```

## Drive the Device

Set the address that the Pre-boot screen shows, then use `edx`.

```
export PATH="$PWD/edx:$PATH"
export EDX_TARGET=HOST
edx status
```

[edx/README.adoc](../../../edx/README.adoc) has all commands and the script format.

| Command | Effect |
|---|---|
| `edx status` | Shows the Guest and storage state. |
| `edx reset` | Resets the Guest. |
| `edx kvm text` | Prints the Guest text screen. |
| `edx kvm screenshot -o FILE.jpg` | Saves the picture. |
| `edx kvm script FILE` | Sends keys and mouse moves and waits for text, status or picture conditions. |
| `edx floppy mount IMAGE`, `edx floppy eject` | Changes drive A:. |
| `edx cdrom mount PATH`, `edx cdrom eject` | Changes the disc. |
| `edx hdd select IMAGE` | Chooses the disk for the next reset. |

The recipes for each feature are in [features/README.md](features/README.md). Read it before driving.

## Evidence

Keep the screenshots and the saved text screens of a run in `firmware/build/verify/NAME`. `NAME` is a short name of the run.

Proof standards:

- Reach the behaviour the way a user does, with keys, mouse and media. Do not write into the Disk image from the Mac to set up the state you then assert.
- Capture the state before the action and the state after it.
- Assert the output itself. In text modes that is a line of the text screen. In graphics modes it is what the picture shows. In a recording it is what can be heard: presence, gaps, pitch and length. "It started" proves nothing.
- A change on the disk counts only after a Guest reset that shows it.
- Report a result with the path of its picture or text. Open it and look at it before you report.
- State the claim first and assert only that. Do not compare an image or a recording with a hash or a stored copy. See `docs/adr/0008-proofs-assert-claims-not-hashes.md`.
- A claim that fails is a finding. Do not loosen it to make a run pass.

The owner's media in `software/` and every image made from them are proprietary. They stay under `firmware/build`, which git ignores. Never upload them or paste their contents into a request to an outside service.
