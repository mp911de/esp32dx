# Can the 10.1 inch Touch Display 2 run on our two DSI lanes?

20 December 2026. No board access was used for this report.

## Verdict

**Not proven, and unlikely.** The ESP32-P4 side works. The panel side has no public source that shows a picture on two lanes.

- Raspberry Pi drives this panel with four lanes only, and its first command after reset already uses four lanes.
- The engineer who answers for the display at Raspberry Pi wrote that they tried a two lane mode, that it goes wrong below about 60 Hz, and that it will never be supported ([launch post, Dave Stevenson, 22 July 2026, 9:25][post]).
- Run 1 used two lanes at 28.8 Hz. That is wrong on both counts he names.

**Missing fact:** how the module is put into two lane mode, and whether that is a register or a fixed pin. Dave Stevenson at Raspberry Pi and Ilitek have it. No public ILI79600A datasheet exists ([kernel list][nodoc]).

**Recommendation:** ask Raspberry Pi first. It costs nothing. The board run below gives a yes or no without that answer, because it tests the lane count with one command before any video.

Marks: **proven** is read in a source or our log. **Inferred** follows from sources by one step. **Unknown** has no source.

Source short names are listed at the end.

## 1. What sets the lane count?

| Claim | Mark | Source |
|---|---|---|
| The P4 has two data lanes and one clock lane | proven | P4 manual p. 2633 |
| The board connector carries only D0, D1, clock, I2C, 3.3 V and ground | proven | Olimex schematic, connector MIPI-DSI1, pins 2 to 15 |
| A 22 pin Raspberry Pi connector has D2 on pins 11 and 12 and D3 on pins 14 and 15. With our 22 to 15 way cable they end nowhere | pins proven, cable inferred | CM4IO p. 11 |
| The 10.1 inch driver asks for four lanes. The 7 inch driver asks for two | proven | RPI10 636-637, RPI7 2927-2933 |
| The 7 inch setup table does not write any lane register | proven | Table comparison below |
| The 7 inch is set to two lanes by a pin or by factory memory | inferred | No command does it, and ILI9881C p. 37 gives the pin |
| The 10.1 inch listens on four lanes straight after reset, before any setup command | inferred | RPI10 446-449 sends its first commands with no low power flag (636). RP1 then sends them in high speed on all four lanes (RP1 467, 491) |
| What makes the 10.1 inch choose four lanes | **unknown** | No register in the table is named or documented |

**What the siblings allow**

| Chip | Lane selection | Source |
|---|---|---|
| ILI9881C (7 inch) | Pin LANSEL, or page 1 register B7h: 03h selects two lanes. Page 4 register 00h picks three or four | ILI9881C p. 37, 207, 226 |
| ILI9882T | Four lanes in the driver, register not named | MAIN 934 |
| IL79900A (nearest sibling) | Three lanes in the driver, register not named | MAIN 949 |

So this family can be built for fewer than four lanes. That does not show that this module can.

**Byte comparison** (script result, all tables parsed from the drivers)

| Compared with our 10.1 inch table | Result |
|---|---|
| Raspberry Pi 6.12, 6.18, 7.0 and mainline 10.1 inch | Identical, 153 commands |
| 7 inch, 190 commands | 9 shared page and register pairs, 0 equal values, 178 only in the 7 inch, 123 only in the 10.1 inch |
| 7 inch pages | 1, 3, 4. Page select is FF 98 81 nn |
| 10.1 inch pages | 0, 1, 2, 3, 5, 6, 8, 0B, 0E, 10, 11, 12, 14. Page select is FF 5A A5 nn |
| IL79900A, three lanes | 3 shared pairs, 1 equal |

The register maps differ. **Writing the ILI9881C value 03h to page 1 B7h on the 10.1 inch would be a guess. This plan does not do it.**

## 2. Do our numbers fit?

Total per frame is (1200+28+10+30) x (1920+238+4+28) = 1268 x 2190 = 2,776,920 clocks.

| | Raspberry Pi | Our run 1 | Proposed A | Proposed B |
|---|---|---|---|---|
| Pixel clock | 166.666 MHz | 80 MHz | 160 MHz | 80 MHz |
| Refresh | 60.02 Hz | 28.81 Hz | 57.62 Hz | 28.81 Hz |
| Line time | 7.608 us | 15.850 us | 7.925 us | 15.850 us |
| Pixel format | RGB888 | RGB565 | RGB565 | RGB565 |
| Lanes | 4 | 2 | 2 | 2 |
| Needed per lane | 1000 Mbps | 640 Mbps | 1280 Mbps | 640 Mbps |
| Set per lane | 1000 Mbps | 1200 Mbps | 1280 Mbps | 640 Mbps |
| Mode | Non-burst, sync pulses | Burst, sync pulses | Non-burst, sync pulses | Non-burst, sync pulses |
| Frame read from PSRAM | n/a | 132.8 MB/s | 265.5 MB/s | 132.8 MB/s |

Needed per lane = pixel clock x bits per pixel / lanes.

