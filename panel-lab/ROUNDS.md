## Round 1

| Row | State | Evidence and missing fact |
|---|---|---|
| 1 | BLOCKED | Tianma writes 06:3e=62 first. Both local dumps show 63. Ilitek must confirm the field and the two-lane encoding. |
| 2 | BLOCKED | The host selects its own lanes. No exposed board selector found. Raspberry Pi has the module strap and factory configuration specification. |
| 6 | BLOCKED | No named internal pattern control in the matching drivers. Ilitek has the BIST command definition. Its dump value is unknown. |

### Sources and comparison

- [Linux panel-ilitek-ili9882t.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/panel/panel-ilitek-ili9882t.c#L68) lines 68-77 distinguish ILI9882T FF 98 82 from IL79900A FF 5A A5. Lines 913-924 and 941-953 bind Pi four lanes and Tianma three lanes to their init functions. Line 1057 sets host lanes. Lines 752-759 enable DSC on Tianma, a second difference that prevents attributing changes to lane count alone.
- [Pi panel-ilitek-ili79600a.c](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/gpu/drm/panel/panel-ilitek-ili79600a.c#L60) lines 60-62 use the same key. Lines 633-645 set both sizes to four lanes. Lines 68-244 match Linux lines 142-324 byte for byte, 152 ordered commands including page selects, 384 bytes excluding transport framing. These are the same Pi table under two driver names. No independent proof of identical silicon.
- [Linux panel-ilitek-ili7836a.c](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/panel/panel-ilitek-ili7836a.c#L65) lines 65-89 and 262 use four lanes. Private writes 08:c8=62, 21:a4=38, 23:85=15 and 22:e1=01. Only 08:c8 is in dump range, 00 both times. Same data byte at another address gives no support for a lane field.
- [Pi overlay](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/arch/arm/boot/dts/overlays/vc4-kms-dsi-ili79600-10-1inch-overlay.dts#L22) lines 22-33,59,91-93 and [regulator](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/regulator/rpi-panel-v2-regulator.c#L28) lines 28-29 expose resets, no named lane pin. [Pi documentation](https://github.com/raspberrypi/documentation/blob/master/documentation/asciidoc/accessories/touch-display-2/about.adoc#L416) line 416 requires four lanes. Neither this requirement nor unchanged reset values distinguish straps, factory settings and writable defaults.

Tianma against Pi, Linux lines 696-750 versus 142-324. Compared complete payloads at equal page and command, retaining last write. Only three of 24 Tianma commands overlap 131 Pi addresses. All three are single bytes. 02:5e matches, 10:12 and 10:14 differ (213,277,280 versus 705,736-737). Both also vary between four-lane Pi sizes. No assignment of consecutive registers to long payloads.

Hex below, Tianma / Pi 10 / Pi 13 / regs-default.json / regs-setup.json in ../storage/panel-lab-runs. Dash means omitted. 17:20 is a 93-byte payload (714-724), first byte only shown and readable.

    06:3e 62 -- -- 63 63
    01:b0 00 -- 22 33 33
    02:1b 00 -- 00 00 00
    02:5d 00 -- -- 00 00
    02:5e 40 40 40 40 40
    05:9e e9 -- -- 89 89
    07:29 01 -- -- 80 80
    17:20 00 -- -- 00 00
    06:91 45 -- -- 01 01
    16:03 4b -- -- 00 00
    16:04 73 -- -- 00 00
    16:05 df -- -- 00 00
    16:00 01 -- -- 00 00
    10:12 8c 34 20 0a 34
    10:14 3c bb c6 50 bb
    10:15 3d -- -- 50 50
    10:1d fc -- -- 00 00
    10:25 9d -- -- 00 00
    0e:c0 18 -- -- 03 03
    0e:2a 0e -- -- 00 00
    0e:38 cd -- -- 62 62
    0e:80 53 -- -- 00 00
    0e:81 0e -- -- 00 00
    1e:61 5c -- -- 00 00

### Try 1

tries/r1-1-tianma-3e.try tests rows 1 and 2 only for a writable byte and immediate HS effect. Linux 696-697 writes 62 before sleep out. Both dumps lines 1544 and 1607 give page 06 and value 63. Low bits fit lanes minus one in two observations. No source for 61. No setup because main/rig.c 270-300 resets and exits sleep.

Run only with baseline 00:3e=00 and 06:3e=63 (default lines 65 and 1607). Stop on unexpected baseline. Page selects are navigation, verified by reading 3e. If HS selection already fails before the change, discard HS comparison. A transition from HS reading 63 to 00 while LP reads 62 implicates reception. Reading 62 via HS selection too leaves pixel-only selection open. Check reset restores 63. No picture expected in sleep. No outcome proves a two-lane encoding or excludes a physical strap.

### Searches without result

Searched GitHub commit metadata for LCM with ili7807s, ili7806s, ili9883c, ili9882q, ili7836, ili9882t and il79900a. Further panel queries rate limited. Scanned 35 downloaded C, header and DTS files for 5A A5 including hex and space-separated forms. Exact paths in temporary /private/tmp/iliRoundOne/urls. DRM panel trees included MotorolaMobilityLLC/kernel-mtk, oppo-source/android_kernel_oppo_mt6833, NothingOSS/android_kernel_5.15_nothing_mt6886 and mt6789-transsion/android_kernel_devices_modules-6.12. OnePlusOSS/android_kernel_oneplus_mt6893 listing yielded no candidate. No matching key there.

Closest exclusions were [Oppo ILI7838](https://github.com/oppo-source/android_kernel_oppo_mt6833/blob/oppo/mt6833_s_12.1_oppo_k10_5g/drivers/gpu/drm/panel/oplus21015_tianma_ili7838_1080p_dsi_cmd.c#L114) line 114 FF 78 38, [Motorola SPRD ILI7806S](https://github.com/MotorolaMobilityLLC/kernel-sprd/blob/ef2a5ede95550ce59180a6f1a327bcf47ab37c59/arch/arm64/boot/dts/sprd/lcd/lcd_ili7806s_truly_mipi_hdplus.dtsi#L28) line 28 FF 78 07, [G35 ILI9883C](https://github.com/android-kernels/motorola-sprd-andriod-14-release-uoa34/blob/8f11f1b118491222f54c06e49caf2535d709fa8d/arch/arm64/boot/dts/sprd/lcd/lcd_ili9883c_txd_120hz_mipi_hd.dtsi#L28) line 28 FF 98 83 and [Realme EVEN](https://github.com/Badmaneers/kernel_realme_even-6.6/blob/04a7c17e35545c84395081fc0521a6ad043285ec/drivers/gpu/drm/oplus/oplus_panel/panel-realme-even.c#L123) line 123 FF 98 82.

Searched the three matching drivers for lane, strap, OTP, MTP, BIST, self-test and pattern. Closest named visual operation is display on (ILI7836A lines 79-83). No identified generator. HANDOFF.md records all-pixels-on 0d=10 with black glass. That is no BIST identification.

Most useful fact from Ilitek is whether ILI79600A 06:3e controls video lane count and what value selects two lanes.

## Overseer results after round 1

Round 1 accepted. Five claims checked, none invented.

| Test | Result |
|---|---|
| 06:3e set to 62, 61 or 60 after setup | Stays written, returns to 63 after reset |
| Two host lanes, video running, 06:3e at 63, 62, 61, 60 | Panel executes fast commands 5 of 5 at every value |
| One host lane, video running, same four values | Panel executes 0 of 5 at every value |
| Long fast packet (page select), two lanes, video running | 5 of 5 at 63 and at 61 |
| Any fast packet without video | 0 of 5, panel reports start-of-transmission and start-sync errors. Run 3 got 100 of 100 with the lanes opened after reset. Cause of the difference unknown |
| Glass with white video, 06:3e at 63, 62, 61, 60 | Black, 6.5 lux |

Row 1: 06:3e written after setup is RULED OUT as a lane switch. Still open: 06:3e written before sleep out, and any other register.

The receiver accepts two lanes as they are. The fault is behind it.

Registers were also read while video runs: `../storage/panel-lab-runs/regs-video-a.json` and `regs-video-b.json`. Compare them with `regs-setup.json`. A byte that changes with video shows what the panel measures or detects.

Register reads during video, pages 00 to 0e, 10, 12 and 14 compared twice: only page 07 registers 09 and 0a ever differ. Sampled with 07:03 to 07:0d at five video settings: 0 changes in 20 samples without video, 6 changes in 30 samples with video (09: ee, seen as e8 and c2. 0a: 4d, seen as 45, ff, f7, d3). Some block inside the panel is active only while two lane video runs. Meaning unknown.

**Stricter safety rule from the owner, replaces the one in HANDOFF.md where it is stricter:** no write that could change a drive voltage (VGH, VGL, AVDD, AVEE, VCOM, gamma supply) or permanent memory, and none to a register that cannot be told apart from those. Reading is fine. An unsourced value may be proposed only for a register whose purpose a source shows, marked `UNSOURCED VALUE`, one change per try.

## Round 2

| Row | State | Deciding evidence still missing |
|---|---|---|
| 3 | BLOCKED | Ilitek's ILI79600A scan clock source and lock condition. The receiver accepts fast commands on two lanes. That leaves video line acceptance open. |
| 4 | BLOCKED | Ilitek's scan enable status definition. Neither the command latch nor the touch packet establishes gate pulses or analog output. |

### Timing

[Pi panel-ilitek-ili79600a.c](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/gpu/drm/panel/panel-ilitek-ili79600a.c#L490-L501) 490-501,612,633-638 gives 166.666 MHz, 1268 by 2190 total, 131.440 kHz lines, 60.018 Hz, four lanes RGB888. Nominal continuous payload budget per lane is pixel MHz times bits per pixel divided by lanes. That gives 999.996 Mbps, or 1999.992 on two. Even active pixels alone at 60 Hz need 1658.88 per lane on two. At Pi timing packed 18 bits needs 1499.994 and 16 needs 1333.328. These are arithmetic rates, no proof of format support. main/specs.c 21-25,34-65 caps at 1500 and requires integer division of 160 or 240 MHz. The bench cannot reproduce the exact clock.

Pi lines 68-245 end on page zero with TE on and parameter 00. The same-key [Linux table](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/panel/panel-ilitek-ili9882t.c#L142-L324) 142-324 duplicates the Pi sequence. Round 1's only Tianma overlaps (696-750) are 02:5e=40 and 10:12,14=34,bb on Pi versus 8c,3c on Tianma. No field names there. The latter pair varies even at identical Pi totals and lane counts (Pi 490-518,633-645). No private entry demonstrably encodes any of the three targets. No transfer of DSC settings or guessed PLL bytes.

Compared all common sampled addresses in regs-setup.json, regs-video-a.json and regs-video-b.json. Only 07:0a differs, 4d/4d/b8. The overseer's longer sampling also catches 09. Activity alone cannot identify lock. The [Pi engineer](https://www.raspberrypi.com/news/a-new-10-raspberry-pi-touch-display-2-available-now-at-80/) cited in INVESTIGATION.md 278 links touch to video timing. A specific possibility is that compensating for 160 MHz with VFP 151 restores frame rate while removing 87 blank lines available for touch. The old 60.001 Hz result tests frame rate alone poorly as a proxy for scan timing.

### Pi versus bench, in dependency order

1. [MCU regulator](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/regulator/rpi-panel-v2-regulator.c#L16-L29) 16-29,66-94 clears register 2 and exposes LCD and touch reset bits. [Overlay](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/arch/arm/boot/dts/overlays/vc4-kms-dsi-ili79600-10-1inch-overlay.dts#L29-L39) 29-39,57-66,89-96 puts bit 0 behind a shared fixed regulator with 50 ms startup and bit 1 behind active-low touch reset. No separate panel reset GPIO there. ../firmware/components/display/board-panel.c 94-105 asserts both, waits 20 ms, releases both together, waits 50 ms.
2. Pi panel 433-471 enables power, calls optional reset with 20 microsecond waits, selects page zero, soft resets, calls fsleep(5) despite a 5 ms comment, sends table, waits to 120 ms from reset, sends 11 00, waits 100 ms then 29. main/rig.c 22-27,270-303 actually requests 5 ms and optionally adds 3a before sleep out. reset=120 colmod=none otherwise follows that order.
3. [Pi ilitek_v3_ts_i2c.c](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/input/touchscreen/ilitek_v3_ts_i2c.c#L599-L641) 599-641 creates a slave client at 4f, enables IOVCC, waits 10-100 us, enables shared VCC and waits 100 ms. Overlay names only VCC here. Probe order relative to panel prepare is not established.
4. Touch 390-443 releases reset, waits 150 ms (26), sends 10 10 to master, opens access with 25 62 10 18, sends 040010=01 and 041003=00 on slave then repeats open and that pair on master. It checks master scratch 051024, reads 04009c and 040098 on both then master OTP and analog IDs. No slave ID acceptance check. bench1.jsonl 476-484 shows scratch echo, two slave zero words and master bytes 000a00f0,96070000 in the separate diagnostic. ACK and zeros cannot distinguish inaccessible ID from inactive slave. No evidence that 4f switches glass power.
5. Touch 445-465,477-489 resets again, reads protocol via f6 22 then 22, reads 97 bytes via 2f, sends f2 00 03. At panel prepared, 531-555 releases, waits 1 ms, asserts 5 ms, releases, waits 150 ms and sets 17 ms polling (24). No explicit cascade restart in that init sequence. main/rig.c 132-169 implements the pulse and info separately. bench1.jsonl 672-681 uses reset before video, info after video, skips probe diagnostics. Pi does info during probe and pulses again on prepare. The overlay even offers disable_touch at 128. No demonstrated mandatory touch unlock.

### Firmware and glass

[Motorola ilitek_v3_ic.c](https://github.com/MotorolaMobilityLLC/motorola-kernel-modules/blob/df9767e77a5450c421538e323dccb1d5213aa50a/drivers/input/touchscreen/ilitek_v3_mmi/ilitek_v3_ic.c#L601-L665) 601-627 identifies 10 10 as **stop cascade sync**, 10 11 as start. Lines 636-665 put the Pi open bytes in ICE access. Lines 41-42 distinguish sense and sleep controls. [ilitek_v3.h](https://github.com/MotorolaMobilityLLC/motorola-kernel-modules/blob/df9767e77a5450c421538e323dccb1d5213aa50a/drivers/input/touchscreen/ilitek_v3_mmi/ilitek_v3.h#L811-L838) 811-838 names cascade enable 71062 and slave ICE exit control 181062, 1054-1056 names PID, OTP and analog ID. Cascade disabled at 196 in that configuration. These are sibling clues only. No ICE, restart or unknown register writes proposed.

[ilitek_v3.c](https://github.com/MotorolaMobilityLLC/motorola-kernel-modules/blob/df9767e77a5450c421538e323dccb1d5213aa50a/drivers/input/touchscreen/ilitek_v3_mmi/ilitek_v3.c#L1066-L1080) 882-898,1066-1080 and header 910,927,999,1011-1033 fit f2 00 03 as new format, demo, signal data. This describes the request. Pi touch 99-132,460-475 and bench1.jsonl 680 decode AP and MP 140.0.7.0 above Pi AP minimum 140.0.6.0 (55), core 2.2.0.3, 1200 by 1920. Lines 681,682,685 retain a 72-byte sample both during and after video. Sum 17664 modulo 256 is zero. Bytes 4-70 are ff. Pi 223-233 would skip such slots in 5b. Pi 323-346 and main/packet.c 3-11 discard 5e before checksum. Neither no finger nor sleep, gesture, ICE, stale data or live scanning follows from that ID. A valid empty-looking fallback report while waiting for scan sync is a hypothesis. A changing coordinate payload under touch would challenge it.

Local ILI9881C-0D_DTS_V102.pdf sections 3.2.6-8 and 5.3.15 (pdftotext -layout lines 920-932,9522-9535) separate line latch and source conversion, gate sequencing at VGH/VGL and DC supply. ALLPON selects white in sleep out without changing other status. Concept only. A stalled row sequencer or suppressed source output can explain 0d=10 with black glass. No measured VGH, VGL, AVDD, AVEE, VCOM or gamma supply here. Pi touch 292-294 describes dependence of touch on display. The reverse dependency remains unproven.

### Tries in order

Use bench1.jsonl 672-681 as RGB565 white control. Keep the same held finger for raw comparisons. Each touch count=1 preserves one sample. Compare raw bytes, lux and errors. Ignore parsed finger count for 5e.

1. tries/r2-1-live-reset.try moves the touch pulse after video starts. Tests whether reset release needs running scan timing.
2. tries/r2-2-full-blank.try returns to control reset order and changes only VFP 151 to 238. Tests blanking alone at 57.618 Hz.
3. tries/r2-3-line-time.try changes horizontal blank from try 2 as one timing profile, 68 to 18 pixels split 6/4/8. At 1218 total this gives 131.363 kHz and 59.983 Hz while retaining Pi vertical intervals. Tight packet budget, discard on timing errors. Black cannot exclude silent line rejection.

White far above 6.9 lux establishes working drive under that condition. Clean black rejects only sufficiency of that recipe. No private writes. check-bench.sh could not link in firmware/build. Same compiler flags and sources in /private/tmp/panelR2 passed all tries, zero failures. No board run.

### Searches and missing fact

Searched Motorola motorola-kernel-modules drivers/input/touchscreen/ilitek_{v3,mtk,mtk_v3}_mmi headers and core, IC, touch and MP sources for 0x5e, PACKET_ID, cascade, display on/off, DDI power and LCM off. Closest high resolution report is 5b, 72 bytes. LCM off tests in ilitek_v3_mp.c 359-367 give no scan enable definition. Pi and matching Linux tables give no named drive interlock. No ILI79600A datasheet in local Ilitek search.

Most useful fact from Ilitek is which read-only ILI79600A status field reports why gate scanning is inhibited after sleep out and display on.

## Overseer results after round 2

Sources of the five claims checked, none invented. The checksum sum was recomputed by hand, 17664.

| Test | Result |
|---|---|
| r2-1 touch reset during live video | Black, touch packet unchanged |
| r2-2 vertical front porch 238, 57.618 Hz | Black, touch packet unchanged |
| r2-3 short horizontal blank, 59.983 Hz | Black, touch packet unchanged, but P4 reported pixel-buffer-full, so this one is not a clean result |
| 06:3e at 63, 62, 61 written before the table and sleep out | Kept, black at all three. Backlight adds 3.0 to 3.1 lux each time |
| Ten more video settings: RGB565 and RGB888, burst, pulses, events, 960 to 1500 Mbps, 43 to 64 Hz | All black, touch packet unchanged. Three of the ten had P4 pixel buffer errors, one had panel start-sync |

06:3e is RULED OUT as a lane switch.

New source, https://github.com/raspberrypi/linux/issues/7833, logs of a working 10.1 inch panel on a Compute Module 4:

- Second touch address 4f reads zero there too, and the master IDs hold the same bytes as ours. So our zeros are normal.
- Same touch firmware, 140.0.7.0.
- During touch: first byte 5b, last nine bytes carry data, for example 0a 0a 00 40 00 2f 04 02 d6.
- When touch freezes while the picture still works: first byte 5e, tail 0a 08 00 40 00 2f 04 00 00.
- Ours: first byte 5e, everything after the header ff, tail ff too. Neither working state looks like this.

Inference, not proven: our touch firmware never gets a running display scan. The tail bytes are a candidate sign of scanning that needs no light.

## Round 3, final

| Row | State | Evidence |
|---|---|---|
| 5 | BLOCKED | Same DCS table, different transport. Pi native RGB888 needs more bandwidth than P4 supplies. Two-lane video acceptance unknown |
| 7 | TEST READY | One new cause for empty touch metadata. Its link to black glass remains unproven |

### Row 5, programmed stream

Pi sources are [panel-ilitek-ili79600a.c](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/gpu/drm/panel/panel-ilitek-ili79600a.c#L633), [rp1_dsi.c](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/gpu/drm/rp1/rp1-dsi/rp1_dsi.c#L352), [rp1_dsi_dsi.c](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/gpu/drm/rp1/rp1-dsi/rp1_dsi_dsi.c#L464) (RP1 below) and [drm_mipi_dsi.c](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/gpu/drm/drm_mipi_dsi.c#L934). Under ~/.espressif/v6.1/esp-idf/components, Bus and DPI mean esp_lcd/dsi/esp_lcd_mipi_dsi_bus.c and esp_lcd/dsi/esp_lcd_panel_dpi.c. HAL means esp_hal_lcd/mipi_dsi_hal.c.

Expanded page macros to ff 5a a5 nn and TE to 35, prefixed each command with its length and compared panel 68-245 with ../firmware/components/display/ili79600a-10inch.inc 1-153 in order. All 539 storage bytes equal. Exclude 153 length bytes on wire. Round 1 stopped before TE. Of 386 DCS bytes, 133 pairs use short writes, 18 page selects and two 24-byte E0/E1 commands use long writes.

VC0 header bytes in hex before ECC. Long payload follows ECC, then CRC. DRM 934-942, RP1 611-622, HAL 155-182 and esp_hal_lcd/include/hal/mipi_dsi_types.h 22-48. No wire capture.

| Phase | Pi | P4 |
|---|---|---|
| Page zero and soft reset | 39 04 00 + ff 5a a5 00, 05 01 00, fsleep(5) | Same bytes, 5 ms |
| Init | 39 04 00 + ff 5a a5 01, 15 00 42, 15 01 11 etc. Long 39 18 00 + E0 or E1 and 23 bytes. Ends 15 35 00 | Identical. Control adds 15 3a 55. colmod=none omits it |
| Exit sleep, display on | 15 11 00 at earliest 120 ms from reset, wait 100 ms, 05 29 00 | reset=120 same. reset=5 uses 05 11 00, waits 120 ms |
| Command transport | HS, no requested ACK. BTA enabled | setup LP, command ACK and BTA enabled. Control 29 LP. Diagnostic 06 reads add turnarounds |
| Video | Non-burst sync pulses, four lanes RGB888 | Control non-burst pulses, two lanes RGB565. Events and burst already tried |
| Line payload | 3e 10 0e then 3600 bytes after ECC | 0e 60 09 then 2400. Packed 666 gives 1e 8c 0a then 2700. RGB888 same header as Pi |
| Clock | Continuous HS, LPCLK_CTRL 1, nominal 999.996 Mbps/lane | clocklane=hs continuous, 1280 Mbps/lane. Auto permits stopping |
| Data LP permission | HBP off, HFP on, VSA/VBP/VFP/VACT on, LP commands off | Both horizontal and all four vertical permissions on, LP commands on at DPI creation |
| End | HS EoTp enabled, type 08 | HS EoTp enabled, LP EoTp disabled |

Panel 445-473,490-501,611-613,633-637 requests exactly VIDEO and VIDEO_SYNC_PULSE. [Overlay](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/arch/arm/boot/dts/overlays/vc4-kms-dsi-ili79600-10-1inch-overlay.dts#L57) 57-58 selects VC0. rp1_dsi.c 352-365,395-405 passes channel, lanes, format, flags and message options. DRM 456-457, RP1 467-495,599-608 distinguish requesting ACK from permitting turnaround. RP1 writes GEN_VCID, no explicit DPI_VCID write found, video VC0 assumes reset default. P4 main/rig.c 225-239,270-303,393-412 zero-initializes both channels. main/panel-lab.c 169-179 and main/link.c 68-75,99-102 set speed and ACK. Bus 109-120, DPI 294-320 and esp_hal_lcd/esp32p4/include/hal/mipi_dsi_host_ll.h 571 distinguish clock, LP and EoTp.

Expected pulse line phases are HSS 21, sync blanking, HSE 31, back porch, one pixel packet, front porch. Vertical start/end IDs 01/11. Event mode omits separate horizontal end, RP1 472-489 treats burst as events, P4 explicitly requests burst with pulses. Blanking packet ID 19, null size and chunk count zero on both. LP permission allows leaving HS where time fits. EoTp marks HS transmission end, no evidence of one per line. Exact sync substitution, blanking lengths, filler, EoTp bytes beyond type and actual stops cannot be recovered from these register writes.

RP1 464-469,488-490,511-544,555-556 uses 32 > 24 to clear HBP LP. Integer byte clocks HSA/HBP/line = 7/22/951, active payload 900, residual 22 before overhead. VSA/VBP/active/VFP = 4/28/1920/238. P4 control 10/30/1268, active 1200, residual 28, vertical 4/28/1920/151 (bench1.jsonl 676-679, HAL 259-289, DPI 321-330). Active RGB888 alone needs 1658.88 Mbps/lane at 60 Hz on two, above main/specs.c 42-48.

LP to HS / HS to LP in byte clocks. RP1 250-257,289-290,310-315,324-327,525-532 indexes actual PLL MHz truncated. At 1000 MHz clock 135/51, data 111/37. At 999 clock 130/49, data 107/35. P4 clock 128/46, data 104/50 (Bus 114, esp_hal_lcd/esp32p4/include/hal/mipi_dsi_phy_ll.h 234). Neither individual horizontal porch fits a full data round trip. Vertical blank lines have room. HBP permission alone is a weak lead.

### Row 7 and tries in order

[Issue 7833 comment 7552333469](https://github.com/raspberrypi/linux/issues/7833#issuecomment-7552333469), raw body lines 7-8 and 59-60. Counted all ten bracketed samples. Reads say 72 but show only 64 bytes. Zero-based 55-63 are 0a 0a 00 40 00 2f 04 02 d6 for the first 5b and 0a 08 00 40 00 2f 04 00 00 for frozen 5e. Bytes 64-71 unknown there. Our bench1.jsonl 681 has ff at 4-70 and a4 at 71. Compare the same offsets. A structured report can coexist with frozen touch.

1. tries/r3-1-no-touchinfo.try. Hypothesis that post-reset report configuration causes empty metadata independently of scanning. [Pi touch](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/input/touchscreen/ilitek_v3_ts_i2c.c#L445) 445-465,531-555 configures during probe then pulses reset on prepare. main/rig.c 148-169 includes f2 00 03 in touchinfo. Omit only touchinfo from the standard pre-video reset sequence (bench1.jsonl 666-681, same readbacks as r2-2 with control VFP 151). Same held finger. Two clean 5e with ff reject necessity of that transaction. Structured bytes with black weaken the scan proxy. Read failure inconclusive. Require white far above 6.9 lux for drive.
2. Row 5, firmware only, no file. Test whether per-write ACK turnarounds interrupt setup. Around setup only suppress command ACK via main/link.c 102, preserve BTA and restore ACK on every exit. Keep LP, all bytes and control timing unchanged. Verify 0a and errors before interpreting lux. Clean black rules out removing ACK alone. Do not move private writes to unverified HS transport given pre-video failures.

No new panel register writes. check-bench.sh could not link in firmware/build. Same flags and sources in /private/tmp/r3.21Nn passed all tries, zero failures. No firmware change or board run.

### Searches and final blockers

Searched RP1 host and PHY files and IDF Bus, DPI, HAL and LL for VCID, EOTP, LPCLK, VID_MODE, switch_time and blanking. Closest evidence is timer and permission programming above. Searched issue comments for 5b/5e and compared bench1.jsonl touchinfo ordering. No definition of offsets 55-63 there.

| Open row | Exact missing fact and owner | Lowest-cost hardware bypass or check |
|---|---|---|
| 1 | Ilitek, documented two-lane video selector if any. 06:3e closed | Use existing Pi 5 four-lane output |
| 2 | Raspberry Pi, factory lane strap state and routability | Inspect unpowered module routing against vendor pinout |
| 3 | Ilitek, accepted scan clock range for two-lane video | Use existing Pi at native timing |
| 4 | Ilitek, read-only gate scan enable indication | Compare accessible TE on working Pi and P4 with borrowed scope if exposed. TE alone cannot prove gate drive |
| 5 | Ilitek, does this module accept any two-lane pixel stream within 1500 Mbps/lane, and exactly which format and timing | Existing Pi 5 and four-lane cable bypass P4. Borrow DSI analyzer for actual packet comparison |
| 6 | Ilitek, safe internal pattern command and readback | Use Pi white screen as external glass control |
| 7 | Ilitek touch firmware team, what populates bytes 55-63 | Capture same module on existing Pi via I2C tracing with video running and stopped while touch remains powered |

Most useful is row 5's accepted two-lane mode. No demonstrated P4-only hardware workaround. Pi bypasses give a picture outside the two-lane goal.

## Overseer results after round 3, final

Sources checked: HBP low power, EoTp on both sides, and the 64 shown bytes of issue 7833. None invented. My round 2 note compared the wrong offsets, Codex corrected it to 55-63.

| Test | Result |
|---|---|
| r3-1 without touchinfo | Black. Touch header changes from 5e0048f9 with ff to 007984f9 with zeros |
| Touch packets, touchinfo before, never or after the reset, each with and without video | Packet depends only on the order. With and without video it is the same in all three orders |
| Glass, white video against no video, same six runs | Backlight adds 3.07 lux in every run. White video adds nothing |

The touch firmware shows no reaction to our video. Not yet compared with the same packets on a working Pi 5 in the Pi's order.

Not run: row 5 try 2, setup without ACK requests. It needs a firmware change and a flash.

## Round 4, the chip's own firmware

Read from working memory 00000 to 2ffff over I2C 0x41 with `fwdump.py`, twice, 136 of 196608 bytes differ, all in data memory. No flash read: every flash read in the Motorola driver first writes key 66aa55. Dumps stay local in `../../rpi-touch-display-2-drivers/ILI79600A-Firmware/touch-memory-a.bin` and `-b.bin`. Processor: Andes NDS32 little endian, gp 22f20, instruction table 11b10.

| Finding | Evidence |
|---|---|
| Firmware uses fixed display registers 05:17, 05:4b, 05:4c, 0b:be, 02:3f, 14:f0 only | All 13 call sites of aa0a and aac6. Commands d1 and d2 can pass any address from I2C |
| So the touch firmware does not select the lane count | Same |
| It is stuck before its first calibration | Stack 73ee, 72e4, 6f8a in every sample, with and without video. State 21a78 is 2 |
| Correction: the dump itself stopped it, so this row and the next say nothing about normal running | `fwdump.py` line 29 sends 10 10 (stop cascade sync) before reading. In the firmware, 10 10 sets 22c08 to 1 (`e6b2` to `e6e4`), 10 11 clears it, and `c662` waits while it is 1. Both dumps hold 22c08 = 01 |
| It restarts because d91c returns 0 | 71060 bit 10 is 1, 02:3f is 00, 0b:be is e0, 48008 bit 10 is 0, 21a82 is 0 |
| 48008 bit 10 is the display interrupt, named d2t_ddi_int in ilitek_v3.h | 0 in every sample: idle, two lane video, stopped |

48008 bit 10 is a candidate light free sign that the display runs. Not confirmed on a working panel.

Next: `tries/r4-1-half-line.try`. Line time of the Pi, 7.61 us, with 600 pixels in RGB888. Full lines at that time do not fit on two lanes. Needs the new `width` setting, built, not flashed.

### Round 4 results, and a correction that reopens rows 1 and 3

**The two lane proof was wrong.** `link_speed(true)`, send, `link_speed(false)` in `main/run.c` lane_test and `main/panel-lab.c` do_dsi_write changes the speed back while a packet may still be queued. Inference from the code and the results below: on a busy link the packet leaves in low power and arrives. So 100 of 100, and 5 of 5 during video, prove nothing about fast reception.

| Test on an idle link, panel has power | Result |
|---|---|
| Fast command, two lanes or one, 500, 1000, 1280 Mbps | 0 hits, panel reports start-sync, often start-of-transmission |
| 06:3e at 63, 62, 61, 60, written right after reset, checked asleep and awake | 0 of 5 each, start-sync each time |
| Five video settings with replies on | Start-of-transmission and start-sync in 10 of 10 samples each, no ECC or checksum error |
| Pi line time 7.61 us, 600 pixels, 1000 Mbps burst, no P4 error | Black, 48008 bit 10 clear |
| Link opened before or after panel power | No difference |

No fast packet from the P4 is shown to have reached this panel. Two causes fit: the receiver expects four lanes, or it cannot lock on the P4 start of burst. A fast command on an idle link is the light free test for both.

All 256 values of 06:3e, approved by the owner, panel asleep, 500 Mbps, panel power cycled after each value: no fast command arrived with two lanes and a running clock, two lanes and a stopping clock, or one lane. Every value read back as written. So 06:3e alone does not open the receiver in these three settings.

Next: the start of burst timing in the P4 transmitter, registers 60 to 65 and 70 to 74, with the values from the Rockchip driver for the same register layout (dw-mipi-dsi-rockchip.c 512 to 534). ESP-IDF never writes them. The bench has a `phytime` command for it, and `dsiw` now waits until the packet has left before it changes the speed back.

### Burst timing result

0 of 240 fast commands arrived: 300, 500, 800 and 1000 Mbps, one and two lanes, running and stopping clock, each with stock timing, Rockchip timing, data zero at 250 and 400 ns, and data prepare at 70 ns. Every case reported start-sync.

The test is valid at 500 Mbps. All 11 timing registers read back as written, the packet had left before the speed changed back, the same command sent slow arrived with no error, and nothing sent gave no error.

Still open: the receiver waits for four lanes, or the cable or a data line is bad. Other P4 transmitter settings, such as signal level, are not tested. The control that is missing is another panel taking fast packets through this same cable.

### Assumption tests, meaning written down before any run

Shared premise of every failed try: this panel takes fast packets on two lanes from this P4 through this cable.

**1. Two lanes, on the Raspberry Pi 5.** `pi/two-lane.sh` builds the Pi's own driver with 16-bit colour, setup in slow mode, and a fast command check before the picture. It replaces the first version, which ran at 30 Hz, where the Raspberry Pi post says two lanes fail. Patch applies to 6.12 and 6.18. Not compiled yet.

| Run | Rate per lane | Refresh |
|---|---|---|
| `install 4` | 667 Mbps | 60 Hz |
| `install 2` | 1333 Mbps | 60 Hz |
| `install 2 125000`, only if the second is black | 1000 Mbps | 45 Hz |

| Four lanes | Two lanes | Meaning |
|---|---|---|
| Picture, fast 5/5 | Picture | Assumption true. The fault is the P4 or its cable |
| Picture, fast 5/5 | Black, fast 5/5 | Two lanes receive, the video mode is wrong. Still open |
| Picture, fast 5/5 | Black, slow 5/5, fast 0/5 in both two-lane runs | Assumption false for this setup table. Stop direct drive |
| Picture, fast below 5/5 | Any | The fast check is no good on the Pi. Only a picture counts |
| Black | Skip | No control. Says nothing |

**2. P4 signal and cable.** The 7 inch has another connector size, so one test cannot cover both.

| Part | Test | Good | Bad |
|---|---|---|---|
| P4 signal, board connector, the check itself | 7 inch with its own cable, `bench.py link 7-inch` | RECEIVES on two lanes. The same check on the 10.1 inch was REJECTS | REJECTS. The P4 or the check is at fault, not the 10.1 inch |
| Clock and second lane wires of the 10.1 inch cable | Multimeter, cable out at both ends | All four wires connect and none touches a neighbour | The cable explains the failure |

Slow commands use lane 0 only, so nothing so far has tested the clock and lane 1 wires. A broken clock wire alone would give what we see, also with one lane.

| Signal | 15 pin end, Olimex schematic | 22 pin end, CM4IO p. 11 |
|---|---|---|
| Lane 1 | 2, 3 | 5, 6 |
| Clock | 5, 6 | 8, 9 |
| Lane 0 | 8, 9 | 2, 3 |

The check selects page 0 with FF 5A A5 00. The 7 inch chip opens its pages with FF 98 81 nn (ILI9881C V102, 5.3.49), so this does not match its key, and it starts on page 0 anyway.

**3. The P4 must drive the panel directly: owner's decision, 2026-12-20. No more hardware is added.** The routes below are closed and stay only as a record.

| Route | Cost, seen 2026-12-20 | Extra delay | What could fail |
|---|---|---|---|
| Pi 5 shows `screen.jpg` from the P4 over Ethernet. | None, needs a network cable | 40 to 60 ms plus the polling gap, inferred | P4 network rate and emulator slowdown not measured |
| Pi 5 captures the board's HDMI, X1301 | 36.30 GBP | One user filmed 166 ms with a similar board | Our 1280x1024 at 60 Hz is above the Olimex limit |
| TC358870 HDMI to DSI board | 99 USD | Under one frame, inferred | Has no scaler, the board's HDMI cannot give 1200x1920 at 60 Hz |
| CrossLink FPGA board | About 210 USD | Under one frame, inferred | Own FPGA work, needs fast P4 packets |
| LT9211 DSI to DSI chip | Unknown | Under one frame, inferred | Bare chip, own board, needs fast P4 packets |

Baseline 2026-12-20, `bench.py link 10-inch`: REJECTS at 640 and 1000 Mbps on two lanes and one, slow control good.

### Correction: what is really closed

Root cause of the wrong conclusions: `lane_test` in `main/run.c` switched the link back to slow before the packet had left, so "100 of 100" counted slow packets. `main/verdict.c` then called it TWO_LANES_DECODE although the panel reported an error. Every picture test was judged as if fast packets arrived.

Every recorded video mode was judged that way. A black result from those runs rules out nothing about that mode. This table replaces the "ruled out" notes above.

| Setting | State now | Why |
|---|---|---|
| Pixel format, refresh, line time, porches, sync mode, half width | Open | Black while no fast packet is shown to arrive |
| Touch reset order, display on order, full blank | Open | Same |
| 06:3e, all 256 values, panel asleep, 500 Mbps | Closed for an idle link | Fast command with a working slow control |
| Burst timing: stock, Rockchip, zero 250 and 400 ns, prepare 70 ns | Closed for these values | Idle link, 240 of 240 refused. Four of the five also during video at 960 and 1000 Mbps, errors stay, black |
| Other burst values | Closed for the 540 tries of round 5, idle link, clock lane stopping | Each of the 11 registers alone in 8 or 9 steps, and prepare against zero |
| Escape clock and slow to fast switch times (50, 104, 46, 128 in ESP-IDF) | Closed for the values of round 5, idle link, 500 and 1000 Mbps, two lanes | RP1 and long times, divider doubled |
| P4 output level and termination | Never tried | Close to a voltage setting, owner decides |
| Sending the panel setup in fast mode, as the Pi does | Its first command, the page select, never arrived, 0 of 80. The rest was not sent | Round 5 |
| HDMI chip LT8912B on the same wires | Open. It ignored the power-down writes, so it was never switched off | Round 5 results |
| Cable and second lane | Open | No other panel has taken fast packets through this cable |

## Round 5, the HDMI chip and what was never tried

No fast command has arrived. All tries below used the old firmware. Slow control good and `settled=1` in each.

| Test | Tries | Arrived |
|---|---|---|
| Timing sweep, 500 and 1000 Mbps on two lanes, 500 on one, clock lane stopping. 11 registers alone, plus 9 by 9 data prepare and data zero | 3 x 180 | 0 |
| The same sweep at 500 Mbps on one lane, three more times | 540 | 0 |
| Clock post, register 65, ten values in random order, 5 power cycles | 10 x 25 | 0 |
| Page select sent fast as the very first packet after panel reset, as the Pi does | 80 | 0 |
| 0x35 sent fast. A four lane receiver with open lanes at 00 would take it | 80 | 0 |
| Read request sent fast | 80 | 0 |

The last three ran at 500 and 1000 Mbps, two lanes and one, clock running and stopping, stock and Rockchip timing, 5 power cycles each.

**The 2 settings without an error did not repeat.** They were 65=21 and 65=24, one after the other. Both reported an error in 25 of 25 repeats, the same as their neighbours, and all 540 repeats of the sweep reported one.

### HDMI chip

| Fact | Source |
|---|---|
| The LT8912B sits on the same clock, lane 0 and lane 1 wires as the panel connector, with no switch | Olimex schematic Rev D, U12 pins 1 to 4, 7, 8 |
| It is always powered and out of reset | Same, VR1, R85, C105 |
| It answers on the shared I2C bus, GPIO7 and GPIO8, at 48, 49 and 4a | `board-lt8912b.c` 110, `board-i2c.c`. Not yet read by the bench |
| The bench never sets it up. The main program does so only for HDMI. A P4 restart does not reset it | `main/CMakeLists.txt`, `port-p4.c` 736, schematic |
| 41 bit 0 is "MIPI Rx Power Down", 3d is off and 3c is on | Digi `lt8912.c` 273 and 291. Espressif `esp_lcd_lt8912b.c` and the Runyee driver use bd for sleep, Espressif uses bc for wake |
| 03 = 7f holds the "MIPI RX logical reset" | Digi `lt8912.c` 276 |
| 49:10 = 01 is "term en" | Espressif `esp_lcd_lt8912b.c` 314. No source writes an off value |
| Receiver state after power on | Not documented. `hdmichip` reads it |

| Option | Receiver | HDMI output | Inputs high impedance, 100 ohm off |
|---|---|---|---|
| Receiver off, 41 bit 0 | Documented off | Unchanged | Not documented |
| Digi sleep: 32=a0, 33=00, 41 bit 0, 08=00 | Documented off | Documented off | Not documented |
| Runyee standby, 19 registers | Same bit | Not explained | Not documented. Not built, it adds only unexplained writes |
| 49:10 = 00 | Inferred only | Unchanged | Inferred only. Not built, owner decides |

Read-back shows the register value. It cannot show the state of the pins. The unused lane 2 and 3 inputs and the audio and reference clock inputs are not connected on the board, so software cannot tie them.

The only certain off state is RESET_N held low or the 1.8 V removed. The board gives software neither.

### P4 setup against Linux and the P4 manual

| Item | ESP-IDF | Linux, manual |
|---|---|---|
| Rate range and clock multiplier | Written after the transmitter is released | Written while it is held in reset (P4 manual 44.6.2, `rp1_dsi_dsi.c` dphy_init) |
| Burst timing 60 to 74 | Never written | Rockchip writes them, RP1 does not |
| Data and clock switch times at 1000 Mbps | 50, 104 and 46, 128 | RP1: 37, 111 and 51, 135. ESP-IDF is below RP1 for going fast |
| Same at 500 Mbps | Same numbers | RP1: 24, 63 and 36, 79 |
| Wire swap 35, 45, 55 | Never written | RP1 writes 0 |
| Output level, bias and termination | Defaults | Rockchip writes 20, 21, 22. Owner decides |

### Test of the new build, meaning written down before any run

`fast_test.py read`, then `hdmi`, then `link`, then `link --asleep`. Each ends with the panel off and the HDMI chip as it was found. Two lanes, three slow controls and three fast commands per check, panel power cycled before each.

`hdmi` runs at 640 and 1000 Mbps: chip untouched, receiver off, restored, Digi sleep, restored.

| Outcome | Meaning |
|---|---|
| Arrives only with the receiver off or the chip asleep | The HDMI chip is the cause. Go for the picture with `tries/r5-1-hdmi-receiver-off.try` |
| Arrives only when asleep, not with the receiver off | HDMI output or chip clocks are the cause, not the receiver alone |
| Never arrives, 41 bit 0 read back as 1 | This change did not fix it at these rates. It does not prove that the inputs were high impedance |
| Never arrives, 41 bit 0 not 1 | Says nothing |
| 41 bit 0 already 1 at the start | The receiver was off all along, so an active receiver did not cause the old failures |
| Arrives untouched | The old failures came from something that the new build or a board power cycle changed. Repeat before any claim |
| A slow control fails or the chip does not answer | No result |

`link` runs 14 settings at 500 and 1000 Mbps, clock running and stopping.

| Setting that arrives while stock does not | Meaning |
|---|---|
| Transmitter restart, with or without Linux timing | ESP-IDF sets the transmitter up in the wrong order for this panel |
| RP1 or long switch times, stop wait | The host starts data before the lanes are ready |
| Escape divider doubled | The slow clock before the burst was too fast |
| Clock lane LP-11 at panel reset | The panel needs to see the clock lane start after its reset |
| No end packet, skew calibration | Named by the setting |
| Clock or lane 1 wires swapped | The cable crosses that pair |
| Only all as Linux | More than one is needed. Split it next |
| None | Not these values, at these rates, on an idle link. Four lane receiver, cable, and P4 output level stay open |

### Round 5 results, new build on the P4

No fast command arrived, 0 of 342. Every check had 3 of 3 slow controls and `settled=1`, two lanes, idle link, panel power cycled before it. The panel always reported start-sync, mostly with start-of-transmission. No picture was tried.

| Run | Conditions | Fast commands that arrived |
|---|---|---|
| `hdmi` | 640 and 1000 Mbps, clock running, 5 states of the chip | 0 of 30 |
| `link` | 500 and 1000 Mbps, clock running and stopping, 14 settings, 52 cases | 0 of 156 |
| `link --asleep` | Same. The chip was not asleep, so this only repeats `link` | 0 of 156 |

The settings were really in place: the transmitter clock unlocked in reset and locked again after it, and all 11 timing registers, 35 and 55 read back as written after the release.

**HDMI chip as found:** 03 = ff. 08, 31, 32, 33, 3e, 3f, 41, 9a to 9f, c1 and 49:10, 11, 13 = 00. Same before, between and after all runs.

**The power-down did not take.** The chip acknowledged 41 = 01 and the Digi sleep writes, but 41 and 32 read 00 afterwards. So the three way comparison says nothing about this chip.

Hypothesis, not tested: the chip ignores these writes while its clocks are off. 08 reads 00, and every driver writes 08 = ff first ("enable clk gating", Digi `lt8912.c` 272) before it writes 41. The bench refuses 08 = ff, so this test needs a new build.

As found, the "term en" bit 49:10 reads 0. That speaks against a switched on 100 ohm resistor, but it is weak: with the clocks off a 00 may not be the real state.

Ready without a new build: `hdmichip reg=03 data=7f`, the receiver reset, then back to ff. Not run, because the chip already ignored other writes.

## Round 6, the HDMI receiver with its clocks on

Same question as round 5: does the HDMI chip block fast packets. Built, not flashed, not run.

| Step | Write | Source |
|---|---|---|
| Clocks on | 08 = ff, first of all writes | Digi `lt8912.c` 272 "enable clk gating", before 41 in 273. Mainline `lontium-lt8912b.c` 55, before 41 in 84 |
| Receiver off | 41 bit 0 = 1, so 01 from the found 00 | Digi 273 and 291, 3c "Power On" and 3d "Power Down". Espressif `esp_lcd_lt8912b.c` 696 and 689, bc and bd. Both pairs differ in bit 0 only |
| Clocks off | 08 = 00, after the receiver is off | Digi 292, after 41 in 291 |
| Back to found | 08 = ff, 41 as it read with clocks on, 08 = 00 | Reverse order |

- 41 = 3d is not used. No source says what bits 2 to 5 do, and Espressif puts 41 under "EQ" (line 305).
- The Digi write 32 = a0 is dropped. Its on and off values, a1 and a0, differ in bit 0 only (279, 289). 32 and 33 already read 00, and 33 = 00 is "Disable HDMI output" (290).
- 49:10, the termination bit, is only read.

`fast_test.py hdmi`, 640 and 1000 Mbps, two lanes, clock running: untouched, clocks on, receiver off with clocks on, receiver off with clocks off, restored. A check with the receiver off runs only if 41 bit 0 reads 1.

| Outcome, written down before the run | Meaning |
|---|---|
| Arrives only while 41 bit 0 reads 1 | The HDMI receiver is the cause. Repeat 5 times, then `tries/r5-1-hdmi-receiver-off.try` |
| Arrives as soon as the clocks are on | The chip's state matters, but not its receiver power |
| Arrives only with receiver and clocks off | The running chip clocks disturb, or the receiver lets go only then |
| Never arrives, 41 bit 0 read 1 | This power-down does not fix it at these rates. The pins may still load the wires, no register shows that |
| 08 does not read ff | The chip ignores all writes. Says nothing about the wires |
| 08 reads ff, 41 bit 0 stays 0 | The guess about the clocks is wrong. Says nothing about the wires |
| 41 bit 0 is 1 at the start or once the clocks run | The receiver was off already. An active receiver did not cause the old failures |
| Arrives untouched | Something else changed since round 5. Repeat before any claim |
| A slow control fails | No result |
| `RESTORE FAILED` | Cut the board power. That resets the chip |

`fast_test.py link --receiver-off` repeats the 14 settings of round 5 with the receiver off. A setting that arrives there but not in `link` needs both changes. None arriving closes these pairs only, at 500 and 1000 Mbps on an idle link.

## Panel flash read

The panel's flash was read with command `41` of its own firmware, which only reads.
`flash_read.py` sends no other touch command.

| Check | Result |
|---|---|
| Known block at `3dc00` against the saved memory | 80 of 80 bytes equal |
| Lower half of the flash, 256 KB, read twice | 0 bytes differ |
| Flash size, blocks read above 256 KB | 512 KB, sampled blocks repeat from `080000` |
| Upper half, `040000` to `07ffff`, read once | Every byte ff, empty |
| Same command to `4f` | No valid answer, so any flash of a second chip is unread |
| Pi setup table in the flash, stored as values or as register and value pairs | Not found |
| Default display registers in the flash, runs of 6 bytes, pages 00 to 1f | Not found |
| Control: a planted copy of each | Found |

The flash holds the touch firmware, its settings, timing tables and a product ID.
No display register settings were found, so the lane setting is probably not in this flash.
Settings stored in another form would be missed.
The panel's one-time memory was not read.

The files are `../../rpi-touch-display-2-drivers/ILI79600A-Firmware/panel-flash-a.bin` and `-b.bin`, local only.

### Second program and block 37000, decoded

The second program starts at flash `1fe00` and shares `124` to `1ec3` with the main firmware. Its header names that range. The decoded files are in `../../rpi-touch-display-2-drivers/ILI79600A-Firmware/touch-decoded/second` and `block-37000`.

| Found | Evidence |
|---|---|
| The touch processor reaches the display registers over an internal path, by page and register | Main `aa0a` writes, `aac6` reads. Second program `54b2` and `5584` |
| Touch command `D2` page register reads one, `D1` page register value writes one | Main `e398` to `e3ca` |
| Display registers used by the firmware: 00:10, 11, 28, 29, 01:b6, 02:3f, 05:17, 4b, 4c, 0b:be, 0e:07, 11:b7, 14:f0 | All calls of those four routines |
| Block 37000 uses no display register | No call of those routines |

None of these registers is known to select lanes, and 06:3e is not among them.
`D1` can write any display register, so it stays unused.

`D2` works on the panel. `reg_read.py` read pages 00 to 1f, registers 00 to fe, each twice, right after power on and touch reset.
0 values differ from the dump over the display link (`regs-default.json`) and 0 differ between the two reads.
So the zeros in that dump are not caused by the display link.
The answer is ready at once, can be read once, and has no checksum.

### Round 6 results, HDMI chip

`fast_test.py hdmi` stopped because 41 read 00 after 41 = 01. 08 = ff did read back. The published drivers write 41 and never read it, so the read-back may not work at all.
The power-down was then sent without relying on the read-back. Two lanes, 640 and 1000 Mbps, clock running, 3 fast commands per case, slow controls good.

| State of the HDMI chip | Read back | Fast commands that arrived |
|---|---|---|
| Untouched | Yes | 0 of 6 |
| 08 = ff, 41 = 01 | 08 yes, 41 no | 0 of 6 |
| Same, receiver logic in reset, 03 = 7f | 03 yes | 0 of 6 |
| Same, 08 = 00 | 08 and 03 yes | 0 of 6 |

None of these states helped. The logic reset may leave the input resistors connected, and the power-down is not confirmed, so the chip is not fully cleared.
The chip reads as found and the panel is off.

The fast command check has never passed on any panel from this P4. The 7 inch display with its own cable has not been run through it.

**Control, reported by Mark on 2026-12-20:** the 7 inch display worked perfectly on this same board. The firmware drives it at 720 x 1280, two lanes, 1000 Mbps, RGB565.
So the P4 sends fast data that a panel can receive, over this board connector, with the HDMI chip on the same wires.
What differs for the 10.1 inch: its cable, its receiver, and the lane count its driver asks for, four instead of two.

### Search for other chips and more flash

Reads only, over debug access with the touch processor paused, and with `D2`.

| Looked at | Result |
|---|---|
| Flash ID, command `9f` | `ef 60 13` twice. Size code 13, 512 KB. Matches the repeat at `080000` |
| Second chip at `4f`, with the Pi driver's opening messages | Chip ID 0. Memory and flash reads give 00 or the idle byte 5e. No readable second chip |
| Register pages 20 to ff, 7 registers each | 20 to 89 seen, copies of 00 to 1f. The output of the later pages was cut off |
| Processor memory `030000` to `03ffff`, dumped twice, 0 bytes differ | Looks random, 7.98 bits per byte, then one word repeated from `03eafc`. 128 blocks of 64 bytes unchanged after 5 s of panel power off. Not in the flash |
| Address space to `ffffff`, sampled | Register blocks `040000` to `098fff`, then the same pattern again every `100000` |
| First 512 bytes of 23 register blocks, idle against video at 1280 Mbps, two lanes, panel asleep | 0 of 11776 bytes changed. Controls: chip ID right, test value read back |

No sign of a second processor, a second flash or display firmware.

The touch firmware writes values to `03c6c0`, `03c800`, `03c820` and `03c884` and reads `03c760` and `03c6e0` (main `086dc` to `08dda`), next to registers at `097000`.
So the block at `030000` looks like memory shared with a calculation unit for touch. What the stored content is stays unknown.
The dump is `../../rpi-touch-display-2-drivers/ILI79600A-Firmware/touch-memory-30000.bin`, local only.

### Registers with the panel awake, with and without video

Panel awake, 00:0a = 9c. Two lanes, 1280 Mbps, RGB565, white pattern.

| Compared | Result |
|---|---|
| 8160 display registers over `D2`, one pass idle, one with video | 1 differs, 07:09. It also flickers with the video stopped, so it is not a sign of video |
| 26 register blocks of the touch processor, 2048 bytes each | No steady change. One byte in `045000` is unsteady |

Nothing visible reacts to the fast data. 01:b7 was never written on this panel. It reads 00.

### Register 01:b7, the two lane selector of the ILI9881C

Approved by Mark. Panel asleep, two lanes, 500 and 1000 Mbps, clock running and stopping, panel power cycled before each case.

| 01:b7 | Reads back | Fast commands that arrived |
|---|---|---|
| Untouched | 00 | 0 of 12 |
| 03 written | 01 | 0 of 12 |

Only bit 0 was kept. On the ILI9881C two bits, enable and lane choice, make up the setting, so this is probably another register.
After a power cycle it reads 00 again. This setting does not open the receiver in these four cases.

### Mailing list posts from August 2026

Pointed out by Mark, not in these notes before: [driver patch](https://lists.freedesktop.org/archives/dri-devel/2026-August/590594.html), [binding review](https://lists.infradead.org/pipermail/linux-arm-kernel/2026-August/1162340.html).
The patch adds this panel to the ILI9882T driver with four lanes, RGB888, sync pulses, and setup in slow mode. It has no two lane variant.
The driver's only panel with fewer lanes is the IL79900A at three, with 06:3e = 62 first. The values 63 to 60 were already tried on this panel, asleep and awake.

### Cable check

Mark measured continuity of the 22 to 15 pin cable with a multimeter, as listed for clock, lane 0 and lane 1, and saw contact marks from the connector on the pads.
The cable wiring is RULED OUT as the cause. Continuity does not measure signal quality at high speed.

Raspberry Pi's contents list names only a 22 to 22 pin cable for the 10 inch display. Their engineer 6by9 wrote that it "doesn't work with only 2 data lanes" ([forum](https://forums.raspberrypi.com/viewtopic.php?p=2383542)), while Dave Stevenson wrote that they investigated two lane mode and that it fails away from 60 Hz. How they selected two lanes is not published.

### 06:3e = 61 together with changed timing

Until now 06:3e was changed only with stock timing, and the timing only at 06:3e = 63, as far as the logs and scripts show. 61 as two lanes is inferred from the three lane IL79900A, which uses 62.
Panel asleep, two lanes, idle link, values read back, slow control good in every case. Journal `both61.jsonl`.

| Test with 06:3e = 61 | Settings | Accepted |
|---|---|---|
| The `fast_test.py` cases, 500 and 1000 Mbps, clock running and stopping | 52 | 0 |
| Burst timing sweep, 500 and 1000 Mbps, clock stopping | 360 | 0 |

No single fast command arrived, 0 of 1236. The combination is RULED OUT for these settings.

### The panel's error report has two states, set at a full restart

`s` is start-sync alone, `B` is start-of-transmission and start-sync. Panel asleep, two lanes, clock stopping, Linux timing. Journals `lanes-err.jsonl`, `state3.jsonl`.

| Test | Result |
|---|---|
| 06:3e at 63, 62, 61, 60 | Both states appear at each value, so 06:3e does not set the state |
| 20 checks with nothing restarted, 500 and 1000 Mbps | State never changes |
| 20 restarts of the P4 sender alone, each rate | State never changes |
| 20 full restarts, panel power and link, 500 Mbps | 9 s, 11 B |
| Same, 1000 Mbps | 1 s, 19 B |
| Data prepare and zero changed in state s | Start-of-transmission comes back at both ends of the range |

So the panel reacts to the signal timing on the wires. No fast command arrived in either state.
The panel and the link were then restarted separately, 500 Mbps. Journal `state4.jsonl`.

| Restarted | State changed |
|---|---|
| Link alone, closed and reopened, panel on | 0 of 28 |
| Panel alone, register 2 of 0x45 to 00, 01, 03, link open | 5 of 28, 41 silent while off |

So the panel takes the state when it powers up. The P4 link is not the cause of it.

All 8160 display registers, pages 00 to 1f, were read twice in state s and three times in state B. None differs, so the registers do not show which state the panel is in. Values in `state-regs.json`.

What the P4 drives while the panel powers up, 24 starts each in random order, then the same two lane link for the check. Journal `state5.jsonl`.

| Link during panel power on | State s |
|---|---|
| Closed | 5 of 24 |
| One lane | 4 of 24 |
| Two lanes, clock stopping | 2 of 24 |
| Two lanes, clock running | 4 of 24 |

No clear influence. No fast command arrived. Lanes 2 and 3 are open on this cable and were not changed.

### Lane registers on page 06 of related Ilitek chips

Desk work, nothing written to the panel. 44 Ilitek panel files from public phone kernels were read.

| Chip | Register | Value | Lanes in the same file | Source |
|---|---|---|---|---|
| ILI9882N | 06:d9 | 10, comment "3Lane" | 3 | [line 485](https://github.com/oppo-source/android_kernel_oppo_mt6833/blob/oppo/mt6833_s_12.1_oppo_k10_5g/drivers/gpu/drm/panel/panel-oplus20015_ili9882n_truly_dsi_vdo.c#L485) |
| ILI9882N | 06:d9 | 1f | 4 | [file](https://github.com/oppo-source/android_kernel_oppo_mt6833/blob/oppo/mt6833_s_12.1_oppo_k10_5g/drivers/gpu/drm/panel/panel-truly-ili9882n-rt4801-vdo-90hz.c) |
| ILI7807S | 06:dd | 17, comment "3LANE 1207" | 3 | [line 435](https://github.com/oppo-source/android_kernel_oppo_mt6833/blob/oppo/mt6833_s_12.1_oppo_k10_5g/drivers/misc/mediatek/lcm/ilt7807s_hlt_even_hdp_dsi_vdo_lcm/ilt7807s_hlt_even_hdp_dsi_vdo_lcm.c#L435) |
| ILI7806S | 06:dd | 17 | 3 | [file](https://github.com/MotorolaMobilityLLC/kernel-sprd/blob/ef2a5ede95550ce59180a6f1a327bcf47ab37c59/arch/arm64/boot/dts/sprd/lcd/lcd_ili7806s_truly_mipi_hdplus.dtsi) |

On our panel both read 00, by default and after setup. Both were never written. Page 06 also holds the resolution at c0 and c1 on these chips and on ours, so the page has the same purpose.
Inferred: bit 4 turns the software lane choice on, the low bits choose the lanes. 1f and 17 fit a lane mask, which makes 13 two lanes. 10 for three lanes on d9 does not fit that mask. No two lane value was found.
Not proven: that ILI79600A has the same meaning at these addresses.

### 06:d9 and 06:dd, all 256 values each

Approved by Mark. Panel asleep, two lanes, 500 and 1000 Mbps, clock running, panel power cycled before each value, slow control good every time. Journals `lane256-first.jsonl`, `lane256-rest.jsonl`.

| Register | Checks | Values that read back, apart from 00 | Accepted |
|---|---|---|---|
| 06:d9 | 512 | 0 of 255 | 0 |
| 06:dd | 512 | 0 of 255 | 0 |

RULED OUT on their own for this link. Page 06 reads 00 from d0 to fd on this panel, so the range looks unused. A register that takes a value without showing it is not excluded by the read-back, only by the fast commands.

### Oppo's public kernels, and a correction on 06:3e

1078 distinct panel files from 52 panel folders in Oppo's kernel repositories were searched. Copies in the scratchpad only.

| Looked for | Found |
|---|---|
| Page command FF 5A A5, or a chip named IL79600 or IL79900 | None |
| 06:d9 = 1f, one with the comment "4Lane" | Five more four lane files, ILI9882N and ILI9883C |
| 06:dd on three lane panels | 17 on ILI7807S, 10 on ILI9881H |
| A phone panel of this family on two lanes | None |

Correction: 06:3e = e2 is used on four lane ILI7807S and ILI9883C panels. The low bits 2 therefore do not mean three lanes there, and 63, 62, 61 as four, three, two lanes loses its support. ILI9883C sets 06:3e = e2 and 06:d9 = 1f in the same table, so they are different settings.
The first version of the Tianma driver ([v2](https://www.mail-archive.com/dri-devel@lists.freedesktop.org/msg567286.html)) already used three lanes and 06:3e = 62. It sets no register that related chips label as lanes.

Vendor comments name 06:3e = e2 on ILI7807S: "11 dont reload otp" (`ilt7807s_hlt_even_hdp_dsi_vdo_lcm.c` 429) and "OFF 11 reload" (`AC102_P_3_A0010_fhdp_dsi_vdo.c` 164). 11 is the sleep out command.
Inferred for our chip: bit 0 of 06:3e makes the chip load its factory settings again at sleep out. 63 loads them, 62 does not. So 06:3e is not a lane setting, and with 63 a setting written before sleep out can be overwritten.

### Wider code search for the page command FF 5A A5

Sourcegraph public search, not complete, it covers only the repositories it indexes.

| Found | Link | Lanes |
|---|---|---|
| Tianma IL79900A in coreboot | [file](https://github.com/coreboot/coreboot/blob/main/src/drivers/mipi/panel-TIANMA_ILITEK79900A.c) | `PANEL_FLAG_CPHY`, so the 3 in Linux means three C-PHY wire groups |
| Retroid handheld panels, one named IL97680A | [patches](https://github.com/batocera-linux/batocera.linux/tree/master/board/batocera/qualcomm/sm7750/linux_patches) | 4 |
| Five OnePlus panel files | [folder](https://github.com/Project-Aloha/mu_aloha_platforms/tree/HEAD/Platforms/KaanapaliPkg/Device/oneplus-plk110/Binaries/RawFiles) | 4 |

Correction: the Tianma panel was our only relative with fewer lanes, and it is a C-PHY panel. It gives no evidence about D-PHY lane count on this chip.
No file with this page command runs on two lanes, and none labels a lane register.

### Correction: "power cycled" means reset only

Register 2 of 0x45 has two bits, LCD reset and touch reset ([driver](https://github.com/raspberrypi/linux/blob/rpi-6.18.y/drivers/regulator/rpi-panel-v2-regulator.c)). `power state=off` sets both to 0. The supply stays on. INVESTIGATION.md line 397 already said so, the round notes did not follow it.
Every "panel power cycled" and "panel power" in this file, including the two state tests, means a held reset. No test was planned as a true cold start.

| Survives a reset | Evidence |
|---|---|
| Registers 06:3e and 01:b7 | No, both go back to their start values |
| HDMI chip settings | Yes, a P4 restart does not reset that chip. They were put back and read back |
| Anything else in the panel chip | Not known |

### True cold start

Mark unplugged the P4 board, the display power lead and the light sensor, then plugged all back in. The board reported boot=power-on. First requests after that, no register written apart from page selects and the 35 and 34 of the check itself. Journal `cold.jsonl`.

| Check | Fast commands |
|---|---|
| First one after the cold start, 500 Mbps, clock running | 0 of 3 |
| 11 more, each after a reset, 500 and 1000 Mbps, clock running and stopping | 0 of 33 |

A state left over from earlier tests is RULED OUT as the cause of the basic failure. It does not show whether a setting would need a cold start to take effect. 
| Register | All reads 11:54 to 15:43 | All reads from 16:46 on, also after this cold start |
|---|---|---|
| 09:00 | 91 | d1 |
| 0a:00 | eb | e3 |
| 19:00 | f2 | e2 |

One bit changed in each, and the new values are steady. The other 8157 registers match. Between the two groups of reads lie the 01:b7 test and the power off for the cable check. Which one changed them is not known, nor is their meaning. We never wrote them.

### What is known to write permanently

| Where | Sequence | Evidence |
|---|---|---|
| Panel flash, touch firmware | Debug access, key 66aa55, write enable 06, then erase 20 or D8, or program 02 | [Motorola driver](https://github.com/MotorolaMobilityLLC/motorola-kernel-modules/blob/df9767e77a5450c421538e323dccb1d5213aa50a/drivers/input/touchscreen/ilitek_v3_mmi/ilitek_v3_flash.c) |
| Same flash, by its own firmware | Command 32 5a a5 | Decoded firmware of this panel |
| Factory memory of the ILI9881C, the 7 inch chip | Page 1, E0 data, E1 and E2 address, E3 to E5 key 55 aa 66 | Datasheet V102, pages 200 and 201 |
| Same, without an outside voltage | Page 4, 6E, 6F, D7 = 04 and 8B, sleep out, then the key | Datasheet V102, chapter 15.2 |
| Factory memory of the ILI79600A | Not known. Page 1 E0 to E4 read 56 05 52 00 00 here, not 00 as on the ILI9881C, so the layout differs | `regs-default.json` |

The factory memory can be written by commands alone. A missing programming voltage is no protection.
On the ILI9881C one wrong register does not program it, all three key bytes are needed. This is not proven for the ILI79600A.
Related names to stay away from: 06:13 "forceotpDDI", 06:3e "dont reload otp". Neither comment says that it programs.
The bench guard lets any panel register or touch message through when a source is named. It does not block these sequences.

### Search tool for an unknown lane setting

**Owner's decision, 2026-12-20: the 10.1 inch stays connected. No display swaps.** They wear the connectors and can break things. Controls that need the 7 inch are closed.

`lane_search.py` changes one register at a time, reset before each try, panel asleep, and looks for a fast command that arrives or an error report never seen without a change. `lane_finder.py` holds the logic, `check-lane-finder.py` tests it on simulated panels, host check panel-lab.lane-finder.

| Control on the 10.1 inch, no setting changed | Result |
|---|---|
| A command that arrives, sent slow, is recognised | 20 of 20 |
| Look with nothing changed | 20 of 20 the usual two error reports |
| All 8160 registers read twice, then once more after the controls | None changed, none unsteady |

Limits: no real positive control exists on this panel, because no fast command ever arrived. A setting that needs two registers, or three bits, or a cold start is not found. Two bit changes are tried only on bits that read back.
The guard now refuses the known permanent write sequences, also with a source. Built, not flashed. The tool has the same list and does not need the flash.

### Slow picture from panel memory

The ILI9881C has a two colour picture memory shown in idle mode, datasheet V102 pages 145, 152 and 272, although its cover says "Without Internal GRAM". Here 00:81 reads 07, the default of its idle colour register, so `idle_picture.py` tried it at 500 Mbps with slow commands only.

| Step, backlight 15 | Lux | 0a |
|---|---|---|
| Display on | 3.13 | 9c |
| 39 idle on | 3.23 | 9c, idle bit 40 not set, command ignored |
| 23 all pixels on | 3.23 | 94, accepted |
| 22 all pixels off | 3.27 | 94 |
| 1920 rows white with 2c and 3c, 105.6 s | 3.27 | 9c |

Mark saw only the backlight. Idle mode is missing or locked on this panel. This says nothing about the fast link.

### Search limits, added

The launch post comment says two lane mode was investigated and goes wrong away from 60 Hz. Inferred: their panel received video on two lanes, so a setup we do not have may exist.
`lane_search.py` tests while the panel sleeps. A setting that applies only at sleep out is not found. A pass with sleep out needs the owner's OK, because it turns on the panel voltages.

### Patterns across Ilitek chips

**Correction: public files of our page command family exist.** ILI79505(A), ILI77600A, ILI97601A and IL97605A use FF 5A A5. Every one found with a stated lane count uses four lanes.

| Chip | Lane register | Three lanes | Four lanes | Files |
|---|---|---|---|---|
| ILI9881C | 04:00, 01:b7 for two lanes, 01:b6 for lane order and polarity | 00 | 80 | Datasheet V102 pages 38, 198, 217 |
| ILI9881H | 06:dd | 10 | 18 | 12 and 1 |
| ILI7807S | 06:dd | 17 | not seen | 5 |
| ILI9882 family | 06:d9 | 10 | 1f | 12 and 14 |
| ILI9883 family | 06:d9 | 10 | 1f | 6 and 11, 6 more with 1f state no count |
| ILI79505, our family | 06:d9 | not seen | 1f | 1 |

No two lane value was found for 06:d9 or 06:dd. File counts include copies of the same driver in several repositories.
ILI79505 ([Motorola](https://github.com/MotorolaMobilityLLC/kernel-kernel_device_modules-6.6), `dsi-panel-txd-ili79505-688-720x1640-vdo-120hz.c`) writes 06:3e=e2 first (line 252), 06:d9=1f later (line 374), then 11 (line 441).
Its 06:c0 and c1 hold 68 and 16, ours 80 and 07, so page 06 also carries the line count on both.
Our 256 value test of 06:d9 never wrote 06:3e=e2 first. Not closed for that order. The one register search cannot find it either.

### 06:3e = e2 first, then 06:d9 or 06:dd

Order of the ILI79505 driver. Reset before each value, 500 Mbps, two lanes. Journal `pair-3e-d9.jsonl`, 139 s.

| Register | Panel | Values | 3e kept e2 | Value kept | Fast commands |
|---|---|---|---|---|---|
| 06:d9 | Asleep | 256 | 256 | 0 | 0 |
| 06:d9 | Awake after 11 | 00 to 1f and 55 | 33, also after 11 | 0 | 0 |
| 06:dd | Asleep | 256 | 256 | 0 | 0 |
| 06:dd | Awake after 11 | 00 to 1f and 55 | 33, also after 11 | 0 | 0 |

62 of the first 64 registers of page 06 keep changes, so writes to this page work. 06:d9 and 06:dd keep nothing with or without 3e=e2. Inferred: this chip does not have its lane setting there, or it is locked. A write-only register would show in the fast check, at 500 Mbps only.
Raspberry Pi's first driver commit (1 September 2025, 683d78f2) sends the same kind of table, four lanes, and writes neither 06:3e nor 06:d9. So four lanes come from the chip's default or factory memory.

### Page 06 registers that break slow commands

From the search log, 3299 tries so far, 11 lost, 1 new. Every loss is in these three registers and ends with the next reset.

| Register | Start | Lost | Reading |
|---|---|---|---|
| 06:02 | 88 | 08 in both runs. 0a, 0c and 00 in the one run that tried them. 09, 18 and 28 work | Lost when bits 7, 5, 4 and 0 are all clear |
| 06:03 | d0 | c0 in both runs | Lost with bit 4 clear, only value tried so |
| 06:28 | 07 | 17, 27, 47, 87 and 01, one run | Reads 07 again after the write. Only bits 0 to 3 keep changes |

06:02 = 08 once gave a slow reply timeout on the P4 side, so slow traffic itself suffers. Meaning unknown: link, clock or supply of the receiver. No relative names them. "MIPI time out" is register 01 on page 02 in an ILI9881H and an ILI9882N file, and on page 06 in one other ILI9882N file. ILI9882H names 06:07 as "ABNORMAL RESET OPTION", ILI9881H 06:06 as oscillator, so page 06 holds link and clock settings on relatives.
All 256 values of the three are queued after the search, twice each, panel asleep.

### Page 06 search, stopped at 06:65

100 of 250 registers done, 95 of them writable, nothing lasting in 8160 registers. The queued test of 06:02, 03 and 28 did not run.

| Register | Start | Change | Result |
|---|---|---|---|
| 06:65 | 13 | Bit 2 set or the low field changed: 17, 16, 15, 07, 37, 57, 97 | P4 reports contention-high on lane 0, 5 of 5, gone after reset. Slow commands arrive, fast ones do not |
| 06:65 | 13 | 1b | Slow commands lost |
| 06:62 | 81 | 80 | Reads back 81. Once 0e read 00 after a fast command on one lane, with slow reply timeouts. Not repeated, so a false arrival |
| 06:62 | 81 | 83, 85, 89, 91, 01 | Slow commands lost |

Inferred: 06:62 and 06:65 belong to the receiver and driver of the data lanes. Contention means both ends drive the same wire, so no more values of 06:65 without the owner's OK.

### Lane settings use several registers on relatives

| Chip | Register | Three lanes, files | Four lanes, files |
|---|---|---|---|
| ILI9881H | 06:94 | 00, 9 | 01, 12. 00, 6 |
| ILI9881H | 06:7c | 40, 14, comment "3-Lane" | 40, 6. Commented out in two others |
| ILI9881H | 06:dd | 10 | 18 |
| ILI9882 | 06:80 | 00, 3. 80, 1 | 09, 7. 08, 2 |
| ILI9882 | 06:d9 | 10 | 1f |

File counts include copies. One ILI9881H file comments 06:94 "0111 3lane".
Here 06:94 reads 00, 06:80 reads 20 and 06:7c reads b5. None of the three was reached by the search yet. A change that needs two of them together is not found by single register tries.

### Public code search, all makers, finished

9,093 distinct files from about 1,900 repository branches, plus about 1,100 from board trees and 289 Xiaomi files. No FF 5A A5 chip on two D-PHY lanes was found. ILI79505 is the only one found that writes 06:d9.
Two lane ILI9881C tables exist without 01:b7, and Motorola's two lane ILI9881P sets neither 01:b7 nor anything on page 06. So some two lane panels get the count from a pin or factory memory.
Not searched: source archives on the sites of Lenovo, Samsung, TCL and Honor, GitHub code search, Gitee, GitLab. grep.app refused. Two earlier Sourcegraph answers were timeouts, not zeros.

### Lane register combinations on page 06

Journal `combo.jsonl`, 500 Mbps, asleep, reset before each try, 593 s. No fast command arrived. All 8160 registers back to the start values.

| Tried | Tries | Result |
|---|---|---|
| 06:80 alone, and after a write of 06:94=01 | 512 | All kept. Errors unchanged |
| 06:94 alone, and after 06:80 = 09, 08, 00, 80 | 1280 | 06:94 keeps nothing. Errors unchanged |
| 06:02, values 00 to 3e | 63 | 11 lost, all from 00 to 0f. 4 new error reports, all with a P4 reply timeout. 3c, 3d and 3e give a wire conflict. 3f and above not tried, stopped after 3 conflicts |
| 06:03, all | 256 | Lost 128, those with bit 4 clear. The other 128 change nothing |
| 06:28, all | 256 | 101 lost. 20 values kept |

06:03 bit 4 is needed for the link at all. 06:02 changes how the slow link works on the wire. Neither is shown to set lanes.
The tool now switches the panel off at a wire conflict, skips that register, never writes 06:65, and counts an arrival only without P4 errors.

### Slow picture with other values of 06:03

06:03 starts at d0, so bit 4 was already set in the first slow picture test. Journal `slow-picture-03.jsonl`, 500 Mbps, slow commands only.

| Tried | Result |
|---|---|
| 39 idle on, asleep, with each of the 128 values of 06:03 that have bit 4 set | 0a stays 08, ignored 128 of 128 |
| Awake, 06:03 = d0, ff, 10, 50, 39, then 480 rows white, then 23 all pixels on | 3.20 to 3.23 lux before, 3.27 after white and after 23, each time. Same as the first test |

All 8160 registers back to the start values.
Mark approved the one register search of the rest of page 06 and pages 02, 01, 04, 07, 0b, 0e, 12, 10, 11, 14 on 2026-12-20. Page 05, 06:65 and the known permanent write registers are left out.

### Solved: 06:88 is the lane register

**Page 06 register 88 = 10 puts the ILI79600A on two lanes.** It starts at 30. Found by `lane_search.py`, 5 of 5, gone after reset.

| Check, journal `verify-0688.jsonl` | 06:88 untouched | 06:88 = 10 |
|---|---|---|
| Random fast commands, 500, 1000, 1280, 1440 Mbps, clock stopping and running | 0 of 80, start errors | 400 of 400, no error |

Bits 4 and 5 read as lane count minus one: 30 is four lanes, 10 is two. Inferred from these two values. 00 and 20 were only tried with two lanes sent and failed.

Picture, journal `picture-0688.jsonl`: setup table, then 06:88 = 10 in slow mode, 29, backlight 15, two lanes, 1280 Mbps, RGB565, 160 MHz, VFP 151, 60 Hz. The panel's soft reset sets 06:88 back, so it is written after it.

| State | Lux |
|---|---|
| Display on, no video | 3.20 |
| White | 413.10 |
| Colour bars | 343.43 |

No errors from the panel or the P4.
06:88 = 10 is a temporary register write. It must be sent after every reset of the panel.

Mark's photo `../storage/panel-lab-runs/first-picture-10-inch.jpeg`, local only: eight bars, right order and colours. A strip of about 2% at one end of the 1920 line direction shows light lines across all bars. Cause unknown. First check: VFP 238 instead of 151, nothing else changed.

| Timing, colour bars, two lanes, RGB565, 160 MHz | Strip, seen by Mark |
|---|---|
| 1280 Mbps, 1268 clocks per line, VFP 151, 60.0 Hz | Light lines across all eight bars |
| 1280 Mbps, 1268 clocks per line, VFP 238, 57.6 Hz | Almost gone from white to green, less from magenta to black |
| 1280 Mbps, sync pulses, 1218 clocks per line, 7.61 us, VFP 238, 60.0 Hz | Very flickery. P4 reports pixel-buffer-empty all the time. Not usable |
| 1440 Mbps, burst, 1218 clocks per line, 7.61 us, VFP 238, 60.0 Hz | No errors in 4 checks. Mark: stable, strip still there |
| Same, but 06:88 = 10 written before the table and the wake-up | No errors in 4 checks, 06:88 still 10 after wake-up. Waiting for Mark's look |

### Bright strip at the first lines

Mark's photo of the frame pattern, `../storage/panel-lab-runs/strip-first-lines.jpeg`, shows the strip at the red and green corners. So it covers about the first 36 lines, not the last ones. The picture is complete and not shifted. It adds light, so it shows most on black.

Journals `strip-six.jsonl` and `strip-porch.jsonl`. Colour bars at 1440 Mbps, burst, 160 MHz, unless noted. No errors in any version.

| Tried | Seen by Mark |
|---|---|
| 06:88 = 10 before the table | Strip still there |
| VFP 400, VFP 600, touch chip in reset, VBP 60 | "still same result" during the run, not matched to a version |
| Frame pattern, 24 bit, 120 MHz | Strip there, photo |
| VSYNC plus VBP 12, 32, 104, 254 at 60 Hz, then 32 at 30 Hz | Got weaker during the run, not matched to a version |
| Back to 32 at 60 Hz, the setting that had the strip before | Overall better. A little left in black, about 0.5 to 1% of the line in blue |

The same setting looks better later, so no tested timing is shown to be the cure. Open: whether the strip fades with running time or warmth, and whether it returns after a cold start.

At 18:42, same picture and setting running since 18:39 without a change: Mark sees black "much better and super faint". So the strip fades with running time. Warmth as the reason is a guess. Cold start not checked yet.

### Picture from memory, refresh rates

Journal `refresh-memory.jsonl`. Frame pattern read from PSRAM, RGB565, 160 MHz, no emulator running. One run each. The bars come from the DSI host and say nothing about this.

| Clocks per line | VFP | Hz | Link | pixel-buffer-empty |
|---|---|---|---|---|
| 1218 | 238 | 60 | 1440 burst | 10 of 10 checks |
| 1268 | 151 | 60 | 1440 burst | 0 of 8 |
| 1268 | 151 | 60 | 1280 pulses | 0 of 8 |
| 1268 | 238 | 58 | 1280 pulses | 0 of 8 |
| 1330 | 238 | 55 | 1440 burst | 8 of 8 |
| 1461 | 238 | 50 | 1440 burst | 0 of 8 |
| 1623 | 238 | 45 | 1440 burst | 0 of 8 |
| 2435 | 238 | 30 | 1440 burst | 0 of 10, then 0 of 8. Mark: image clean |

Average memory speed is not the limit, because 60 Hz passes while 55 Hz fails, and 24 bit at 43 Hz passed. Cause of the two failures unknown.

### Modes of the 10.1 inch on two lanes

Journal `modes-10.jsonl`, script `modes-10.py` beside it. About 2 s per mode, one run, no emulator. 16 and 24 bit show the grid from PSRAM with the frame rate counted, 18 bit shows the generated bars, because the bench has no 18 bit picture from memory. Porches 28, 10, 30 and VSYNC 4, VBP 28 unless noted. Light 8.1 to 8.4 lux for the grid, 333 to 334 for the bars, 3.2 when dark.

| Bits | Clock MHz | VFP | Hz | Link Mbps | Result |
|---|---|---|---|---|---|
| 16 | 160 | 16 | 64 | 1440 burst | clean |
| 16 | 160 | 151 | 60 | 1280 pulses, 1280 events, 1440 burst, 1500 burst | clean, all four |
| 16 | 160 | 571 | 50 | 1440 burst | clean |
| 16 | 160 | 1000 | 43 | 1440 burst | clean |
| 16 | 160 | 238, line 2435 | 30 | 1440 burst | clean |
| 16 | 120 | 16, 238 | 48, 43 | 960 pulses, 1440 burst for 43 | clean |
| 16 | 80 | 16, 238 | 32, 29 | 640 pulses | clean |
| 24 | 120 | 16, 238 | 48, 43 | 1440 pulses | clean |
| 24 | 120 | 238 | 43 | 1500 burst | pixel-buffer-empty, 3 of 3 |
| 24 | 80 | 16, 238 | 32, 29 | 960 pulses | clean |
| 18 packed | 160 | 16, 151 | 64, 60 | 1440 pulses | clean, bars only, frame rate not counted |
| 18 packed | 120 | 238 | 43 | 1080 pulses | clean, bars only, frame rate not counted |

Clean means no error from panel or P4 and light on the sensor. Colours and flicker were not judged by eye per mode.
Not possible on two lanes: 24 bit at 160 MHz needs 1920 Mbps, the P4 limit is 1500.

### RGB666 from memory

Test program of 2026-12-20, flashed with Mark's OK. It also holds the block against known permanent writes. ESP-IDF 6.1 has no RGB666 for the DSI output, 5.4.1 had it, packed at 18 bits per pixel.
How it works: let ESP-IDF set up RGB565 with 2160 lines, which is the same number of bytes as 1920 lines at 18 bits. Then set the bridge `raw_type` to 1, the host colour coding to packed 18 bit and the vertical timing back to 1920 lines. Pixels are little endian bit fields, blue lowest. Code: `link_packed_18_bit_memory` in `main/link.c`, `spec_pack` in `main/specs.c`.

Journal `modes-18-memory.jsonl`, 1.2 s each, no errors in any.

| Mode | Hz seen | Lux |
|---|---|---|
| 18 bit, 160 MHz, VFP 16, grid | 64.4 | 8.2 |
| 18 bit, 160 MHz, VFP 151, grid | 60.7 | 8.2 |
| 18 bit, 120 MHz, VFP 238, grid | 43.2 | 8.2 |
| Ramp, 16 bit 60 Hz / 18 bit 60 Hz / 24 bit 48 Hz | 60.5 / 59.9 / 48.7 | 21.0 / 21.0 / 20.6 |

Colours and geometry wait for Mark's look with `mode_check.py`.

### What Mark saw, first round, partly not valid

`mode_check.py`, journal `mode-check-10.jsonl`, 22 modes once each. **Every "clean" in it is worthless.** The tool kept an Enter pressed while the picture changed and counted it for the next mode. Mark says some modes with strips were stored as clean.
Faults that were marked stand, but a missing mark proves nothing:

| VFP | Marked |
|---|---|
| 16 | Flicker in 7 of 7 modes, strip in 3 |
| 151 | Strip in 7 of 7 modes, flicker in the 2 ramps |
| 238 to 1000 | Strip in 18 bit 43 Hz. The other 7 are unknown |

The tool now drops keys pressed during a change and needs `o` for a good picture.

### What Mark saw, second round

`mode_check.py --fine`, journal `mode-check-10-fine.jsonl`, 19:35, repaired tool, about 3 s per mode. Strip in 10 of 10 modes: VFP 151, 238, 300, 400, 571, 16, 18 and 24 bit, 43 to 60 Hz. Flicker once, in the second showing of VFP 151. No errors reported.
So the strip does not depend on refresh rate, frame pause, colour depth or lane rate in this range. The "clean" marks of the first round were wrong.
Every mode change resets the panel and starts it again. Earlier today the strip faded within about 3 minutes of unchanged running. So it looks like something from the start of the panel that then decays. Next: look at a picture that keeps running, then start the video before display on, because the bench sends display on first and the panel runs without a picture until the video comes.

### Touch part off and on during a running picture

Journal `strip-touch.jsonl`. One unchanged 60 Hz grid, no restart, no errors. Register 2 of 0x45 switched between 01 and 03 six times, 5 s each, one blink for off, two for on. The touch chip at 0x41 was silent in all three off phases and answered in all three on phases.
Mark: "there is an effect I would say". Which way and how strong is not recorded yet.
Reason for the test: our table equals the 10.1 inch table of the Pi driver entry for entry, and the Pi driver also sends display on at the end of the setup, so table and order are not the difference.
Then touch switched off at 19:39:42 and left off, same picture. Mark: with touch on "a very faint flicker", with touch off "bar is still there but steady now". So touch makes the flicker, and not the strip itself.

### Link speed 1000 against 1440 Mbps, no valid answer

Journal `strip-link.jsonl`. Same 43 Hz timing, burst, touch off, 12 s each, 1000, 1440, 1000, 1440, then 1440 left on from about 19:41. No errors. Mark was away during the comparison, so it says nothing about link speed.
After coming back Mark saw the strip "much weaker, almost invisible". On screen was 1440 Mbps with touch off, running without a change. This is the second time the strip faded while a picture kept running.

### Matrix of the 10.1 inch on two lanes

Journal `matrix-10.jsonl`. Grid picture from PSRAM, touch off, no emulator. 74 modes, 110 runs of at least 5 s, mixed order.
"Works" means no error from panel or P4, counted rate within 0.2% of the target, and fast commands arrive. Nobody judged these runs by eye.
VSYNC 4, VBP 28. Porches are HFP, HSYNC, HBP. VFP is the frame pause.

| Clock MHz | Bits | 60 Hz | 50 Hz | 40 Hz | 30 Hz |
|---|---|---|---|---|---|
| 160 | 16 | works, 1280 | works, 1280 | works, 1280 | works, 1280 |
| 160 | 18 | works, 1440 | works, 1440 | works, 1440 | works, 1440 |
| 160 | 24 | no, A | no, A | no, A | no, A |
| 120 | 16 | no, B | no, B | works, 960 | works, 960 |
| 120 | 18 | no, B | no, B | works, 1080 | works, 1080 |
| 120 | 24 | no, B | no, B | works, 1440 | works, 1440 |
| 80 | 16 | no, C | no, C | no, C | works, 640 |
| 80 | 18 | no, C | no, C | no, C | works, 720 |
| 80 | 24 | no, C | no, C | no, C | works, 960 |

The number is the link speed in Mbps per lane with sync pulses, 3 of 3 runs clean in every "works" cell.

* A: needs 24 x 160 / 2 = 1920 Mbps, the limit is 1500.
* B: with VFP 151 the most is 120 MHz / (1200 x 2103) = 47.5 Hz, even with no pause between lines.
* C: the same sum gives 31.7 Hz at 80 MHz.
* Other clocks: 240 MHz needs 1920 Mbps even at 16 bit. 60 MHz and below stay under 26.1 Hz with no pauses at all.

Timing, the same for all bit depths:

| Clock MHz | Hz | Porches | Clocks per line | VFP |
|---|---|---|---|---|
| 160 | 60.00 | 28, 10, 30 | 1268 | 151 |
| 160 | 50.01 | 28, 10, 30 | 1268 | 571 |
| 160 | 40.00 | 360, 10, 30 | 1600 | 548 |
| 160 | 30.00 | 808, 10, 30 | 2048 | 652 |
| 120 | 40.00 | 104, 10, 30 | 1344 | 280 |
| 120 | 30.00 | 296, 10, 30 | 1536 | 652 |
| 80 | 30.00 | 8, 10, 30 | 1248 | 185 |

Link speeds, tested at every rate that works. Pulses 3 runs, events 1 run, each burst speed 1 run:

| Clock MHz | Bits | Pulses and events | Burst, clean |
|---|---|---|---|
| 160 | 16 | 1280 | 1440, 1500 |
| 160 | 18 | 1440 | 1500 |
| 120 | 16 | 960 | 1000, 1280, 1440, 1500 |
| 120 | 18 | 1080 | 1280, 1440, 1500 |
| 120 | 24 | 1440 | 1500 at 30 Hz. At 40 Hz it failed 1 of 3 runs |
| 80 | 16 | 640 | 1000, 1280, 1440, 1500 |
| 80 | 18 | 720 | 1000, 1280, 1440, 1500 |
| 80 | 24 | 960 | 1000, 1280, 1440, 1500 |

The failed run reported pixel-buffer-full and pixel-buffer-empty, and after 3 s the P4 restarted by its watchdog. The next two runs were clean. Cause unknown, so do not use that mode. Its journal entry was added by hand from the logged replies.

Highest rate. The ceiling is computed with no pause between lines, so a real mode stays below it. The true maximum was not searched:

| Clock MHz | Bits | Measured, VFP 151 or more | Ceiling at VFP 151 | Measured with VFP 16, flickers |
|---|---|---|---|---|
| 160 | 16, 18 | 60.0, line 1268, VFP 151 | 63.4 | 64 |
| 120 | 16, 18, 24 | 43.2, line 1268, VFP 238, 1 or 2 short runs | 47.5 | 48, 18 bit not measured |
| 80 | 16, 18, 24 | 30.0, line 1248, VFP 185 | 31.7 | 32, 18 bit not measured |

Timings to avoid. ESP-IDF converts the line length to link byte clocks, line x link / (8 x clock), and rounds it (`mipi_dsi_hal_host_dpi_set_horizontal_timing` in `mipi_dsi_hal.c`). Pick a line where that number is whole or rounds up.

| Rounding | pixel-buffer-empty, picture from memory |
|---|---|
| Whole or up | None in 10 extra timings and 73 of 74 grid modes |
| Down, at most 296 spare byte clocks per line | 8 of 8 timings |
| Down, at least 309 spare byte clocks per line | None in 7 timings |

Spare byte clocks are the rounded line minus 1200, 1350 or 1800 for 16, 18 or 24 bit. At 1440 Mbps and 160 MHz, line 1264 is clean, 1265 and 1266 fail, 1268 is clean.
Open: why spare time matters, and whether the border near 300 is real. It was found after the fact, mostly from one run per timing. Rounding explains neither the failed 24 bit run nor line 1218 with 1280 sync pulses.
The bright strip was not looked at here.

Mark, who saw pictures during the matrix run: "no bright strips during the test, only some broken timing issues, but other than that the images looked much cleaner". Touch was off in all these runs. Which modes had the timing problems is not recorded, the run included timings meant to fail.

### What Mark saw, matrix modes, touch off from the start

`mode_check.py --pick`, journal `mode-check-10-pick.jsonl`, 20:32. All 17 matrix modes marked good, no strip, no flicker, no errors. Text on the picture "ok and readable".
Two of these modes are the same as at 19:35, where both had the strip: 16 bit 160 MHz 1280 pulses, VFP 151 and 571. Each mode restarts the panel in both rounds. Known differences: the touch part was started with the panel at 19:35 and stayed off at 20:32, about an hour more running time, and the label in the picture.
So touch at the start is the main suspect, not proven. Check: the same mode started with touch on again.

### Touch on after the picture started

Mark, with `p` in `mode_check.py`: "enabling and disabling causes the touch flicker". Earlier answer to the comparison with `--touch`: "yes, exactly", no marks saved. So the late start of touch does not avoid the flicker.
It fits the quote in INVESTIGATION.md line 278 (two lanes, "does a load of things within panel based on the video clock (even touch screen polling!)"). The mechanism is not measured. 60 Hz alone is not enough, the 60 Hz modes flickered with touch on too.
Result: the 17 modes of the matrix hold with touch off. Touch on two lanes is open.

### Live firmware read, prepared and dropped

`fwlive.py` reads the running touch firmware without 10 10 and with access opened by 1F, and the six firmware display registers with touch off and on. Not run. Mark: touch running already gives the strip and flicker, touch in reset a clean picture, so the reads change nothing that ships. They would only matter for touch and a clean picture together. The component keeps touch of the 10.1 inch in reset and its README names the limit.

### Live firmware read

Mark asked to read what was missing. `fwlive.py --run`, 22:08, journal and files `../../rpi-touch-display-2-drivers/ILI79600A-Firmware/touch-memory-live.*`. 60 Hz grid, touch started before the picture as the Pi driver does, access opened with 1f, no 10 10, data memory 20000 to 2ffff read twice, 27 s, ID 000a00f0, no errors.

| Byte | Old dump, 10 10 and 25 | Live |
|---|---|---|
| 22c08 sync stop | 01 | 00 |
| 22c07 | 01 | 00 |
| 21a59 | 01 | 00 |
| 21a82, makes d91c return 1 | 00 | 01 |
| 21a78 state | 02 | 02 |

Status words unchanged across the read: 48008 0064d900 (bit 10, display interrupt, 0), 48088 80000403, 4502c 12001080, 71060 07070106 (bit 10 0). Correction: these are bytes in memory order. As little endian words: 48008 00d96400 (bit 10 display interrupt 1, bit 14 1), 48088 03040080 (bit 14 0), 4502c 80100012, 71060 06010707 (bit 10 0). Confirmed by `touch-order.jsonl`, which reads the same words.
2623 bytes changed between the two live passes, mostly 2d000 to 2ffff and 23000. So the firmware runs and works on data. The rows "stuck before its first calibration" and "restarts because d91c returns 0" were caused by the old dump. The cause of the strip is still not shown.

### Touch sensing stopped and restarted, chip running

Step 2 of the plan. Journal `sense-toggle.jsonl`, 22:31 and again 22:32 to 22:33. Running 60 Hz grid, touch started before the picture. Command 01 01 00 (one blink) and 01 01 01 (two blinks) to 0x41, 8 s each, three times per run, all accepted, no errors, no restart. Whether sensing really stopped is not measured.
Mark, second run: "the strip goes from solid to a lighter variant with flicker". Mark after the run, sensing on: "right now I see the lighter flickering one". So sensing on gives a lighter strip with flicker, sensing off a solid strip without flicker. The flicker follows the sensing, the strip stays with the chip running and not sensing.

### Touch before or after the picture

Step 3. Journal `touch-order.jsonl`. Starts A (touch before the picture) and B (touch 5 s after), interrupt bits read right after each touch start. Mark: "no change", "this is the wrong direction". Stopped by me before the end. The start order does not change the strip.

### Back porch 28, 46, 100 at the same refresh rate

Prediction from `strip-investigation.md` line 82: 36, 18, 0 disturbed lines. Journal `strip-vbp.jsonl`, 22:51 to 22:52, 57.6 Hz, touch on, no errors. Mark: "no", no change between the three, "only now it is solid again" with VBP 100 left on. The model of a disturbance ending at line 68 fails.

### Byte clock and 240 MHz

Journal `strip-rate.jsonl`. Run 1, 1000 Mbps (125 MHz byte clock as on the Pi), 120 MHz pixel clock, 40 Hz, sensing on, 3 minutes. Then 240 MHz pixel clock at 1500 Mbps, 60 Hz (HFP 360, VFP 548), through a burst rule that let the link fit on average over a line. Mark: "the strip is still there", "so roll that experiment back". Rule, tests and firmware rolled back. Neither the Pi byte clock nor 240 MHz removes the strip.

### Display registers in four touch states, two lanes

Journal `touch-states.jsonl`, values `touch-states.json`, 23:09 to 23:17. 60 Hz 16 bit, picture running throughout, no errors. DSI reads of pages 00 01 02 03 05 06 08 0b 0e 10 11 12 14, registers 00-fe, in the order touch in reset, sensing on (touch released, 10 s), sensing off (01 01 00), touch in reset again (0201). Only 4 of 3315 differ, all page 0b: f7 02>03 and f8 80>90 only while sensing runs. 8e and c5 vary without following touch. No display register differs between touch in reset and sensing off, so the solid strip does not come from a lasting display register change in these pages.

### 05:17 bit 4 cleared before touch start

Journal `strip-0517.jsonl`, 23:18 to 23:19. Fresh picture, touch in reset, 05:17 13 > 03 (read back 03, still 03 after touch), then touch released, 20 s. Control: same with 13. Mark: "for a brief moment, the white strip was gone without the fading effect and now it is back". Rerun with the cleared bit alone for 60 s.
Rerun 23:20:01 to 23:21:01, 05:17 = 03 held for 60 s with touch running. Mark: "no effect anymore". The brief clean moment in the first run fits the seconds before touch release, when every fresh start is clean. 05:17 bit 4 does not remove the strip.

### Touch registers and the charge hypothesis

Journal `touch-regs.jsonl`, values `touch-regs.json`. 14 touch registers read three times in sensing on, off, on again, debug access with the processor running. Sensing off sets 40018[18], 47000[16], 4020c 00980098, clears 8104c[0] and 850a8[0], 48010 drops to 00000020. 85080 40044000 (bit 10 clear), 80290, 850f4, 4801c, 81e94 constant. Mark: strip still there. Explains the flicker, not the strip.
Leading hypothesis (pasted note, `strip-investigation.md`): drive imbalance on the first common electrode block, stored as ionic charge in the LCD. Fits the fixed position under every VBP and VFP, the strip with sensing off, and the fade over minutes that Mark already saw. Open: why two lanes create the imbalance. The P4 cannot make the Pi's 166.67 MHz (160 and 240 MHz dividers, APLL up to 125 MHz, `clk_tree_defs.h` 450, `INVESTIGATION.md` 80). `pi/two-lane.sh install 2` at 166.67 MHz on a Pi 5 would separate the panel's two-lane mode from our clock. Not run.

### Touch register 85080 bit 10

Journal `touch-85080.jsonl`, 23:30 to 23:31. Picture running, sensing on. Write 40044400 to 85080 through debug access with the processor running (25 + address + data). Read back 40044000 right after, at 20, 40, 60 s and after the restore. The bit never stuck, so nothing was tested. Mark: "the strip got only more pronounced for a brief time", which fits the backlight blink used as the marker.
Rerun without blinks, 23:32 to 23:33: one write, then 177 writes 50 ms apart. Bit 10 reads back 0 because the firmware writes the same value (97a2, block-37000 asm.txt 13545-13552), so it acts as a trigger.
Burst at 1 MHz, journal `touch-85080-burst.jsonl`, 23:37:02 to 23:37:12. New verb `i2cburst` sends from the P4 without pauses through a second 1 MHz handle for 0x41 only. 69708 writes in 10 s (about 7000 per second), all ok, no errors, picture kept running. Mark: "yeah, no effect".

### Pi line timing at 240 MHz

Journal `strip-pi-line.jsonl`, 23:46:58. Burst rule restored with its tests (fails on the old code, passes now). 240 MHz, 1500 Mbps, HFP 586 HSYNC 10 HBP 30 (1826 clocks, 7.608 µs like the Pi), VFP 238 VSYNC 4 VBP 28 (2190 lines like the Pi), 60.016 Hz, touch on. 1801 underruns in 1801 frames. Mark: "image is cyan and the strip is there". Not a clean test: the pixel data underran every frame. Whether sync timing held is not measured. Cause of the underruns not proven, guess memory read rate (480 MB/s, every clean mode needs 360 MB/s or less).
Rerun 23:48:22 with `pattern=bars` (DSI bridge generator, no memory reads), same Pi line timing, 60.016 Hz, touch on, no errors. Mark: "pattern is there and so is the strip. now the strip clearly shows a separating line". Clean picture at the Pi's exact line duration and line count still has the strip. Line timing between display and touch is ruled out as the cause. The memory read rate guess for the cyan run fits.

### Strip shape and the last lines

Journal `edge-check.jsonl`, 160 MHz grid, touch on. Mark's photo (Desktop/Bild.jpeg): red and green corner squares mark the first lines, so the strip covers about lines 0 to 35 (grid line 100 sits about 100 photo pixels from the border). A thin dark line runs about 15 lines in, full length. Inside the strip all colours wash toward white (red to pink, grey to light grey), so contrast is lost there rather than light added. Mark: "the left edge is clean, no distortion, no artifacts". The last lines, which share measurement groups 0 and 47 with the first row (`strip-investigation.md` 142), show nothing.
