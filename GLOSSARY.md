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

### Translation

**BART**:
BART tiered adaptive recompiler. The tool suite that turns a whole Guest program into native code for the Device. It translates the entire program and never picks parts by profiling. Its parts are CLE, QGen, LISA and FRINC.
_Avoid_: Translator, JIT, profiler, x86bart (that is the folder of the x86 part)

**Translation**:
Guest code that BART has turned into native code. The Device runs it in place of interpreting that code.
_Avoid_: AOT, native program, compiled Guest

**Translation IR**:
The stored description of Guest code that the parts of BART hand to each other. It is the contract between them.
_Avoid_: TCG ops, intermediate model, generated C

**CLE**:
CLE Loads Everything. The part of BART that makes a Guest program ready for Translation and writes its CLE file. Its steps spell SPUCLR: scan, parse, unpack and check, load, reject. The name follows CLE, the loader of the angr project.
_Avoid_: Container, reader, unpacker, loader

**QGen**:
The part of BART that reads x86 code and produces the Translation IR, and that produces C from the Translation IR.
_Avoid_: Generator, qgen binary, front end

**LISA**:
The long instruction sequence analyzer. The part of BART that analyses the Translation IR and changes it through Passes.
_Avoid_: Optimizer, middle end

**FRINC**:
The fast RISC instruction compiler. The part of BART that takes a Guest program and delivers its Bartfile, using CLE, QGen and LISA on the way.
_Avoid_: Producer, driver, build script

**Pass**:
One analysis or one change of the Translation IR in LISA.
_Avoid_: Rewrite, optimization, transform

**Match**:
One place in the IR where a Pass finds its pattern. A Pass that changes the IR rewrites each Match, a Pass that reports only counts them. LISA writes the count per Pass to its report.
_Avoid_: Site, hit

**Tier**:
A recipe in LISA: a named set of Passes that are applied together, such as Fusion, cheaper forms of a calculation, or inlining. Tier 0 applies no Pass.
_Avoid_: Optimization level, stage, generation

**Fusion**:
A Pass that treats several Guest instructions in a row as one unit.
_Avoid_: Macro-op fusion, peephole, combining

**Bartfile**:
The file that holds the Translation of one Guest program. There is exactly one per program, however large the Translation is. It carries the name of that program with `.bart` added: `win.exe.bart` belongs to `win.exe`. Its entry map lists each entry: a Guest address where the Translation takes over, and the Bank that holds the native code for it.
_Avoid_: Module, payload, plugin, binary

**Bank**:
One part of a Bartfile that the Device makes ready to run at one time. A Bartfile holds one or more Banks.
_Avoid_: Chunk, unit, module, segment

**Runtime ABI**:
The fixed set of functions that the code in a Bank calls on the Device, each by its place in one table. Through them a Translation reads and writes Guest memory.
_Avoid_: Service table, services, API, entry points

**CLE file**:
The file that holds one Guest program made ready for Translation: its bytes unpacked and placed as the Guest would load them, where it can be entered, and which bytes depend on the load address. It carries the name of that program with `.cle` added. CLE writes it and QGen reads it.
_Avoid_: Load file, load map, image, dump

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