| Limit | Result | Mark |
|---|---|---|
| P4 lane rate 80 to 1500 Mbps, pixel clock up to 240 MHz (P4 manual p. 2633) | All columns fit | proven |
| P4 escape clock up to 20 MHz (p. 2655) | 17.8 to 20 MHz, fits | proven |
| 60 Hz in RGB888 on two lanes | Needs 2000 Mbps. Impossible on the P4 | proven |
| 60 Hz in RGB565 on two lanes | Needs 1333 Mbps. Fits the P4 lane limit | proven |
| Exactly 166.67 MHz on the P4 | Not available. Fixed sources are 240 and 160 MHz, and the APLL stops at 125 MHz (IDF `clk_tree_ll.h` 64) | proven |
| Non-burst mode needs lane rate matched to pixel rate (p. 2637) | 160 x 16 / 2 = 1280 and 80 x 16 / 2 = 640, exact | proven |
| Porches | Same counts as the Raspberry Pi mode (RPI10 491-501) | proven |
| Panel limit for lane rate | No published limit. 1000 Mbps is the only rate with evidence | unknown |
| Panel limit for refresh | No number published. Raspberry Pi says it needs 60 Hz overall | 28.8 Hz fails that statement. Whether 57.6 Hz is near enough is unknown |
| PSRAM can feed 265.5 MB/s | Not measured. The run counts underruns | unknown |

The ILI9881C limits of 850 Mbps on two lanes and 550 Mbps on four (p. 298) do not carry over. Raspberry Pi already runs the 10.1 inch at 1000 Mbps on four.

## 3. Order compared with Raspberry Pi

| Step | Raspberry Pi | Ours | Matters? |
|---|---|---|---|
| DSI lanes before reset release | Host starts first (RPI10 582, 603) | Reset released before the bus starts (PORT 604, 642) | Possible. Mainline says lanes must be idle high before reset |
| Power, register 2 bit 0 | Regulator on, then 50 ms (OV10 89-96) | Same write as reset, then 50 ms (PANEL 100-105) | Low |
| Touch reset, register 2 bit 1 | Released separately by the touch driver (OV10 33) | Released in the same write | Low |
| Soft reset to sleep out | At least 120 ms (RPI10 459-464) | 5 ms plus the table, about 8 ms (PANEL 198-210) | Sleep out still took, see below |
| Sleep out, 0x11 | One parameter, 00 (466) | No parameter (PANEL 210) | Low |
| Wait after sleep out | 100 ms (467) | 120 ms (PANEL 214) | No |
| Display on, 0x29 | **Before** video (472) | **After** video starts (PORT 741-747) | Possible |
| Commands | High speed, four lanes (RP1 491) | Low power, lane 0 | They arrive, see below |
| Pixel format | RGB888, 0x3A not sent | 0x3A=55, RGB565 | Accepted, 0x0C reads 05 |
| Video mode | Non-burst with sync pulses (636, RP1 479-489) | Burst with sync pulses (PORT 670) | Possible |
| Clock lane | Runs all the time (RP1 555) | Stops between lines (66 to 69% busy in the log) | Possible |
| Data lanes | 4 | 2 | **Main suspect** |
| Lane rate | 1000 Mbps | 1200 Mbps | Possible |
| Pixel clock and refresh | 166.67 MHz, 60 Hz | 80 MHz, 28.8 Hz | **Second suspect** |
| Backlight | Default 15 of 31, last | Main program 15 of 31, last. Lab 4 of 31, last | Yes for the lab photo |

Setup itself worked: 129 of 129 registers read back equal, and 0x0A went from 08 to 98 (run 1). With the ILI9881C meaning (p. 127) that is booster on, sleep out and normal mode. All of it went in low power mode over lane 0, so **it says nothing about lane count or high speed**.

Registers 2 and 3 of the power chip always read 0x8B. Both Raspberry Pi drivers never read them, so that value has no documented meaning.

## 4. Why dark, and why 0 of 12?

New evidence in run 1:

1. The P4 reported `low-power-receive-timeout` in the first second of video, before the test sent its own reads (log lines 104-106). The panel had already stopped answering.
2. After the restart, **0x41 no longer answered on I2C** before power was touched. It answered again after the power and reset writes (lines 191, 194). 0x41 is the panel chip itself, reached without DSI. 0x4F did the same.

So the panel chip most likely hung or reset. A bad read method in our test alone does not explain point 2. One gap remains: the restart also cut the DSI signals, so video may not be the only trigger.

| Cause | For | Against | Ruled out by |
|---|---|---|---|
| A. Panel expects four lanes and gets two | Sections 1 and 5 | No panel error bit seen | Step 3: a high speed command on two lanes takes effect |
| B. Refresh far from 60 Hz upsets the chip | Raspberry Pi statement | None | Step 5 fails at 57.6 Hz with step 3 passed, or step 7 shows the picture |
| C. Stopping clock lane | RP1 never stops it | 7 inch works with it | Step 2 keeps it running and video still fails |
| D. Lane rate 1200 is too fast | Only 1000 has evidence | P4 allows it | Step 4: commands at 1280 take effect |
| E. Display on sent too late | RPI10 472 | 7 inch works that way | Steps 5 to 7 send it first. Still dark rules it out |
| F. Backlight too dim or off | Lab used 4 of 31 | Does not explain 0x41 | Step 1: Mark sees the dark panel glow |
| G. Our reads fail after any video | No 7 inch log to compare | 0x41 loss | Steps 5 to 7: 0x41 answers but DSI does not |

