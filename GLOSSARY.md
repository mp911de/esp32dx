# esp386dx

Language of the 386 PC emulator on the ESP32-P4 and of the project around it.

## Language

### System

**Device**:
The board that runs the firmware.
_Avoid_: Host, target, machine

**Radio module**:
The Olimex ESP32-POE-ISO that gives the Device Wi-Fi and Bluetooth Classic. Nothing else on that board is used.
_Avoid_: Bridge, co-processor, Wi-Fi module

**Guest**:
The emulated 386 PC together with the software that runs on it.
_Avoid_: VM, target, client

**Processor**:
The kind of CPU the Guest has: a 386, with or without a 387.
_Avoid_: CPU mode, Guest mode

**Clock**:
The rate of the Processor in megahertz.
_Avoid_: Speed, speed mode, turbo

**Guest reset**:
The Guest starts again from its power-on state. The Guest software or a person can ask for it.
_Avoid_: Reboot, restart, warm boot

**Splash screen**:
The screen the Device shows from the moment the display is up until the Pre-boot screen appears. It says that startup is running.
_Avoid_: Boot screen, boot logo, loading screen

**Mouse lights**:
The LEDs of a Razer Basilisk V3 mouse on USB. They show the bar of the Splash screen, then the colour of the picture.
_Avoid_: RGB, Chroma, ambient light

**Pre-boot screen**:
The screen the Device shows before the Guest starts and after every Guest reset. A person at the keyboard chooses Processor, Clock and Active image there.
_Avoid_: Boot menu, BIOS setup, setup screen

**PS/2 bridge**:
The part that turns keyboard and mouse input from any source into the PS/2 keyboard and mouse of the Guest.
_Avoid_: Input layer, HID bridge

**Disk image**:
A file that holds one complete hard disk of the Guest.
_Avoid_: HDD file, volume, virtual disk

**Active image**:
The Disk image the Guest uses as its hard disk. A new choice takes effect at the next Guest reset.
_Avoid_: Mounted image, current disk

**Exchange disc**:
A CD-ROM that the Device builds from a folder and inserts into the CD-ROM drive of the Guest, to hand files to a running Guest.
_Avoid_: Exchange drive, shared folder, transfer disk

**Guest network**:
The network link of the Guest, with a MAC address of its own.
_Avoid_: LAN, bridge

**Service interface**:
The network API of the Device through which people and agents drive and inspect it.
_Avoid_: Admin interface, web interface, remote API

**Virtual console**:
The browser front end served by the Service interface. It has three views: Remote desktop, Debug console and File explorer.
_Avoid_: Web app, UI, dashboard, portal

**Remote desktop**:
The view of the Virtual console that shows a snapshot of the Guest screen on request and sends keyboard and mouse input to the Guest.
_Avoid_: KVM, screen view, viewer

**Debug console**:
The command prompt of the Device. It is one console, reachable on the USB port used for flashing and as a view of the Virtual console.
_Avoid_: Shell, CLI, terminal, virtual debug console

**File explorer**:
The view of the Virtual console that manages files on the storage of the Device.
_Avoid_: File manager, file browser

### Project

**Lead**:
The agent that plans, delegates and validates Gates.
_Avoid_: Orchestrator, manager

**Team**:
The agents the Lead delegates implementation and review to.
_Avoid_: Workers, subagents

**Gate**:
A focused check that must pass before work counts as done.
_Avoid_: Test suite, verification script

**Claim**:
One sentence that says what a proof shows: what must be visible or audible.
_Avoid_: Pin, expected hash, golden file

**Device test**:
Test code that runs on the Device, started by a temporary command on the Debug console. It exists only while its task is open.
_Avoid_: Host test (that is a test compiled and run on the development machine), hardware test
