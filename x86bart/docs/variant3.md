# Variant 3 on the Mac, 20 December 2026

**Keep the single safe interval for RAM writes. Test direct guest state in functions using LOAD and preserve locals in functions using LOAD16.** This combination reduced utility run ratios by 3.58 to 6.88 and linked ratios by 2.23 to 3.19. Game changes were below 0.1. The hard limit still fails. No production change.

## In-place access under the 8 and 4 limits

Each cell gives run / module in RV instructions per x86 instruction from `check.py limit`. The baseline allows 8 for each measure. The Tier target is 4. QEMU counts are informational.

| Program | Single range | GPRs | State | Packed restart | Partial writes | Mixed |
|---|---:|---:|---:|---:|---:|---:|
| WOLF3D | 5.11112 / 19.55386 | 5.47857 / 17.84775 | 7.32857 / 17.05076 | 7.33412 / 16.63332 | 7.32145 / 16.98361 | 5.11095 / 19.54032 |
| TOPBENCH | 9.18247 / 19.31299 | 10.62190 / 18.25975 | 11.43590 / 17.84070 | 11.47166 / 17.44632 | 11.03621 / 17.64216 | 9.18239 / 19.24226 |
| CHKDSK | 22.56499 / 19.36070 | 20.94686 / 19.25664 | 18.20521 / 18.52338 | 18.33767 / 18.36751 | 15.68870 / 16.17322 | 15.68870 / 16.17322 |
| FC | 17.30996 / 17.94732 | 16.61046 / 18.13882 | 15.77787 / 17.71179 | 15.96090 / 17.39940 | 13.52546 / 15.27483 | 13.52546 / 15.27483 |
| MEM | 18.81574 / 18.51708 | 17.96106 / 18.91430 | 17.12245 / 18.82526 | 17.21935 / 18.34747 | 15.23870 / 16.29026 | 15.23870 / 16.29026 |