**Host check for cause A.** I coded the DSI header check code and confirmed it against the ILI9881C example on p. 76 and the standard end packet. Then I sent one command, 0x34, split over two lanes:

| Receiver | Result |
|---|---|
| Two lanes | Accepted |
| Four lanes, open lanes read FF | Every header rejected |
| Four lanes, open lanes read 00 | Header "corrected" into a different command, never 0x34 |
| Three lanes, open lane reads 00 | Never 0x34 |
| One lane | Rejected |

So 0x34 taking effect proves a two lane receiver. How an open lane really reads is unknown, but no case gives 0x34.

0x35 is not safe for this test. With open lanes at 00, a four lane receiver "corrects" it into a valid 0x35. The run therefore counts 0x34 only.

## 5. Has anyone run it on two lanes?

| Finding | Mark | Link |
|---|---|---|
| Raspberry Pi tried it and dropped it: "it goes wrong in weird ways if it's not getting a 60Hz overall refresh rate" | proven statement, no data published | [launch post][post] |
| Documentation: the 10 inch display requires four lanes. Pi 4B and older are incompatible | proven | [documentation][doc] |
| Mainline driver: four lanes | proven | [kernel list][main] |
| Any public success on two lanes | none found | Search on 20 December 2026. This is not proof that none exists |

His remark implies that a two lane mode exists. It does not say how it is selected.

## The board run

One firmware, one flash, about 5 minutes. **Nothing here runs until Mark approves.**

### Exact changes

| # | File | Change | Source |
|---|---|---|---|
| 1 | `panel-lab/main/panel-lab.c` 688 `test` | Replace the flow with the steps below. Keep the summary and restart guard. A failed read no longer restarts the board | Section 4, point 2 |
| 2 | same, 497 `start_bus` | Take lane rate, pixel clock and source as step arguments. Before each new lane rate: `display_panel_close`, delete panel and bus, create the bus, then `display_panel_detect`, so the lanes idle before reset is released | RPI10 582, 603 |
| 3 | same, 503 | `.flags.clock_lane_force_hs = true` from step 2 on | RP1 555, IDF bus.c 112 |
| 4 | same, 547-562 | `MIPI_DSI_VIDEO_NON_BURST_WITH_SYNC_PULSES`, `disable_frame_ack = true`. Porches stay | RPI10 636, P4 manual p. 2637 |
| 5 | same, 548 | Steps 5 and 6: source `MIPI_DSI_DPI_CLK_SRC_PLL_F160M`, 160 MHz, 1280 Mbps. Step 7: default source, 80 MHz, 640 Mbps | Section 2 |
| 6 | same, 584 `show_bars` | `display_panel_on()` before video starts | RPI10 472 |
| 7 | same, 29 | `LOW_BACKLIGHT = 15` | OV10 102 |
| 8 | `panel-lab/main/link.c` | Add a function that sets DCS short writes without parameters to high speed or back to low power. Only 0x34 is sent in high speed | IDF `mipi_dsi_host_ll.h` 438 |
| 9 | `firmware/components/display/board-panel.c` 210 | Wait until 120 ms after the soft reset before 0x11. 10.1 inch only | RPI10 459-464 |
| 10 | `panel-lab/main/verdict.c`, `panel-lab/check-verdict.c` | One verdict per row in the outcome table, tested on the Mac before flashing | This plan |

The setup table does not change.

### Steps

"Alive" means 0x41 answers on I2C and the 12 reads reply. Read 0x05 last in each step, because reading clears it (ILI9881C p. 126).

| Step | Lane rate | What it does |
|---|---|---|
| 1 Control | 1000 | Setup, display off, backlight 15. Low power 0x34, then 0x35 00. 0x0E must go 80, 00, 80 (ILI9881C p. 131). Wait 20 s for Mark to look |
| 2 Clock | 1000 | Clock lane runs in high speed for 5 s, no data. Alive? |
| 3 **Lane test** | 1000 | 100 times: 0x35 00 in low power, then 0x34 in **high speed on two lanes**, then read 0x0E in low power. 00 is a hit, 80 is a miss. Alive? |
| 4 Rate test | 1280 | Same as step 3 |
| 5 Bars | 1280 | 57.6 Hz, colour bars from the P4 for 30 s. Probe 0x41 every second. Stop video, read the 12 registers |
| 6 Frame | 1280 | 57.6 Hz, known test picture from memory for 60 s. Same checks |
| 7 Slow frame | 640 | 28.8 Hz, same picture for 60 s. Same checks |
| End | | Show the fastest step that passed and leave it on |

If step 2 or 3 loses the panel, the run resets it and continues. Steps 5 to 7 run even if step 3 fails, to check that the lane test predicted the video result. A failed stage cannot be read as a pass.

### What each outcome means

First matching row wins. `RESULT` is the new log line.

