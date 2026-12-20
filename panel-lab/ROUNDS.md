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

Read from working memory 00000 to 2ffff over I2C 0x41 with `fwdump.py`, twice, 136 of 196608 bytes differ, all in data memory. No flash read: every flash read in the Motorola driver first writes key 66aa55. Dumps stay local in `../storage/panel-lab-runs/touch-memory-a.bin` and `-b.bin`. Processor: Andes NDS32 little endian, gp 22f20, instruction table 11b10.

| Finding | Evidence |
|---|---|
| Firmware uses fixed display registers 05:17, 05:4b, 05:4c, 0b:be, 02:3f, 14:f0 only | All 13 call sites of aa0a and aac6. Commands d1 and d2 can pass any address from I2C |
| So the touch firmware does not select the lane count | Same |
| It is stuck before its first calibration | Stack 73ee, 72e4, 6f8a in every sample, with and without video. State 21a78 is 2 |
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
| Other burst values, for example clock lane zero, trail and post alone | Never tried | |
| Escape clock and slow to fast switch times (50, 104, 46, 128 in ESP-IDF) | Never tried | |
| P4 output level and termination | Never tried | Close to a voltage setting, owner decides |
| Sending the panel setup in fast mode, as the Pi does | Never tried with a valid check | |
| Cable and second lane | Open | No other panel has taken fast packets through this cable |