- **GPRs** replaces the eight locals and their entry and exit copies in [aot_gen.h](../runtime/aot_gen.h#L97) with direct references to AotState. **State** adds flag operands, flag operation and segment bases. Local steps and the restart labels stay. The results include changes to register pressure throughout each function. They cannot isolate the cost of the prologue.
- **Packed restart** adds one IP and flag word to each slow call in State. The helper publishes IP and flag operation only on a fault or veto. The caller still checks status, writes steps and returns on failure. This saved 0.16 to 0.48 linked instructions per x86 instruction over State, with higher execution counts on all five. Reject it. Adding restrict to the state pointer changed neither ratio.
- **Partial writes** starts from State. Replace masked byte and word deposits with stores to the corresponding part of the register on little-endian RV32. FC has 3,057 occurrences of the word mask in the original generated source. **Mixed** uses those changes only for LOAD functions. LOAD16 functions retain their original code. This uses the existing lowering choice without selecting individual programs or changing tiny386.

Mixed distances use measured value minus limit. Packed sizes exclude the envelope.

| Program | Run vs 8 | Linked vs 8 | Run vs 4 | Linked vs 4 | Packed bytes |
|---|---:|---:|---:|---:|---:|
| WOLF3D | -2.88905 | +11.54032 | +1.11095 | +15.54032 | 1,950,188 |
| TOPBENCH | +1.18239 | +11.24226 | +5.18239 | +15.24226 | 3,830,744 |
| CHKDSK | +7.68870 | +8.17322 | +11.68870 | +12.17322 | 271,764 |
| FC | +5.52546 | +7.27483 | +9.52546 | +11.27483 | 258,064 |
| MEM | +7.23870 | +8.29026 | +11.23870 | +12.29026 | 529,992 |

TopBench exceeds the slot by 685,016 bytes. Its text alone exceeds the slot by 312,712 bytes. The mixed modules replayed the five fresh recordings per program with the ordinary step accounting. The linked modules have load and store instructions of all three widths and the translated-byte map. The original shared access functions are absent. Sample counts and x86 denominators matched between trials. The change to veto handling relative to production still leaves the coverage gaps described below. No new ceilings.

Reproduce by applying `patch -s -d "$stage/x86bart" -p1 -F0 < x86bart/docs/in-place-state.patch` immediately after variant3.patch in the recipe below. The [patch](in-place-state.patch) combines three separately measured batches. The combined patch applied and parsed. Peak sampled trial storage across the batches was 1,337,831,424 bytes. Each retained zero. The unchanged production focused check with ratios passed in 12.69 seconds. The scratch candidates ran the limit Gate only.

Before adoption, check upper halves and high-byte writes with nonzero register sentinels, fault and veto exits after partial updates, and what services can observe before function return. Direct state exposes intermediate writes sooner. The original exact verifier remains unchanged.

## Where Mixed spends linked instructions

These are integer numerators from `check.py limit`. Divide each by the x86 denominator in its column. They sum exactly to the linked total. The [classification rules](../SUITE.md#baseline-ratio-gates) are estimates based on generated C lines and the final instructions. Compiler scheduling, macro expansion and merged paths limit what can be inferred from one line. The first pass charged nested far calls to function entry. A regression test now covers both the nested stores and the following chain.

| RV instructions | Wolf3D | TopBench | CHKDSK | FC | MEM |
|---|---:|---:|---:|---:|---:|
| Work | 109,749 | 240,651 | 23,846 | 19,175 | 37,507 |
| Address and segment | 81,354 | 190,968 | 13,663 | 16,534 | 34,750 |
| Checks in place | 74,780 | 160,975 | 7,895 | 7,687 | 16,963 |
| Slow call and test | 69,893 | 173,366 | 7,388 | 7,886 | 16,889 |
| Restart | 33,912 | 81,835 | 2,844 | 3,314 | 9,349 |
| Exit jump | 18,431 | 31,300 | 2,405 | 2,525 | 5,387 |
| Step counting | 8,903 | 11,918 | 1,604 | 1,367 | 2,356 |
| Entry and exit | 70,451 | 101,025 | 9,594 | 7,712 | 11,598 |
| Block ends | 27,487 | 65,903 | 3,867 | 3,889 | 6,837 |
| Spills | 112,881 | 101,037 | 66 | 144 | 172 |
| Translated data | 0 | 13,760 | 0 | 0 | 3,955 |
| Runtime | 1,524 | 2,002 | 497 | 520 | 605 |
| Linked total | 609,365 | 1,174,740 | 73,669 | 70,753 | 146,368 |
| x86 denominator | 31,185 | 61,050 | 4,555 | 4,632 | 8,985 |

Work is largest in four modules. Wolf3D has more stack transfers than work. On TopBench, work includes 40,563 immediate loads and 35,527 moves. In the utilities the three common instructions are word loads, word stores and halfword stores. Some transfers implement required guest effects. Zeroing the largest category as a thought experiment would still leave 15.92, 15.30, 10.94, 11.14 and 12.12 respectively. These subtractions assume every other count stays unchanged. They are neither achievable floors nor alternative measurements.

### Removing redundant transfers

Run / module, in RV instructions per x86 instruction. All rows use the same x86 counts per program. Every trial failed the hard limit.

| Trial | Wolf3D | TopBench | CHKDSK | FC | MEM |
|---|---:|---:|---:|---:|---:|
| mixed | 5.11095 / 19.54032 | 9.18239 / 19.24226 | 15.68870 / 16.17322 | 13.52546 / 15.27483 | 15.23870 / 16.29026 |
| save | 5.25280 / 19.10627 | 9.54030 / 18.90049 | 16.53965 / 15.67201 | 14.05910 / 14.89270 | 15.93517 / 15.97251 |
| flags | 5.95587 / 18.57178 | 9.19933 / 18.18446 | 15.68870 / 16.17322 | 13.52546 / 15.27483 | 15.23870 / 16.29026 |
| segments | 5.88882 / 18.38034 | 9.57892 / 18.08179 | 15.68870 / 16.17322 | 13.52546 / 15.27483 | 15.23870 / 16.29026 |
| reload | 5.11062 / 19.53981 | 9.18239 / 19.24226 | 15.68870 / 16.17322 | 13.52546 / 15.27483 | 15.23870 / 16.29026 |
| regions | 5.11093 / 19.58419 | 9.16470 / 19.25541 | 15.68870 / 16.17322 | 13.52546 / 15.27483 | 15.23870 / 16.29026 |
| cold | 5.11026 / 18.76434 | 9.19933 / 18.18446 | 15.68870 / 16.17322 | 13.52546 / 15.27483 | 15.23870 / 16.29026 |
| straight | 5.11053 / 19.13917 | 9.09398 / 18.54714 | 15.68870 / 16.17322 | 13.52546 / 15.27483 | 15.23870 / 16.29026 |

The save trial uses GCC `-msave-restore` to share callee saves and restores. It reduced every linked ratio and raised every run ratio. On Wolf3D objdump skipped two bytes immediately before `__riscv_save_12`. Disassembling zeroes identified a single `0000 unimp` after an unconditional jump. Both Gate listings now count padding and check the full text length.

Flags moves the four condition-code fields of LOAD16 functions into AotState. Segments also moves ES and CS bases. Storing flags directly cut TopBench work by 21,470 instructions and spills by 35,223. It cost Wolf3D 0.845 RV/x86 at run time. Neither trial changed the utilities, whose Mixed functions already use direct state.

Reload enables GCC's redundant load elimination after register allocation. Regions switches register allocation from one region to all regions. Both missed the 0.1 threshold. Cold keeps local flags in existing hot files and uses direct flags in other LOAD16 functions. It made TopBench smaller but increased its run count. Straight also keeps local flags in functions containing BACK. This is a syntactic filter. It cannot establish that the remaining functions have no loops.

**Carry straight forward in scratch.** Relative to Mixed, Wolf3D lost 12,510 instructions including 8,727 fewer spill transfers. TopBench lost 42,437 including 14,149 fewer work instructions and 19,333 fewer spill transfers. Both run counts fell, with neither reduction reaching 0.1. The utility numbers stayed unchanged. The largest categories remain. No required guest operation can simply be deleted.

| Program | Run vs 8 | Linked vs 8 | Packed bytes |
|---|---:|---:|---:|
| WOLF3D | -2.88947 | +11.13917 | 1,925,884 |
| TOPBENCH | +1.09398 | +10.54714 | 3,737,672 |
| CHKDSK | +7.68870 | +8.17322 | 271,764 |
| FC | +5.52546 | +7.27483 | 258,064 |
| MEM | +7.23870 | +8.29026 | 529,992 |

TopBench is 591,944 bytes over the slot before sealing. The measurements cover recorded calls. Early flag publication could change what a service sees. Recheck that boundary before adoption. The two batches peaked at 1,480,482,816 and 1,474,482,176 sampled scratch bytes and retained zero trial bytes.

For reproduction, apply `patch -s -d "$stage/x86bart" -p1 -F0 < x86bart/docs/mixed-frame.patch` after both patches above in the disposable recipe below. Leave `MIXED_ALLOCATION` unset for the first batch. Export `MIXED_ALLOCATION=1` for the second batch. The [scratch patch](mixed-frame.patch) combines the trial variants. Each batch starts with the in-place recorder. An over-limit verdict is expected. Mixed stays outside production. Its three adoption checks and slot requirement above still apply.

## Compact restart, Wolf3D splits and entry cost, 21 December

The compact trial uses State. The other trials start from straight, the selective flag policy above. Each row below comes from the same `check.py limit` Gate with step counting. The linked binary replays recorded calls. This evidence does not establish exact fault recovery, service visibility or P4 timing.

| Program | Emergency RV/x86, State to compact | Sites | Text saved, bytes | Table, bytes | Packed growth, bytes |
|---|---:|---:|---:|---:|---:|
| WOLF3D | 3.765 to 2.136 | 21,469 | 33,840 | 128,814 | 93,200 |
| TOPBENCH | 4.594 to 2.663 | 47,894 | 54,064 | 287,364 | 233,300 |
| CHKDSK | 2.777 to 1.674 | 2,808 | 1,246 | 16,848 | 15,604 |
| FC | 2.966 to 1.706 | 2,694 | 1,516 | 16,164 | 14,648 |
| MEM | 3.522 to 1.885 | 5,867 | 12,480 | 35,202 | 22,724 |

Emergency sums slow, restart and exit. Text saved is the net change across the linked text. Packed growth includes padding and read-only sections. Six bytes buy a sorted 32-bit cold call return PC and a 16-bit guest IP. The post-link check found unique keys pointing at jump opcodes. Only failure looks up the IP. The shared helper skips a four-byte exit jump on success. A conditional branch alone supplies no PC on RV32.

State uses memory for guest registers and segments. The trial publishes steps and pending flag operation and forces state visible before each access. Those stores exceed the requested address, compare, branch and access sequence. Cold argument setup, call and exit jump remain per site. The split assigns much of publication to work and checks by source line. TopBench lost 117,916 emergency instructions and gained 128,311 in work and checks combined. Every program ran more instructions and grew in bytes. Even four bytes per site would exceed net text saved on all five. Reject this implementation. The experiment leaves open a different state publication strategy.

The ten functions with the most Wolf3D stack transfers outside frame lines account for 25,867 of 104,154. This is a static proxy for spills. The Gate groups disassembly suffixes under their original function number. Each split divides blocks in source order. Crossing pieces writes state back and re-enters through a dispatcher. The controls retain the original selective flags. Both cuts increased total spills, frame cost, run count and linked count. The other four programs matched straight in every column. No conclusion about a split chosen by live ranges.

| Wolf3D | Straight | Halves | Quarters |
|---|---:|---:|---:|
| aot_f555 | 5067 | 5179 | 5052 |
| aot_f532 | 2593 | 2646 | 3027 |
| aot_f260 | 2563 | 2681 | 2641 |
| aot_f264 | 2558 | 3373 | 3863 |
| aot_f217 | 2500 | 2637 | 2553 |
| aot_f232 | 2453 | 2404 | 2099 |
| aot_f231 | 2161 | 2396 | 2661 |
| aot_f269 | 2132 | 2597 | 3224 |
| aot_f274 | 1966 | 2342 | 2324 |
| aot_f262 | 1874 | 1922 | 2376 |
| Ten combined | 25867 | 28177 | 29820 |

Entry restores unsplit straight and specializes the safe store interval using the image length that [aot_import](../runtime/aot_run.h#L372) sets. Every module grew. Leave adds direct EIP updates in place of the local copy. Utility writeback counts fell by 733, 456 and 471 respectively for CHKDSK, FC and MEM. All five run and module counts rose. These trials cover translated function boundaries. The recorder calls functions directly, so the surrounding emulator import, export and dispatch costs remain outside the measurement.

**Keep straight in scratch.** TopBench still takes 3,737,672 bytes before sealing. No candidate meets both limits on any program. The exact verifier and translator remain unchanged.

Run and module use RV instructions per x86 instruction. The twelve integer columns sum to RV total, divided by x86 sites for module. Attribution is approximate. Line tables show where instructions landed and can group several operations under one macro.

| Trial | Program | Run | Module | x86 sites | RV total | Work | Address | Checks | Slow | Restart | Exit | Steps | Frame | Blocks | Spills | Data | Runtime |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| state | WOLF3D | 7.32857 | 17.05076 | 31185 | 531728 | 129296 | 116499 | 70042 | 67167 | 29952 | 20303 | 8442 | 41506 | 28818 | 18164 | 0 | 1539 |
| state | TOPBENCH | 11.43590 | 17.84070 | 61050 | 1089175 | 241881 | 256600 | 148671 | 164169 | 69415 | 46880 | 11984 | 63227 | 68762 | 287 | 15309 | 1990 |
| state | CHKDSK | 18.20521 | 18.52338 | 4555 | 84374 | 35051 | 13050 | 7905 | 7398 | 2846 | 2405 | 1602 | 9723 | 3851 | 46 | 0 | 497 |
| state | FC | 15.77787 | 17.71179 | 4632 | 82041 | 30772 | 16054 | 7773 | 7897 | 3314 | 2528 | 1371 | 7828 | 3862 | 122 | 0 | 520 |
| state | MEM | 17.12245 | 18.82526 | 8985 | 169145 | 61291 | 33220 | 17230 | 16901 | 9350 | 5396 | 2358 | 11720 | 6737 | 148 | 4189 | 605 |
| compact | WOLF3D | 8.60312 | 16.68658 | 31185 | 520371 | 166603 | 117084 | 105420 | 44983 | 2 | 21638 | 7482 | 25915 | 26462 | 3063 | 0 | 1719 |
| compact | TOPBENCH | 12.33077 | 17.56581 | 61050 | 1072393 | 304056 | 256119 | 214807 | 114754 | 3 | 47791 | 11759 | 40645 | 63909 | 147 | 16299 | 2104 |
| compact | CHKDSK | 18.87295 | 18.58156 | 4555 | 84639 | 39692 | 12973 | 11756 | 5013 | 1 | 2613 | 1624 | 6608 | 3658 | 38 | 0 | 663 |
| compact | FC | 16.77068 | 17.88212 | 4632 | 82830 | 36184 | 15923 | 11998 | 5269 | 0 | 2634 | 1392 | 5261 | 3375 | 108 | 0 | 686 |
| compact | MEM | 18.82803 | 18.87301 | 8985 | 169574 | 72183 | 32798 | 26068 | 11359 | 0 | 5575 | 2439 | 8083 | 5797 | 132 | 4369 | 771 |
| straight | WOLF3D | 5.11053 | 19.13917 | 31185 | 596855 | 109355 | 81418 | 74503 | 70508 | 33191 | 18855 | 8838 | 67413 | 27096 | 104154 | 0 | 1524 |
| straight | TOPBENCH | 9.09398 | 18.54714 | 61050 | 1132303 | 226502 | 191150 | 161236 | 173393 | 78761 | 33174 | 12066 | 94153 | 64402 | 81704 | 13760 | 2002 |
| straight | CHKDSK | 15.68870 | 16.17322 | 4555 | 73669 | 23846 | 13663 | 7895 | 7388 | 2844 | 2405 | 1604 | 9594 | 3867 | 66 | 0 | 497 |
| straight | FC | 13.52546 | 15.27483 | 4632 | 70753 | 19175 | 16534 | 7687 | 7886 | 3314 | 2525 | 1367 | 7712 | 3889 | 144 | 0 | 520 |
| straight | MEM | 15.23870 | 16.29026 | 8985 | 146368 | 37507 | 34750 | 16963 | 16889 | 9349 | 5387 | 2356 | 11598 | 6837 | 172 | 3955 | 605 |
| halves | WOLF3D | 5.19791 | 19.20574 | 31185 | 598931 | 108961 | 81419 | 73378 | 70521 | 32448 | 18775 | 8805 | 69449 | 27187 | 106464 | 0 | 1524 |
| quarters | WOLF3D | 5.21866 | 19.28228 | 31185 | 601318 | 108722 | 81498 | 72468 | 70555 | 32129 | 18789 | 8806 | 71369 | 27351 | 108107 | 0 | 1524 |
| entry | WOLF3D | 5.10889 | 19.18814 | 31185 | 598382 | 109453 | 81317 | 74590 | 70507 | 33258 | 18837 | 8832 | 68259 | 27141 | 104664 | 0 | 1524 |
| entry | TOPBENCH | 9.11909 | 18.57035 | 61050 | 1133720 | 226714 | 191053 | 161257 | 173469 | 78785 | 33153 | 12064 | 95396 | 64403 | 81664 | 13760 | 2002 |
| entry | CHKDSK | 15.87927 | 16.19802 | 4555 | 73782 | 23845 | 13662 | 7894 | 7388 | 2844 | 2405 | 1604 | 9710 | 3867 | 66 | 0 | 497 |
| entry | FC | 13.60963 | 15.29167 | 4632 | 70831 | 19175 | 16534 | 7687 | 7886 | 3314 | 2525 | 1367 | 7790 | 3889 | 144 | 0 | 520 |
| entry | MEM | 15.34456 | 16.30451 | 8985 | 146496 | 37505 | 34750 | 16965 | 16889 | 9349 | 5387 | 2356 | 11726 | 6837 | 172 | 3955 | 605 |
| leave | WOLF3D | 5.66895 | 19.51095 | 31185 | 608449 | 110333 | 81102 | 75653 | 71646 | 24794 | 15703 | 8743 | 77338 | 38361 | 103252 | 0 | 1524 |
| leave | TOPBENCH | 9.30624 | 19.07181 | 61050 | 1164334 | 229634 | 190824 | 162418 | 175157 | 85213 | 30930 | 12037 | 102998 | 78561 | 79953 | 14607 | 2002 |
| leave | CHKDSK | 16.54194 | 16.56026 | 4555 | 75432 | 23589 | 13687 | 7808 | 7446 | 2870 | 2479 | 1611 | 8966 | 6413 | 66 | 0 | 497 |
| leave | FC | 14.18200 | 15.55246 | 4632 | 72039 | 19048 | 16546 | 7686 | 7910 | 3286 | 2587 | 1371 | 7345 | 5596 | 144 | 0 | 520 |
| leave | MEM | 15.98727 | 16.61180 | 8985 | 149257 | 37183 | 34759 | 17286 | 16934 | 10131 | 5530 | 2373 | 11222 | 9223 | 172 | 3839 | 605 |

Use the disposable recipe below. Apply `in-place-state.patch` then [compact-state.patch](compact-state.patch) after `variant3.patch` with the same patch options. Leave `SPLIT_WOLF` unset for State and compact. Export `SPLIT_WOLF=1` for straight, halves, quarters, entry and leave. Guarded runs took 105.3 and 135.3 seconds. Sampled scratch peaks were 1,474,904,064 and 1,451,864,064 bytes. Both retained zero trial bytes. Each completed with the expected hard-limit failure.

## Historical Gate results

The following tables, including the rejected cold linking jump, retain the withdrawn 1.1 times QEMU operation limit for historical comparisons. Current reruns print the new distances.

The lost access study reported 4.7 and 8.5 for the games and about 4.30 MB for TopBench. This reconstruction implements the described design with the current runtime. It does not reproduce those numbers. The previous byte-only trial kept the shared game RAM functions and cannot answer this question.

Each cell gives the value and the excess over the limit in parentheses, both in RV instructions per x86 instruction. Differences use unrounded counts. A movement under 0.1 earns no credit. All candidates use the same five seeds per program and the same recording within a comparison. The module count includes both paths.

### Executed

| Program | Limit | In place | Shared slow paths | Single range | Cached bounds |
|---|---:|---:|---:|---:|---:|
| WOLF3D | 4.25218 | 6.06781 (+1.81563) | 5.89604 (+1.64386) | 5.11112 (+0.85893) | 4.97597 (+0.72378) |
| TOPBENCH | 4.86114 | 9.78571 (+4.92457) | 9.43678 (+4.57564) | 9.18247 (+4.32132) | 9.05786 (+4.19672) |
| CHKDSK | 4.96406 | 22.12600 (+17.16194) | 22.36201 (+17.39795) | 22.56499 (+17.60093) | 22.58782 (+17.62375) |
| FC | 4.76845 | 16.86095 (+12.09250) | 17.69762 (+12.92918) | 17.30996 (+12.54152) | 17.45811 (+12.68966) |
| MEM | 5.12417 | 18.97364 (+13.84947) | 19.03940 (+13.91523) | 18.81574 (+13.69157) | 18.89360 (+13.76943) |

### Linked

| Program | Limit | In place | Shared slow paths | Single range | Cached bounds |
|---|---:|---:|---:|---:|---:|
| WOLF3D | 5.26935 | 26.36251 (+21.09317) | 21.24550 (+15.97616) | 19.55386 (+14.28451) | 20.31384 (+15.04449) |
| TOPBENCH | 5.31023 | 29.21717 (+23.90693) | 22.36735 (+17.05712) | 19.31299 (+14.00276) | 20.78554 (+15.47530) |
| CHKDSK | 5.05469 | 24.61120 (+19.55651) | 20.93019 (+15.87550) | 19.36070 (+14.30602) | 20.07442 (+15.01974) |
| FC | 5.25516 | 22.81045 (+17.55529) | 19.48294 (+14.22778) | 17.94732 (+12.69216) | 18.67876 (+13.42360) |
| MEM | 5.30461 | 25.21002 (+19.90541) | 20.75459 (+15.44998) | 18.51708 (+13.21248) | 19.48058 (+14.17597) |

### Packed bytes before sealing

| Program | In place | Shared slow paths | Single range | Cached bounds |
|---|---:|---:|---:|---:|
| Wolf3D | 2,609,548 | 2,153,296 | 1,951,548 | 2,038,516 |
| TopBench | 5,811,652 | 4,547,140 | 3,844,240 | 4,166,232 |
| CHKDSK | 389,676 | 343,572 | 316,020 | 327,484 |
| FC | 366,940 | 324,380 | 297,916 | 309,532 |
| MEM | 778,020 | 667,188 | 594,256 | 623,720 |

The current shared TopBench binary has 256 header bytes, 2,574,326 text bytes, two padding bytes and 350,856 read-only data bytes, totaling 2,925,440. In-place access adds 2,865,022 text bytes and 21,192 map bytes and removes two padding bytes. That accounts for all 2,886,212 extra bytes. The single range leaves 3,471,936 text bytes and 372,048 read-only data bytes. All savings from the initial in-place build are in text. The 1,264,512 bytes saved by sharing slow paths include compiler layout and register allocation effects. They do not establish the cause of the historical 1.26 MB difference.

## What moved

1. **In place.** All widths of ordinary reads, reads for write and stores use direct RAM in translated functions. A store near the program checks a bitmap of translated bytes, including patched sites, before calling the code-store service. The exact verifier is unchanged. The five linked modules have `aot_code_bits`, direct RAM operations and no shared `aot_read*` or `aot_write*` fast functions.
2. **Shared slow paths.** Each width and access kind has one slow helper per module. Loads return the value and fault status together. The store helper handles the bitmap, veto, exceptional RAM store and non-RAM service. Calling sites still test the RAM bound and the image range.
3. **Single range.** Each function computes the safe interval from the image end up to, excluding, `0x9fffd`. Overflow or an empty interval disables direct stores. Unsigned subtraction sends addresses below the interval, including safe low RAM, to the helper. That helper handles the entire store. The three-byte margin preserves the original wide access boundary. The last three byte addresses still use RAM through the helper. Reads retain the original width-specific bounds.
4. **Cached bounds.** Hold both bounds in function locals. Safe RAM below and above the image can use the direct path. This helped game execution relative to the single range while increasing linked cost on every program.

## Can an ordinary branch identify its access?

No. In [the RV32 executor](../tests/ratio/rv32.h#L109), a taken conditional branch changes the PC and writes no link register. The signed, even displacement spans −4096 through +4094. The current shared Wolf3D module has memory call sites 1,170,382 bytes apart. FC has slow service call sites 303,438 bytes apart. A single conditional target cannot reach both extremes in either layout.

The Mac counterexample links this RV32 code at 0x4a000000 with compression disabled. Enter each site separately with the same registers and a1 = 0xa0000. Snapshot all 32 integer registers on entry to slow in the Gate executor. Both branches arrive at 0x4a000018 with identical snapshots, including ra = 0xdead0000. Changing a1 to 0xb0000 in just one run distinguishes the snapshots. A table with keys 0x4a000004 and 0x4a000010 can store different restart IPs, but the handler cannot select between them.

```asm
site1: lui a2,0xa0
       bgeu a1,a2,slow
       lw t0,0(a1)
site2: lui a2,0xa0
       bgeu a1,a2,slow
       lw t0,0(a1)
slow:  ret
       nop
```

### Register pressure control on FC and Wolf3D

The following are single-range builds with the existing fault exits. The live control requires all eight guest GPRs in arbitrary integer registers at each FIP using an empty volatile asm with input operands. Fixed uses the same constraint with EAX through EDI in guest order assigned to s2 through s9 at those points. This tests register assignment at instruction boundaries. It does not reserve the registers globally.

| Program and constraint | Run, excess | Module, excess | Stack traffic after pairing per x86 | Linked SP-relative load/store bytes |
|---|---:|---:|---:|---:|
| FC ordinary | 17.30996 (+12.54152) | 17.94732 (+12.69216) | 2.13706 | 21,604 |
| FC live | 17.95962 (+13.19117) | 19.36852 (+14.11336) | 2.66507 | 35,342 |
| FC fixed | 18.49262 (+13.72417) | 20.13990 (+14.88474) | 2.78216 | 39,484 |
| Wolf3D ordinary | 5.11112 (+0.85893) | 19.55386 (+14.28451) | 0.07038 | 256,148 |
| Wolf3D live | 5.17154 (+0.91936) | 21.75533 (+16.48598) | 0.07855 | 394,548 |
| Wolf3D fixed | 5.68748 (+1.43529) | 21.32189 (+16.05254) | 0.10519 | 334,876 |

Use the execution and module limits above. The Gate replay counted stack accesses, subtracting matched saves and reloads of incoming ra and s0 through s11 at the same address. Residual traffic includes temporary spills, stack arguments and nested calls. It cannot isolate spill cost. The static column includes frame saves and restores. Fixed registers increased execution cost over the live control by 0.53300 on FC and 0.51594 on Wolf3D. Neither control removes stack traffic. No recovery table or planted fault result is implied.

### Cold linking jump, option A

Each ordinary memory site branches over a linking jump on a hit. For example, a byte load uses `bltu address,bound,hit`, the cold call, then `add tmp,address,mem` and `lbu tmp,0(tmp)`. A store first subtracts the image end for the unsigned range test. Address formation and compiler moves still count. On a miss, the link points to the add. One module routine saves ra and x5 through x31, looks up the link, handles the service or veto and returns past the access or to the function exit. GCC chooses the registers. No trap.

The linker sorts one 40-byte record per site. Twelve bytes hold the key and two destinations, eight encode restart IP, flags, charge, mode and operands, and twenty locate live state. A two-byte index per 64-byte region narrows the search. Binary search alone exhausted the Wolf3D replay watchdog. The indexed version with byte offsets into the register save area passed replay under the unchanged watchdog. The keys assume the scratch link base and the index assumes fewer than 65,536 records.

The figure near 15 bytes per site is the net text saved. It ranged from 10.53 on CHKDSK to 19.60 on Wolf3D, averaging 16.96 across 81,170 sites. The records alone used 3,246,800 bytes. A four-byte module offset and a two-byte guest IP would take 487,020 bytes. A two-byte delta and two-byte IP would take 324,680 bytes plus anchors for random access and any long gaps. A lookup also needs the guest code segment from context. Those smaller layouts answer where to restart. The old routine also had to find live registers, undo the block charge for exact comparison, perform the access, deliver a load result and select a continuation. Sorting alone cannot supply those values. An IP-only map remains a candidate where the rest of the state is already recoverable. No compact map was tested here.

**Reject this layout.** Compared with the single range, every program executes more instructions and takes more packed bytes, even though all five linked instruction counts fall. TopBench exceeds 3 MiB by 1,898,654 bytes. The linker compressed all 124 calls in reach out of 81,170 sites. Those short calls save 248 bytes relative to four-byte calls.

The FC and Wolf3D pair ran first. All four `check.py limit` results repeated exactly in the five-program run. Cells show RV/x86, limit and excess. Wolf3D includes 36,310 executions without matching IR operations. All other programs reported zero.

| Program | Run / limit (excess) | Module / limit (excess) |
|---|---:|---:|
| FC | 20.32813 / 4.76845 (+15.55968) | 14.43048 / 5.25516 (+9.17532) |
| WOLF3D | 6.55968 / 4.25218 (+2.30750) | 13.54016 / 5.26935 (+8.27082) |
| CHKDSK | 23.15849 / 4.96406 (+18.19442) | 16.21668 / 5.05469 (+11.16200) |
| MEM | 21.47607 / 5.12417 (+16.35190) | 14.32476 / 5.30461 (+9.02016) |
| TOPBENCH | 12.93845 / 4.86114 (+8.07730) | 14.18572 / 5.31023 (+8.87548) |

Bytes relative to the single range. Text saved is the net change across the whole module, including the shared routine and compiler effects. Packed growth includes padding and other read-only data. The Gate counts instructions in text only for the module ratio.

| Program | Calls 2 / 4 / 8 bytes | Text saved | Records | Index | Table total | Packed | Growth |
|---|---:|---:|---:|---:|---:|---:|---:|
| FC | 29 / 2,716 / 0 | 36,004 | 109,800 | 6,286 | 116,086 | 378,022 | +80,106 |
| WOLF3D | 29 / 21,542 / 0 | 422,722 | 862,840 | 39,982 | 902,822 | 2,429,902 | +478,354 |
| CHKDSK | 25 / 2,878 / 0 | 30,572 | 116,120 | 6,872 | 122,992 | 408,464 | +92,444 |
| MEM | 18 / 5,931 / 0 | 84,008 | 237,960 | 12,356 | 250,316 | 760,588 | +166,332 |
| TOPBENCH | 23 / 38,342 / 9,637 | 803,370 | 1,920,080 | 83,402 | 2,003,482 | 5,044,382 | +1,200,142 |

The pair took 42.9 seconds. The five-program run from the archived patch took 81.7 seconds, peaked at 1,405,997,056 sampled scratch bytes and retained zero trial bytes. The scratch ELF linker warned of an RWX load segment. This experiment measured flat binaries on the Mac.

**Recovery evidence on FC.** The linked RV32 module and native exact-count build of the same generated function agreed on exit, restart IP, compared register and flag state, service counts and RAM after the probe adjusted prepaid steps. Denied byte read at IP 0x22 returned 53 steps versus 54. Denied word writes at IP 0x10 to 0xc0000 and video 0xa0000 returned 51 versus 54. After refund and clearing the injected fault, retries agreed at IP 0x31d with 47 steps and 0x1b48 with 50 respectively. An allowed video write delivered 0x505. A translated-code write at 0x20010 left RAM unchanged and requested interpretation with 51 versus 55 steps. Corrupting the read restart IP to 0x23 failed the comparison.

Raw steps differ. The probe applied the refund, including one extra step for the veto. The veto test ended at interpreter handoff. No proof of interpreter resumption, independent x86 equivalence, or hardware fault handling. The exact verifier was unchanged.

To reproduce, insert `patch -s -d "$stage/x86bart" -p1 -F0 < x86bart/docs/cold-link.patch` immediately after applying variant3.patch in the recipe below. Export `COLD_PAIR=1` for FC and Wolf3D alone. Unset it for all five. Expect exit 1 for the hard limits after the negative control prints `wrong restart IP rejected`.

## Linked TopBench instructions

These excerpts follow two real paths in `aot_f0` of the single-range build. Addresses identify this link only. GCC chooses register assignments, spills and branches per site. The instruction counts of these examples are not averages.

### Store of BP at x86 IP 0x32

The entry computes the interval once. `s4` holds the image end and `s5` its safe span. Only the relevant entry instructions are shown.

```asm
4a0002a8:  addi  a4,a0,128
4a0002b2:  lui  s5,0xa0
4a0002b6:  addi  s5,s5,-3
4a0002cc:  lw  s4,32(a4)
4a0002ee:  lw  a5,28(a4)
4a0002f0:  add  s4,s4,a5
4a0002f2:  bgeu  s4,s5,4a0002fe <aot_f0+0x94>
4a0002f6:  sub  s5,s5,s4
4a0002fa:  bgeu  s4,a5,4a000300 <aot_f0+0x96>
4a0002fe:  li  s5,0
```

The block charges 13 steps, wraps SP to 16 bits and adds SS. The direct path takes the branch at 032a to 0504. The value reload, host pointer addition and store remain. The next guest instruction starts after the saved SP is recovered. On the other path the call, status test, restart IP 50 and jump to state writeback at 0668 remain at the site.

```asm
4a000312:  addi  a5,s10,-13
4a000316:  sw  a5,4(sp)
4a000318:  addi  a5,s3,-2
4a00031c:  slli  a5,a5,0x10
4a00031e:  srli  a5,a5,0x10
4a000320:  add  a1,s8,a5
4a000324:  sw  a5,12(sp)
4a000326:  sub  a5,a1,s4
4a00032a:  bltu  a5,s5,4a000504 <aot_f0+0x29a>
4a00032e:  lw  a2,20(sp)
4a000330:  mv  a0,s0
4a000332:  auipc  ra,0x175
4a000336:  jalr  -430(ra) # 4a175184 <slow_st16>
4a00033a:  beqz  a0,4a00050c <aot_f0+0x2a2>
4a00033e:  li  a5,50
4a000342:  mv  s9,s1
4a000344:  j  4a000668 <aot_f0+0x3fe>
4a000504:  lw  a5,20(sp)
4a000506:  add  a1,a1,s2
4a000508:  sh  a5,0(a1)
4a00050c:  lw  a5,12(sp)
```

### Stack read at x86 IP 0x17b

The block charges three steps. At 04e6 the branch selects the slow call when the guest address exceeds 0x9fffc. The direct path needs a second jump because of code layout. The slow return carries fault status in a1. Failure restores the guest SP, sets IP 379, and reaches the common fault return. The direct path still spills the result.

```asm
4a0004d4:  addi  a5,s10,-3
4a0004d8:  sw  a5,4(sp)
4a0004da:  lw  a5,20(sp)
4a0004dc:  add  a1,a5,s8
4a0004e0:  lui  a5,0xa0
4a0004e4:  addi  a5,a5,-4
4a0004e6:  bltu  a5,a1,4a0004ee <aot_f0+0x284>
4a0004ea:  j  4a001dd0 <aot_f0+0x1b66>
4a0004ee:  mv  a0,s0
4a0004f0:  auipc  ra,0x175
4a0004f4:  jalr  -940(ra) # 4a175144 <slow_ld16>
4a0004f8:  beqz  a1,4a0004fe <aot_f0+0x294>
4a0004fa:  j  4a001e3e <aot_f0+0x1bd4>
4a0004fe:  sw  a0,32(sp)
4a000500:  j  4a001dd8 <aot_f0+0x1b6e>
4a000c22:  li  a0,4
4a000c24:  j  4a000342 <aot_f0+0xd8>
4a001dd0:  add  a1,a1,s2
4a001dd2:  lhu  a5,0(a1)
4a001dd6:  sw  a5,32(sp)
4a001e3e:  lw  s3,20(sp)
4a001e40:  li  a5,379
4a001e44:  j  4a000c22 <aot_f0+0x9b8>
```

### Once per module

The load helper calls the service and reads fault state. The store helper chooses non-RAM service or RAM, consults the map on overlap, and returns 2 on veto or 4 on fault. The map implementation and emulator services have their own bodies. The per-site restart IP, live register recovery and return branch remain the next duplication to investigate.

```asm
4a175144 <slow_ld16>:
4a175144:  addi  sp,sp,-16
4a175146:  sw  s0,8(sp)
4a175148:  sw  ra,12(sp)
4a17514a:  mv  s0,a0
4a17514c:  auipc  ra,0xffe8b
4a175150:  jalr  -46(ra) # 4a00011e <aot_ld16>
4a175154:  lw  a1,148(s0)
4a175158:  lw  ra,12(sp)
4a17515a:  lw  s0,8(sp)
4a17515c:  slli  a0,a0,0x10
4a17515e:  srli  a0,a0,0x10
4a175160:  addi  sp,sp,16
4a175162:  ret

4a175184 <slow_st16>:
4a175184:  addi  sp,sp,-32
4a175186:  lui  a5,0xa0
4a17518a:  sw  ra,28(sp)
4a17518c:  addi  a5,a5,-4 # 9fffc <aot_code_store-0x49f60104>
4a17518e:  mv  a3,a0
4a175190:  bltu  a5,a1,4a1751da <slow_st16+0x56>
4a175194:  mv  a4,a1
4a175196:  lw  a1,156(a0)
4a17519a:  lw  a5,160(a0)
4a17519e:  mv  a6,a2
4a1751a0:  sub  a1,a4,a1
4a1751a4:  addi  a1,a1,3
4a1751a6:  addi  a5,a5,3
4a1751a8:  bltu  a1,a5,4a1751be <slow_st16+0x3a>
4a1751ac:  lw  a5,136(a3)
4a1751b0:  li  a0,0
4a1751b2:  add  a5,a5,a4
4a1751b4:  sh  a6,0(a5)
4a1751b8:  lw  ra,28(sp)
4a1751ba:  addi  sp,sp,32
4a1751bc:  ret
4a1751be:  sw  a2,12(sp)
4a1751c0:  li  a2,2
4a1751c2:  sw  a4,8(sp)
4a1751c4:  sw  a0,4(sp)
4a1751c6:  jal  4a174a1c <aot_mapped_store_in_range>
4a1751ca:  lw  a3,4(sp)
4a1751cc:  lw  a4,8(sp)
4a1751ce:  lw  a6,12(sp)
4a1751d0:  beqz  a0,4a1751ac <slow_st16+0x28>
4a1751d2:  lw  ra,28(sp)
4a1751d4:  li  a0,2
4a1751d6:  addi  sp,sp,32
4a1751d8:  ret
4a1751da:  sw  a0,4(sp)
4a1751dc:  auipc  ra,0xffe8b
4a1751e0:  jalr  -130(ra) # 4a00015a <aot_st16>
4a1751e4:  lw  a3,4(sp)
4a1751e6:  lw  ra,28(sp)
4a1751e8:  lw  a0,148(a3)
4a1751ec:  addi  sp,sp,32
4a1751ee:  snez  a0,a0
4a1751f2:  slli  a0,a0,0x2
4a1751f4:  ret
```

### Bitmap and service dispatch

The bitmap uses a two-byte window, including a possible unaligned halfword load at 4a174a2c. A clear mask returns directly. A hit reconstructs the address and calls through service slot zero. Reads for write have a distinct service. Emulator execution beyond each indirect jump is outside the module. The Mac replay cannot establish the P4 cost or behavior of unaligned loads.

```asm
4a174a1c <aot_mapped_store_in_range>:
4a174a1c:  lui  a5,0x4a355
4a174a20:  addi  a5,a5,1816 # 4a355718 <aot_code_bits>
4a174a24:  srli  a4,a1,0x3
4a174a28:  add  a4,a4,a5
4a174a2a:  li  a5,1
4a174a2c:  lhu  a4,0(a4)
4a174a30:  sll  a5,a5,a2
4a174a34:  addi  a5,a5,-1
4a174a36:  andi  a3,a1,7
4a174a3a:  sll  a5,a5,a3
4a174a3e:  and  a5,a5,a4
4a174a40:  bnez  a5,4a174a46 <aot_mapped_store_in_range+0x2a>
4a174a42:  li  a0,0
4a174a44:  ret
4a174a46:  addi  sp,sp,-16
4a174a48:  sw  ra,12(sp)
4a174a4a:  lw  a5,156(a0)
4a174a4e:  addi  a1,a1,-3
4a174a50:  add  a1,a1,a5
4a174a52:  auipc  ra,0xffe8b
4a174a56:  jalr  1710(ra) # 4a000100 <aot_code_store>
4a174a5a:  lw  ra,12(sp)
4a174a5c:  snez  a0,a0
4a174a60:  addi  sp,sp,16
4a174a62:  ret

4a000100 <aot_code_store>:
4a000100:  lui  t0,0x4a000
4a000104:  lw  t0,64(t0) # 4a000040 <aot_code_store-0xc0>
4a000108:  jr  t0

4a00015a <aot_st16>:
4a00015a:  lui  t0,0x4a000
4a00015e:  lw  t0,100(t0) # 4a000064 <aot_code_store-0x9c>
4a000162:  jr  t0

4a00011e <aot_ld16>:
4a00011e:  lui  t0,0x4a000
4a000122:  lw  t0,76(t0) # 4a00004c <aot_code_store-0xb4>
4a000126:  jr  t0

4a175164 <slow_ldw16>:
4a175164:  addi  sp,sp,-16
4a175166:  sw  s0,8(sp)
4a175168:  sw  ra,12(sp)
4a17516a:  mv  s0,a0
4a17516c:  auipc  ra,0xffe8b
4a175170:  jalr  -48(ra) # 4a00013c <aot_ldw16>
4a175174:  lw  a1,148(s0)
4a175178:  lw  ra,12(sp)
4a17517a:  lw  s0,8(sp)
4a17517c:  slli  a0,a0,0x10
4a17517e:  srli  a0,a0,0x10
4a175180:  addi  sp,sp,16
4a175182:  ret
```

## Reproduction and limits of the evidence

Use the [private inputs and toolchain](../SUITE.md#baseline-ratio-gates), including historical ROMs, the working Mac build and its matching shared TopBench module. Run from the repository root with `ROM` set and ESP GCC on PATH. The [experiment patch](variant3.patch) applies only to a disposable source copy. It requires no old study tree. The runner keeps the production lock and scratch monitor. Start background jobs through the guard.

```sh
tools/guard.py start bash -c 'set -eu
ROM=$1
root=$PWD
stage=$(mktemp -d)
trap '\''rm -rf "$stage"'\'' EXIT
mkdir "$stage/x86bart"
for part in tests tools runtime modules qgen; do
    cp -R "x86bart/$part" "$stage/x86bart/"
done
ln -s "$root/firmware" "$stage/firmware"
ln -s "$root/software" "$stage/software"
patch -s -d "$stage/x86bart" -p1 -F0 < x86bart/docs/variant3.patch
export TOPBENCH_CARRIER="$root/firmware/build/ratio-gate/modules/TOPBENCH/mod/module.bin"
python3 -B "$stage/x86bart/tests/ratio/experiment.py" firmware/build/ratio firmware/build/ratio/mac --rom "$ROM"' bash "$ROM"
```

The source-copy rerun took 117 seconds and matched all 40 Gate rows and 20 packed sizes from the two exploratory runs. All 40 rows failed the hard limit. Peak sampled runner scratch was 1,340,928,000 bytes on the rerun and 1,356,566,528 bytes across the exploratory runs. Each retained zero trial bytes. The disposable source copy and guard log are outside that measurement.

The patch raises the scratch linker and replay capacities to 8 MiB. The native recorder needs a fitting module for program recognition. It checks matching header and recognition fields before using the shared TopBench payload with the generated native library. Each Gate replays the full candidate RV binary, including oversized TopBench. No Bank split, production slot change, Device test or new counting method. An exit of 1 after the four tables means at least one hard limit failed.

The recorder executes the in-place build. All later builds replay those calls. This tests agreement with that recording. Independent x86 equivalence remains open. The workload differs from the original shared build because vetoes change entry boundaries. Comparing the Gate site lists found 789 Wolf3D, 150 CHKDSK and 231 FC sites missing from the new sample. Native coverage cannot substitute for linked RV execution. No inference about unobserved faults, page remapping, self-modifying programs outside the recorded paths or P4 timing.