| Log | Picture | Cause |
|---|---|---|
| `step=1 tear=80/xx/xx` not 80/00/80 | Dark | Control failed. Cable, power or setup. The run proves nothing else |
| `step=1` good, Mark sees no glow | Dark | F. Backlight or its power |
| `step=2 touch=silent` | Dark | C. The running clock alone stops the chip |
| `step=3 hits=0/100 errors>0 touch=answers` `RESULT LANES_REFUSED` | Dark or garbage | **A. The panel sees high speed data but not as two lanes** |
| `step=3 hits=0/100 errors=0 touch=answers` `RESULT HS_NOT_SEEN` | Dark | High speed never reaches the receiver. Four lanes are still possible, since an open lane may block the start. Cable or D1 is the other candidate. If the 7 inch showed its picture through this same cable, only the lane count is left |
| `step=3 touch=silent` `RESULT HS_STOPS_PANEL` | Dark | High speed data itself stops the chip, without video |
| `step=3 hits=1..99/100` | Any | Signal quality on the lanes |
| `step=3 hits=100/100`, `step=4 hits<100` | Any | D. Two lanes work, 1280 is too fast |
| Steps 3 and 4 `100/100`, `step=5 touch=silent` | Dark | Two lanes decode, but video in this mode stops the chip. Near 60 Hz is not enough, so the missing two lane setup is needed |
| Same, `touch=answers replies=0/12` | Any | G. Our reads fail after video. Judge by photo, the error counter is not proven |
| Same, `replies=12/12 05>0` | Wrong or torn | Video packets arrive damaged |
| Same, `replies=12/12 05=00` | Dark, backlight glows | Link is clean, the panel does not draw. Missing two lane setup in the panel |
| Step 5 good, step 6 `underrun-frames>0` | Frame broken, bars good | PSRAM is too slow for 265.5 MB/s |
| Steps 5 and 6 good, step 7 silent or dark | Good at 57.6 Hz only | **B. 28.8 Hz is too slow for this panel** |
| Steps 5, 6, 7 good, `05=00` in each | Good at both | Two lanes work. The run 1 fault was burst mode, the stopping clock, display on order or the 1200 rate. C, D and E are not separated here |

Expected picture:

- **Bars:** eight equal bars across the 1200 pixel side: white, yellow, cyan, green, magenta, red, blue, black.
- **Frame:** white border on all four edges and an even grid. Corners clockwise from the first pixel: red, green, yellow, blue. Counter clockwise means mirrored.

**Pass** only if a photo shows the frame with correct colours, all four edges and the right corner order, and 0x05 reads 00 after that step.

My expectation is `LANES_REFUSED` or `HS_NOT_SEEN`.

### By hand

1. Approve or reject this plan.
2. Tell us if this is the cable the 7 inch display worked with. With power off, check both cable ends and the display power leads. Then power on.
3. Step 1, dim the room: does the black panel glow? Write yes or no.
4. Photograph steps 5, 6 and 7, the whole panel with all four edges. The log prints `PHOTOGRAPH IT NOW`.
5. Note which short edge of the display has the red corner.
6. Say when the main program may go back. It is saved as `storage/panel-lab-runs/main-program-before.bin`, for address 0x90000. The partition table does not change.

## Open decisions for Mark

- Is about 29 pictures per second good enough? Two lanes in RGB565 allow at most 57.6 Hz with the P4's fixed clocks at matched rates.
- Buy or borrow hardware? A Raspberry Pi 5 with its four lane cable would prove that this display is healthy. Nothing here proves that yet.

## Not checked

- The comment by Dave Stevenson was read through a page reader. The direct download returned error 403.
- The ILI79600A behaviour of 0x05, 0x0A, 0x0E, 0x34 and 0x35 comes from the ILI9881C. Step 1 checks 0x0E, 0x34 and 0x35 on the real panel. The meaning of 0x05 stays inferred.
- No 7 inch log with this test exists, so there is no control for reads after video.
- The P4 manual text on p. 2656 gives the clock lane bit the opposite meaning to its register page 2704. The IDF and the Raspberry Pi driver agree with the register page. This plan uses the IDF option, not the bit.
- None of the proposed code has been written or built.

## Sources

| Name | Source |
|---|---|
| RPI10 | Raspberry Pi Linux `rpi-6.18.y`, `drivers/gpu/drm/panel/panel-ilitek-ili79600a.c` |
| RPI7 | Same tree, `panel-ilitek-ili9881c.c` |
| RP1 | Same tree, `drivers/gpu/drm/rp1/rp1-dsi/rp1_dsi_dsi.c` |
| OV10 | Same tree, 10.1 inch Touch Display 2 overlay |
| MAIN | Mainline Linux `panel-ilitek-ili9882t.c` |
| PORT, PANEL | `firmware/components/display/port-p4.c`, `board-panel.c` |
| IDF | ESP-IDF v6.1, `components/esp_lcd/dsi` and `components/esp_hal_lcd/esp32p4` |
| ILI9881C | Version V092, 320 pages, `~/wiki/datasheets/sources/ingest/ILI9881C-3lane-mipi-gramless.pdf`. Second copy V100: `ILI9881C-04.pdf` |
| CM4IO | `~/wiki/datasheets/sources/ingest/raspberry-pi-cm4io-datasheet.pdf` |
| Run 1 | `storage/panel-lab-runs/10inch-run1.txt` |

[post]: https://www.raspberrypi.com/news/a-new-10-raspberry-pi-touch-display-2-available-now-at-80/
[doc]: https://www.raspberrypi.com/documentation/accessories/touch-display-2.html
[nodoc]: https://ratatoskr.run/linux-arm-kernel/2026/08/17388769/t
[main]: https://ratatoskr.run/linux-renesas-soc/2026/09/17548015/t

