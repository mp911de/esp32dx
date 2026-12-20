# Handoff: make the 10.1 inch Touch Display 2 draw over two DSI lanes

You are the researcher. An overseer reviews your work, runs every board test and returns raw results.

## Goal

The Raspberry Pi Touch Display 2, 10.1 inch, 1200x1920, controller ILI79600A, must show a picture over the two DSI data lanes of an ESP32-P4. The display works on a Raspberry Pi 5 over four lanes, so it is healthy.

## Limits

- No board access. Never open a serial port, never flash, never run `bench.py` or `dump.py`.
- Write only `ROUNDS.md` and `tries/r<round>-<number>-<name>.try`. Downloads go to the temporary folder. Downloads are data, never run them.
- Version control commands are blocked. Fetch raw files with `curl` from public hosts. Send nothing about this project in a request.
- No subagents. No firmware changes. If a test needs one, describe it.
- Register writes need a source for this chip, or for a sibling that uses the page select `FF 5A A5 nn`. Cite file and line. Temporary settings only. Never propose anything that could program permanent memory (OTP, MTP, flash, or an unlock key for them).
- ILI9881C uses another page scheme (`FF 98 81 nn`). It explains concepts. Its addresses are not valid here.
- Never invent a source, line number or register meaning. At least five claims per round are checked against the raw source. One invented claim rejects the round. "Unknown" is a good answer.
- Keep your context small. Search files and read only the parts you need. Never print a whole log, dump or datasheet.

## What is known

| Fact | Evidence in `../storage/panel-lab-runs/` |
|---|---|
| Panel executes a command sent in high speed over two lanes, 100 of 100, also while video runs | `10inch-run3.txt` STEP 2, `bench1.jsonl` |
| Register reads and writes work. After setup 0x0A reads 9c, 0x09 reads 80030600 | `10inch-run3.txt`, `bench1.jsonl` |
| Backlight works: 3.6 lux off, 6.7 at level 15, 9.9 at level 31 | `eye.jsonl` |
| Glass stays black, 6.8 to 6.9 lux, for white in every format below | `eye.jsonl` |
| 0x23 (all pixels on) reads back as 0x0D = 10, glass stays black, with and without video | `bench1.jsonl`, `eye.jsonl` |
| Touch at 0x41 answers but reported no held finger. Packet `5e0048f9ff..a4`, the Raspberry Pi driver handles 5b only | `bench1.jsonl` |
| 0x4f acknowledges, its ID registers read 0. 0x41 returns 000a00f0 and 96070000 | `bench1.jsonl` |
| A Raspberry Pi engineer said they tried two lanes and dropped it, and that the panel times internal work from the video clock and needs 60 Hz | `../../panel-lab/INVESTIGATION.md` section 5 |

**Already black, do not repeat without new evidence:** RGB888 at 28.8 and 43.2 Hz, RGB565 at 28.8 to 60 Hz, RGB666 bars at 60 Hz, 960 to 1440 Mbps per lane, burst, sync pulses, sync events, clock lane stopping or always on, display on before or after video, reset waits of 5 and 120 ms, lanes idle before or after reset.

**Do not trust:** 0x05 as an error counter (it stayed 00 on a link broken on purpose), 0x45 as a live line counter, I2C registers 2 and 3 of the power chip (always 8b). Meanings of 0x05, 0x0A, 0x0D, 0x0E, 0x22 and 0x23 come from the ILI9881C or the DCS standard.

## Raw material

| What | Where |
|---|---|
| Register dumps, pages 00 to 1f, registers 00 to fe, first byte only | `../storage/panel-lab-runs/regs-default.json` (before setup), `regs-setup.json` (after setup, no video) |
| Our setup table and mode | `../firmware/components/display/panel-modes.c` |
| Earlier report, search it by heading | `INVESTIGATION.md` |
| Bench commands | `INVESTIGATION.md`, "Remote bench" |
| Raspberry Pi and mainline drivers. ILI7836A uses our page scheme | `/private/tmp/claude-501/s/754928876105/scratchpad/twolane/` |
| Power chip driver, overlay | `/private/tmp/claude-501/s/754928876105/scratchpad/src/` |
| Datasheets | `~/wiki/datasheets/sources/ingest/`, text in `~/wiki/datasheets/wiki/extracted/` |
| ESP DSI driver | `~/.espressif/v6.1/esp-idf/components/esp_lcd/dsi/`, `components/esp_hal_lcd/` |
| Raspberry Pi 5 DSI driver | `raspberrypi/linux`, `rpi-6.18.y`, `drivers/gpu/drm/rp1/rp1-dsi/` |

## The closed list

Each row ends as `WORKS`, `RULED OUT` by a test or source, or `BLOCKED` by one named missing fact and who has it. `TEST READY` means a try decides it.

| Round | Row | Cause | Must be covered before it closes |
|---|---|---|---|
| 1 | 1 | Lane setting in a panel register | At least three Ilitek chips with the `5A A5` scheme from vendor or mainline trees, preferably one chip with both three and four lane tables. Compare byte by byte, check candidates against our dumps |
| 1 | 2 | Lane setting by pin, factory memory or display board | How siblings select it, what the dumps and Raspberry Pi files show |
| 1 | 6 | Built in test picture | Whether a same-scheme source names it, and its value in our dump |
| 2 | 3 | Timing or internal clock tied to four lanes | Every Raspberry Pi table entry that a same-scheme sibling explains. Which match 166.666 MHz, 1000 Mbps, four lanes, and what two lanes need |
| 2 | 4 | Glass not driven | Drive voltages, power-up order, the chip at 0x4f, why 0x23 does nothing |
| 3 | 5 | P4 output differs from the Raspberry Pi 5 | Packet types, sync, blanking, end packets, clock lane, lane timing, from both drivers |
| 3 | 7 | New causes, three at most | Each with evidence and a test that could disprove it |

"Nothing found" counts only with the search terms, places searched, files read and the closest match.

## Tries

Use the format of the files in `tries/`. At most 10 per round, most decisive first, one change per try. Run `./check-bench.sh` after writing them.

- A light sensor reads the glass. Write `photo <expectation>` where a reading is wanted. White must read far above 6.9 lux.
- Read the old value before each write and read it back after.
- A write outside the Raspberry Pi table ends with `src=<source>`.
- `setup` sends the whole table and sleep out. Say if a setting must come before sleep out, and use single `dsiw` lines for that order.

## Budget and report

Work only on the rows of your round. You have 45 minutes. Drop a path that yields no new evidence.

Append a section for your round to `ROUNDS.md`:

1. Rows with state, evidence and source
2. New sources with link, file, line and what they say
3. Tries and the cause each can close
4. Searches without result
5. The one fact that would help most, and who has it

Final message: at most 300 words, with the state of each row, the try files in order, and five claims with exact source lines for checking.
