# Logic analyzer

A Sipeed SLogic32 U3 on the owner's Mac timestamps edges on the Device's pins. Use it for order, gaps and duration. A console command takes 0.1 to 0.3 s to act, so the network and the console blur these.

## Fixed setup

This is the one wiring for every measurement. Start from it, and change this table when the owner changes a wire.

![Connections of the whole board](images/board-wiring.svg)

![Pins and wires of EXT1](images/ext1-wiring.svg)

| From | To | Use |
|---|---|---|
| D0, D1 | Jack, left and right | Headphone output, threshold 0.1 V |
| GND of D0, D1 | Jack, GND | GND for all channels |
| D2 | EXT1 pin 9, GPIO15 | Trace of the firmware, threshold 1.6 V |
| D3 | Not connected | Spare |
| Display 5 V | EXT1 pin 2 | Display power |
| Display GND | EXT1 pin 3 | Display power |

- EXT1 and UEXT1 differ. Pin 2 is 5 V on EXT1 and GND on UEXT1. The underside of the board names the EXT1 pins in print.
- EXT1 has one GND pin, and the display uses it. D2 shares the GND of D0 and D1.
- GPIO15 is reserved for the trace.
- The owner places the wires. Analyzer inputs are rated 0 to 10 V. The jack swings around 0 V, so its negative half reads as low.
- The threshold applies to all channels of a capture. The trace is unreadable below 1.2 V, so record the trace and the jack in separate runs.

## Capture

`sigrok-cli --driver sipeed-slogic-analyzer:conn=359f.3032 --scan` finds the analyzer. With Homebrew's 0.7.2 and libsigrok 0.6.0-git-4397c41c it records nothing: the acquisition fails with `LIBUSB_ERROR_NOT_FOUND`, and the driver offers no threshold. Record in the SLogic web app, or with a tool built on the driver in Sipeed's `libsigrok-slogic` sources.

- One program holds the analyzer at a time. Disconnect it in the SLogic web app first.
- 5 MHz is enough for D0 and D1. The trace needs 50 MHz.
- Captures go under `firmware/build`.

## Trace

The firmware feature `+trace`, for example in the build folder `build/p4pc+radio+trace`, turns on `CONFIG_ESP386_TRACE`. `trace_start()` is the first call in `app_main`, and `trace_send(event, value)` marks a moment. Without the option both are empty. A new event goes into the list in `firmware/components/trace/trace.h` and the table below.

The events leave on D2 as UART, 5 Mbit/s, 8N1. The start bit of a message is the time of the event. One message has 5 bytes and takes 10 µs.

| Byte | Content |
|---|---|
| 0 | 0x80 plus the event number. Only this byte has the top bit set |
| 1 | Sequence number, 0 to 127. A gap means lost messages |
| 2 to 4 | Value, 21 bits, 7 per byte, highest first |

| Event | Meaning | Value |
|---|---|---|
| 1 | Firmware started | 0 |
| 2 | BIOS starts, at the first start and at every Guest reset | 0 |
| 3 | Mark: a byte written to port 8910h | 0 to 127 from a DOS program. 128: the BIOS starts the hard disk. 0 right after event 2: the BIOS starts the floppy |

### Marks from DOS

A DOS program marks a moment by writing a byte to port 8910h. `firmware/native/mark.asm` does this from a batch file: `MARK 2`. The target `mark-media` of the native build makes `MARK.COM`. Without the trace option the port does nothing.

- `MARK 1` is the last line of `AUTOEXEC.BAT` on the Device and means DOS is ready. Use 2 for the start and 3 for the end of a measurement.
- One port write costs the Guest about 3.6 µs, of which about 2 µs are the cost of any port write. It is the same for the start and the end mark.
- `MARK.COM` takes about 40 ms, the time DOS needs to start a program. For anything short, write to the port from the measured program.
- Marks closer than 10 µs get lost. The sequence number shows it.

## Reading a result

- The trace build starts at volume 2 of 16. Record the jack with the normal build, or raise the volume first.
- The analyzer shows above or below the threshold, and when. Volts, waveform and sound quality need another instrument.
- At a threshold of 0 V the jack reads as noise. The share of time above it gives the direction of a shift, never its size.
- A restart of the Device stops its clocks. Record from before the restart until the DOS prompt.
- Repeat a timing claim at least 10 times and report the runs with and without the effect.