## Two lane replication

20 December 2026. What a Raspberry Pi engineer would try, built as one self-driving run. No board access was used for this section.

### R1. Raspberry Pi history and Dave Stevenson's words

| Claim | Mark | Source |
|---|---|---|
| The driver has one commit, by Dave Stevenson, four lanes, one mode at 166.666 MHz. No earlier version with fewer lanes or other modes is public | proven | [commit history 6.12][h612], PR [7238][pr7238] (6 commits, no review comments, no force pushes in the timeline) |
| The only later change adds a 13.3 inch panel on the same chip: four lanes, same mode, same flags. Its table shares 121 register pairs with the 10.1 inch, 60 equal, no page 1 B7h | proven | RPI10 rpi_13_inch_init 250, desc 640-646, PR [7862][pr7862], script `tables.py` |
| "We did investigate 2 lane mode, but this display does a load of things within panel based on the video clock (even touch screen polling!)" and it "goes wrong in weird ways if it's not getting a 60Hz overall refresh rate". Never officially supported | proven | [launch post][post], comment 22 July 2026 9:25 |
| The touch driver says the controller "doesn't generate touch data whilst the display is disabled" and resets touch only after the panel is prepared | proven | RPi `ilitek_v3_ts_i2c.c` 292-294, 531-557 (follower resume) |
| On a Pi with two lanes at 1000 Mbps in RGB888 this mode runs at most 30.0 Hz. That is the failure he describes | inferred | Calculation below |
| 166.666 MHz is 4 lanes x 1000 Mbps / 24 bits. The 238 line front porch then gives 60.02 Hz. The front porch looks like the padding used to reach 60 Hz | inferred | RPI10 491-501 |
| Forum: no 6by9 post on lanes or two lane mode in the launch thread | proven for that thread | [thread p1][t1], [p2][t2] |
| Mainline drives the same table in low power mode (MIPI_DSI_MODE_LPM) with display on before video. Raspberry Pi sends it in high speed. Both say four lanes work | proven | MAIN 920-923, rpi_10inch_init 136-335, RPI10 636 |

### R2. Siblings and lane registers

| Chip, panel | Lanes | What differs | Source |
|---|---|---|---|
| ILI79600A, Raspberry Pi 10.1 and 13.3 inch | 4 | Nothing about lanes in either table | RPI10 |
| ILI9882T, Starry 1200x1920 | 4 | VFP 68, VS 2, VBP 10, 165.28 MHz, 60.15 Hz | MAIN 887-898, 926-937 |
| IL79900A, Tianma 1600x2560 | 3 | Uses DSC compression (PPS, page 17h). That is how it fits three lanes. Not usable for us | MAIN 689-767, 949 |
| ILI9881C, 7 inch | 2 | Pin LANSEL=1 selects 2 lanes. Page 1 B7h LANSEL_SW_EN, LANSEL_SW. Page 4 00h MIPI_LANE_SEL. Mainline RFC writes B7h=03h for two lanes | ILI9881C V102 p. 22, 38, 198, 217; [RFC patch][rfc] |

Vendor kernels and device trees: no ILI79600A or ILI7960x panel found outside Raspberry Pi and mainline (web search, 20 December 2026). Datasheets: none public for ILI79600A, ILI9882T or IL79900A. New in ingest: `ILI9881C-0D_DTS_V102.pdf` (newest ILI9881C revision, same lane register as V092).

**Still missing:** the ILI79600A two lane setting. The ILI9881C register is on a chip with a different page key (98 81 against 5A A5) and a different register map. It does not go in.

### R3. 60 Hz on two lanes in RGB565

Script: `scratchpad/twolane/tools/timing.py`. P4 DPI clock = source / integer divider (IDF `esp_lcd_panel_dpi.c` 259-270). Sources: 160 and 240 MHz. 240 MHz needs 1920 Mbps per lane, over the 1500 limit. So 160 MHz is the fastest matched clock.

| Mode | Pixel clock | Total | Refresh | Line | Lane rate | Frame read |
|---|---|---|---|---|---|---|
| Raspberry Pi, 4 lanes RGB888 | 166.666 | 1268 x 2190 | 60.02 Hz | 7.608 us | 1000 | n/a |
| Pi, 2 lanes RGB888 at 1000 Mbps | 83.333 | 1268 x 2190 | 30.01 Hz | 15.216 us | 1000 | n/a |
| P4 stock porches | 160 | 1268 x 2190 | 57.62 Hz | 7.925 us | 1280 | 265.5 MB/s |
| **P4 60 Hz, VFP 151** | 160 | 1268 x 2103 | **60.00 Hz** | 7.925 us | 1280 | 276.5 MB/s |
| ILI9882T sibling | 165.28 | 1374 x 2000 | 60.15 Hz | 8.313 us | 992 (4 lanes) | n/a |

- 160 MHz / 60 Hz = 2,666,667 clocks. With htotal 1268 that is 2103.05 lines. VFP 238 - 87 = 151.
- Cutting horizontally instead needs htotal 1218 with the stock 2190 lines. That leaves 8 clocks for both porches. Not possible.
- 60 Hz in RGB565 on two lanes needs at least 1106 Mbps per lane with zero blanking. So 1000 Mbps, the only rate with evidence, cannot carry 60 Hz. 1280 is the matched rate.
- At 1280 Mbps the lane byte clock is 160 MHz, equal to the pixel clock. Porches convert 1:1 with no rounding. Each porch carries at least 20 bytes, over the 10 byte packet overhead.
- What the sources allow: this chip has only one sourced mode. VFP 151 and the 7.925 us line sit inside the family range (VFP 68 to 238, line 7.6 to 8.3 us). **Inferred, not proven for this chip.** Step 9 runs the stock porches at 57.6 Hz to separate the two.
- PSRAM: 276.5 MB/s average, 320 MB/s during the active line, against 800 MB/s raw for 200 MHz x16 DDR. Not measured. Bars come from the DSI host, so a frame-only failure points at memory.

### The run as built

This replaces the step table of "The board run" above. One flash, about 7 minutes, no restart between steps. Each step powers the panel off and on, sends the unchanged table, sets backlight 15 of 31, and logs one `STEP n` line: replies, 0x0A, 0x0E, 0x05 (read last), touch ack, valid touch packets, bad checksums, finger packets and position, underruns, host errors, lane test hits, verdict. A crash resumes at the next step marked CRASHED, at most 3 boots. Code: `main/steps.c` (one row per step, every knob written out), `main/verdict.c`, `main/packet.c`.

All steps: 160 MHz (PLL_F160M), 1280 Mbps, two lanes, RGB565, commands in low power (mainline does the same).

| Step | Change, cumulative | Source | Picture |
|---|---|---|---|
| 0 control | Setup only. 0x0E must read 80, 00, 80 around 0x34 and 0x35 00. Touch info read | ILI9881C p. 131, touch driver ili_v3_init | None, 20 s look |
| 1 stock-60hz | Today's host path at 60 Hz: burst, clock stops, display on after video, 5 ms reset, bus after reset | port-p4.c, R3 | Bars |
| 2 lane-test | 100 x 0x34 in high speed on two lanes | RPI10 636 (no LPM), section 4 | None |
| 3 non-burst | Non-burst with sync pulses, no frame ack | RPI10 636, RP1 479-489 | Bars |
| 4 clock-hs | Clock lane always high speed | RP1 555 | Bars |
| 5 on-before | 0x29 before video | RPI10 472 | Bars |
| 6 rpi-reset | 120 ms soft reset to sleep out, 0x11 with 00, 100 ms | RPI10 446-467 | Bars |
| 7 bus-first | Lanes idle before power and reset | RPI10 582, MAIN 835 | Bars |
| 8 touch-reset | Touch reset after panel ready, 150 ms | touch driver 531-545, OV10 33 | Bars |
| 9 stock-porches | Step 8 at VFP 238, 57.62 Hz | RPI10 491-501 | Bars |
| 10 frame | Step 8 at 60 Hz, test picture from PSRAM | R3 | Frame, stays on |

Not a register step: no source gives the ILI79600A two lane setting, so the run cannot test one. It tests everything else that is sourced.

### What each outcome means

First matching row wins. Each row is a case in `check-verdict.sh`.

| Verdict | Log | Cause |
|---|---|---|
| CRASHED | board restarted in the step | P4 side. Step has no data |
| P4_FAILED | bus, video or setup call failed, or stall | P4 side, not the panel |
| CONTROL_FAILED | step 0, 0x0E not 80/00/80 or no replies | Cable, power or setup. Nothing else proven |
| NO_TOUCH_CHIP | step 0, 0x41 silent | Panel chip not powered or not reached |
| HS_STOPS_PANEL | step 2, 0x41 silent after | High speed data alone stops the chip |
| LANES_REFUSED | step 2, 0 hits, 0x05 > 0 | Panel sees high speed but not as two lanes |
| HS_NOT_SEEN | step 2, 0 hits, 0x05 = 0 | Receiver never decodes high speed. Four lane receiver or D1 |
| SIGNAL_QUALITY | step 2, 1 to 99 hits | Lane signal quality, or 1280 too fast |
| TWO_LANES_DECODE | step 2, 100 hits | Receiver decodes two lanes |
| PANEL_HUNG | 0x41 stops answering during video | Video in this mode stops the chip |
| READS_FAIL | 0x41 answers, fewer than 12 replies | Our reads fail after video. Photo decides |
| MEMORY_TOO_SLOW | step 10 underruns > 0 | PSRAM cannot feed 276.5 MB/s |
| LINK_ERRORS | 12 replies, 0x05 > 0 | Packets arrive damaged or misdecoded |
| NO_TOUCH_DATA | clean link, 0 valid touch packets | Panel's internal timing not running (touch polling follows the video clock) |
| CLEAN_NO_FINGER | clean, packets, no finger | Clean. Finger not seen, maybe not touched |
| CLEAN | clean, packets, finger | Clean. Photo decides the picture |

Overall: `RESULT CLEAN_AT_STEP n` names the first clean step, and step 9 alone clean says the shorter front porch hurts. Otherwise `RESULT FAILED` names the last step, its verdict, the lane test verdict and the missing fact.

### By hand during the run

1. Before power on: check both cable ends and the display power leads.
2. Step 0, `LOOK NOW` (20 s): dim the room. Does the black panel glow? Note yes or no.
3. Each `PHOTOGRAPH IT NOW` (25 s, step 10 60 s): photograph the whole panel with all four edges, no finger on the glass.
4. Each `TOUCH NOW` (10 s): hold one finger on the panel until `TOUCH DONE`.
5. Step 10: note which short edge has the red corner.
6. Send the log and photos. The summary repeats every 15 s after the run.

### Not checked

- Bars steps log `-` for measured Hz and underruns. The host pattern gives no frame event.
- After step 10's reads the video restarts so the picture stays. Untested.
- The ILI9881C meanings of 0x05, 0x0A, 0x0E carry over by inference only.

## Remote bench

20 December 2026. The firmware now waits for commands and runs nothing by itself. The step run above is still there as `run from=0 to=10`. A crash in it is marked CRASHED and no longer continues by itself. No board access was used for this section.

### Use

```
cd panel-lab
alias bench='~/.espressif/tools/python/v6.1/venv/bin/python bench.py'
bench cameras
bench --journal ../storage/panel-lab-runs/bench1.jsonl --camera 3 try tries/1-pixels-on.try
bench --journal ../storage/panel-lab-runs/bench1.jsonl send --expect "0a is 9c" --rules-out "display off" "dsir speed=lp cmd=0a len=1"
bench --journal ../storage/panel-lab-runs/bench1.jsonl seen "black, backlight on" --file IMG_1234.jpg
bench --camera 3 replay ../storage/panel-lab-runs/bench1.jsonl --name 1-pixels-on --times 2
```

- The journal holds one JSON line per request, reply, log line, wait, photo, expectation and excluded cause.
- A replay starts at the last `power state=off` of the named try, or of the whole journal. It lists every reply that differs.
- `power state=off` sets 0x45 register 2 to 0. That holds both chip resets and does not cut the supply. For a true cold start, pull the display power lead first.
- Only one program may hold the port. Stop `log.py` before.
- Without `--camera` each `photo` line prints `LOOK NOW`, waits `--look` seconds and leaves an entry for Mark. Add what he saw with `seen`.

### Camera

Nothing to install. `ffmpeg` is on this Mac and lists its own cameras and the iPhone (Continuity Camera). Put the iPhone on a stand, whole panel with all four edges in view, room dim, no reflections. The first use asks for camera access for the terminal program. No frame was taken while building this.

### Commands

Request: `number command key=value ...`. Reply: `#R number ok key=value ...` or `#R number err kind=... why=...`. The tool adds the number. Addresses, registers and data are hexadecimal, all else decimal. `src=` must come last and takes the rest of the line.

| Command | Arguments | Notes |
|---|---|---|
| `ping`, `status` | | Uptime. State, and which of 0x45, 0x41, 0x4f acknowledge |
| `power` | `state=on` or `off` | Off also closes video and bus |
| `touchreset`, `touchinfo` | | Both as in the Raspberry Pi touch driver |
| `busopen`, `busclose` | `lanes` 1 to 2, `mbps` 80 to 1500, `clocklane` hs or stops | |
| `setup` | `reset` 5 or 120, `colmod` none, 55, 66 or 77 | Soft reset, table, sleep out |
| `dsiw` | `speed` lp or hs, `cmd`, `data` | Guarded, see below |
| `dsir` | `speed` lp or hs, `cmd`, `len` 1 to 97 | Works with video on |
| `phytime` | `reg` 60 to 65 or 70 to 74, optional one byte `data`. 35 and 55 take 00 or 01, 44 is read only | P4 transmitter timing. 35 and 55 swap the two wires of the clock and of lane 1 (names from `rp1_dsi_dsi.c` 146 to 149). Lost when the bus closes |
| `hostreg` | `reg` 08, 2c, 94, 98, 9c, a0, a4 or cc, optional 4 byte `data` | P4 host dividers, end packet, clock lane, switch times, transmitter reset, stop wait, skew calibration. Other bits and the lane count are refused |
| `hdmichip` | nothing, or `reg` 08, 41 or 03 with one byte `data` | LT8912B on the same wires. Shows its registers before and after. 08 takes 00 or ff, 41 changes only in bit 0, 03 only in bit 7 |
| `i2cw`, `i2cr` | `addr`, `data`, or `addr`, `len`, `reg` for 0x45 | Only 45, 41, 4f |
| `video`, `videostop` | `mbps`, `clock` in Hz, `mode` burst, pulses or events, `format` 565, 666 or 888, `pattern` bars, hbars, ber, frame or white. Optional `hfp hsync hbp vfp vsync vbp ack width` | Raspberry Pi porches when left out. 666 works with the host patterns only |
| `light` | `level` 0 to 31 | |
| `touch` | `count` 1 to 600 | Valid packets, finger, first raw packet |
| `errors`, `regs` | | Error bits and names, cleared by reading. `regs` adds all P4 DSI host and bridge registers |
| `run` | `from`, `to` 0 to 10 | The step run |

### What the firmware refuses

| Rule | `src=` lifts it |
|---|---|
| Lanes, lane rate, backlight and 240 MHz limits above | no |
| Pixel clock that is not 160 or 240 MHz over a whole number | no |
| Video that needs more than the lane rate, or non-burst video without a matched lane rate | no |
| I2C writes except 0x45 registers 2 and 3, and 0x41 and 0x4f | no |
| I2C messages that the Raspberry Pi touch driver does not send | yes |
| DSI writes while the page is unknown | no |
| DSI writes that are no standard command on page 0, no table value for that page, and no value read back from that register | yes |

`check-bench.sh` tests the parser, the guard, the whole Raspberry Pi table and every file in `tries/` on the Mac.

### Why link clean and nothing drawn

| Rank | Cause | For | Against | Try |
|---|---|---|---|---|
| A | Panel does not draw 16 bit pixels | Raspberry Pi and mainline send RGB888 only (RPI10 probe, MAIN 921 to 950). Their two lane test in RGB888 gave a fault, not a black panel (launch post, inferred) | ILI9881C accepts 16, 18 and 24 bit. In step 1 the panel did not report an unknown data type | 4, 5, 6, 7 |
| C | 1280 Mbps is too fast for pixel data | ILI9881C allows less per lane when pixels are smaller: on two lanes 566 Mbps in 16 bit and 850 in 24 bit (V102 p. 299). Scaled to the 1000 Mbps this panel takes on four lanes, 16 bit on two lanes ends near 1030 Mbps or 129 MHz (inferred). We sent 160 MHz | 100 of 100 short commands at 1280, 0x05 stayed 00 | 5 |
| D | Glass, its drive voltages or the setup | Nothing has ever been seen on this glass | 0x0A reads 9c, booster and display on (ILI9881C p. 131) | 1 |
| B | Pixel path inside the panel is set for four lanes | Four lanes in every source, launch post | Commands decode on two lanes | 4. Left over when all others fail |
| G | Receiver loses the stream once video runs | Commands were only tested without video | 0x05 stayed 00 | 3 |
| H | 0x05 does not count during video, so "clean" is empty | Meaning taken from the ILI9881C | None | 2 |
| E | Second chip at 0x4f is not running | The touch driver starts a master at 0x41 and a slave at 0x4f (408 to 441, 599) | 0x4f answered in run 1 | 8 |
| F | Sync events needed | Not tried | Raspberry Pi uses pulses | 9 |

Run the files in `tries/` in their number order. Try 1 needs no working video, so it decides first if the fault is in front of or behind the pixel path. Tries 2 and 3 need no eyes. Each file holds its commands, the expected result and what that rules out.

**Already excluded by run 3**

| Cause | Why |
|---|---|
| Host bars are no real video | Step 10 sent a frame from memory at a measured 60.06 Hz, 0 underruns |
| Panel asleep, display off, all pixels off | 0x0A 9c and 0x0D 00, read by ILI9881C meaning |
| Burst, stopping clock lane, order, porches | Steps 1 to 9 |
| End packets | Our host and RP1 both send them (IDF bus.c 120, RP1 `DSI_PCKHDL_CFG`) |
| Another power rail to switch on | The regulator driver knows only both resets and the backlight. The overlay's fixed regulator is the same bit 0 |

**Limits of these tries**

- RGB888 fits at 43.2 Hz at most with the stock porches and the P4's fixed clocks (120 MHz, 1440 Mbps). Black in tries 4 to 6 does not exclude A, because Raspberry Pi says this panel needs 60 Hz. Only try 7 tests A at 60 Hz, at a pixel rate that cause C may forbid.
- If C is right, 60 Hz on two lanes is out of reach. 129 MHz gives 46 Hz with the stock porches.
- 18 bit output is set by hand in the P4 registers. The IDF has no call for it. Never seen working.
- "No touch data" in run 3 is weak evidence. Only step 0 sent the touch driver's start messages. Every try now sends `touchinfo` before `touch`.
- 0x05, 0x0A, 0x0D, 0x0E, 0x22 and 0x23 carry the ILI9881C meaning.

**Missing fact if 1 is white and 4 to 9 stay black:** how the ILI79600A sets its pixel path to two lanes.

### Transport

| Way | State |
|---|---|
| Lines over USB serial | Built. Does all commands. Round trip not measured on the board |
| OpenOCD over the same USB cable | `openocd-esp32` v0.12.0-esp32-20260831 with `board/esp32p4-builtin.cfg` is installed. Reads P4 registers only, not the panel. Not measured |
| Wi-Fi or Ethernet | Not built. Needs a network stack in the test firmware and gives nothing the cable lacks |

Measure both with the DSI bus open. Run `jtag` last, since attaching a debugger may stop the chip. It checks that the firmware kept running.

```
bench rtt --count 1000
bench send --expect "bus opens" --rules-out "none, transport test" "busopen lanes=2 mbps=1000 clocklane=hs"
bench jtag --count 1000
```

[h612]: https://github.com/raspberrypi/linux/commits/rpi-6.12.y/drivers/gpu/drm/panel/panel-ilitek-ili79600a.c
[pr7238]: https://github.com/raspberrypi/linux/pull/7238
[pr7862]: https://github.com/raspberrypi/linux/pull/7862
[t1]: https://forums.raspberrypi.com/viewtopic.php?t=399731
[t2]: https://forums.raspberrypi.com/viewtopic.php?t=399731&start=25
[rfc]: https://lkml.iu.edu/hypermail/linux/kernel/2504.3/01243.html
