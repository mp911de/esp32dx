# DOS compatibility corpus, revision 1

These are input identities and proposed checks. P's live run records the actual x86 results. Use the same input bytes, startup files, keyboard layout, BIOS and VGA ROM for the reference and candidate. Start each case from a disposable disk copy. Use 16 MiB guest RAM, VGA, a 386 without a 387 and the German keyboard layout. Record the machine build and clock configuration with the reference run.

## Development executables

Paths after an image name are FAT paths. A leading slash denotes its root. SHA-256 identifies the original executable bytes.

Run `python3 -B x86bart/tests/check-corpus.py` from the repository root to verify the development pins. The Alley Cat control exercises the existing jump-frame colour check.

| Executable | Source | SHA-256 |
|---|---|---|
| MARK.COM | `MARK.COM`, local build of [mark.asm](../../firmware/native/mark.asm), copied into the private corpus | `820d3c4d0dcad6ac95e53d00de0338e903518ba8b74c14a673ae56015146a810` |
| MORE.COM | `plain.img:/DOS/MORE.COM` | `4a4878cce1f3653cd16e4779c9354faec2a6f095b9d85142e97c9b4bfa02fea0` |
| FIND.EXE | `plain.img:/DOS/FIND.EXE` | `784421ab379722c34a3c91d1314c31f35e8bc83ff2ac59760166b9d13d93c5cd` |
| SORT.EXE | `plain.img:/DOS/SORT.EXE` | `86d7729f8cbd07782d8d2ca4bfae545ddb2a3e950f9760c340cfab9fd13a8695` |
| XCOPY.EXE | `plain.img:/DOS/XCOPY.EXE` | `5a4821fdb1b68f988a15ce0f9ca9299f90efaa9e0cbfe2ac32a755f7e72051cd` |
| CAT.EXE | `software/alleycat/cat.exe`, owner's copy, MZ with nine relocation records | `4979c8867826e08881d1d4bec95c95d6bc1ac70fd21050ccdb4f733a50d7bfdd` |
| TOPBENCH.EXE | `perf.img:/TOPBENCH.EXE`, also matches the pinned 0.40c distribution | `c739a73c6955d9798cfeae2d7b0c46011fdc9f943071ecf2bb730ebf4eab52eb` |
| WOLF3D.EXE | `wolf-fd.img:/WOLF3D.EXE`, LZEXE 0.91, WL1 data | `3c9df119dc85ee49294275374652f22c691c4e6ea017dbba6b6d6d960a84891f` |
| PFTEST.COM | `plain.img:/PFTEST.COM`, archived NASM fixture with matching [source](pf/pftest.asm) | `609ed582307cd00ef9a2a220cd2bba078e5cabf4984ce3cb25d5fab59f744968` |

MARK and PFTEST use 16-bit NASM COM layout. PFTEST also enters protected mode and virtual 8086 mode. Both sources use the repository license. The [dependency manifest](../../firmware/cmake/dependencies.json) lists TopBench as MIT. Keep the owner-supplied DOS, games, data files, and boot media local. This corpus grants no redistribution rights. Compiler and memory model for the exact third-party binaries are unconfirmed.

## Runs and observable results

Boot plain.img unless a row specifies a different disk. Stage loose executables on a scratch drive. For the text filters use two separate inputs, ASCII `BETA\r\nALPHA\r\n` and `ALPHA\r\n`, where each escape pair denotes one CRLF. Capture DOS exit status immediately after each command that returns, together with the output bytes. The table gives the expected behaviour. The reference run establishes exact output, including any DOS formatting.

| Case | Guest command or input | Required observation |
|---|---|---|
| MARK.COM | `MARK 2`, then `MARK 17` with the guest mark port enabled | One byte written to port 8910h per invocation, first 2 then 17. Both calls return to DOS. |
| MORE.COM | `MORE < IN.TXT > OUT.TXT` | Both runs return 0 and emit one CRLF followed by the exact input bytes. |
| FIND.EXE | `FIND "BETA" < IN.TXT > OUT.TXT` | First input emits the BETA line and succeeds. Second emits no match and returns errorlevel 1. |
| SORT.EXE | `SORT < IN.TXT > OUT.TXT` | Under DOS, expect ALPHA before BETA for the first input and one ALPHA line for the second. For strict file inspection, expect rejection. The pinned 7,018-byte file declares 7,031 bytes in its MZ header. |
| XCOPY.EXE | Create SRC and DST directories. SRC contains DATA.BIN with 65,537 bytes, byte at offset i equals i modulo 251. Run `XCOPY SRC\DATA.BIN DST\` | DST contains one DATA.BIN with every input byte in order, including the final byte. |
| CAT.EXE | `CAT`, then use the existing [Alley Cat key sequence](../../firmware/tools/check-alleycat.sh) | Title, instructions, then first-level movement and jump satisfy the [scene checks](../../firmware/native/alleycat.claims). |
| TOPBENCH.EXE | Boot perf.img with its DATABASE.INI. At the explanation screen press Down, Enter on the realtime benchmark, then Enter to start. | Read the current score and five component timings on each of seven samples. ESC returns to the menu. The separate `-L` run prints iteration scores. |
| WOLF3D.EXE | Mount wolf-fd.img as a data floppy. Run `A:\WOLF3D TEDLEVEL 0 NORMAL NOWAIT` with A: as current drive. Repeat under emm.img. | Level one appears, holding Right turns the view, releasing it stops the turn. Use the [recorded turning procedure](../modules/p4/RESULTS.md#what-slowed-wolf3d). Record guest flips separately. |
| PFTEST.COM | `PFTEST` on plain.img | At the final INT 61h compare all 17 result words and the ordered fault records in guest memory. Preserve the final result after the immediate operand changes. |

The [host reference results and replay commands](reference-runs.md) cover all nine development executables.

## Local input media

The private directory `software/.bart-corpus-v1/` holds read-only copies of these inputs plus MARK.COM. Whole-image pins include DOS startup files, DATABASE.INI, and Wolf3D assets and settings. The historical scratch root below is the one identified in [the SD investigation](../SD-MODULES.md).

| Local file | Original input | SHA-256 |
|---|---|---|
| plain.img | Historical wolfaot/pf/pf.img, German MS-DOS with HIMEM and PFTEST | `7d325da2fc6043b045072ad199fa6dfd8ea7f17f523a558c283088ceedc6f981` |
| emm.img | firmware/build/native/baseline/baseline.img, EMM386 NOEMS | `c5b4808884fdaecc058532f77b0b6c36c19839ff685dac4ffbf422796913a73f` |
| perf.img | Historical aot/run/perf.img, FreeDOS benchmark floppy | `7e67b02d3d218c0610ebf5c6f969544a3189f3fe60330b3f9306f0abe6470f91` |
| wolf-fd.img | Historical night/wolf-fd.img | `6e2fb9093a373b5ce4d73e73395b1d267cd124a9bbca2dbd58d1f043cbcaa416` |
| bios.bin | Historical interp/bios.bin | `f37ce7cf88a735574e881024f089c6fb9f6453705af4009959f33167c89f0616` |
| vgabios.bin | Historical interp/vgabios.bin | `c8a4585d93451e15675494d470efd51b26b0bb66937ab0c3ac9f390c853bd1c2` |

## Translation media

These are local directory names under `software/`. The minimum inventories include rejected inputs and embedded executables after deduplication by suffix and bytes. Visit visible directories in lexical order, then the private archive. Finder metadata is still tested when present but contributes nothing to the minimum. The [accepted program list](accepted.txt) names individual files and member offsets required through translation. A shared loader rejection must not make an accepted program disappear.

| Directory | Minimum inputs | Contents |
|---|---:|---|
| TCP-IP-32 | 32 | Windows networking archive |
| alleycat | 1 | CAT.EXE |
| maniac | 55 | Maniac Mansion |
| monkey | 13 | Monkey Island |
| msdos-6.22-de | 202 | German DOS and supplemental disk |
| mswfw-3.11-de | 622 | German Windows distribution |
| norton-commander-5.51 | 144 | Three installer disks |
| sokoban | 58 | Sokoban |
| wolf3d | 17 | Wolfenstein distribution |
| xwing | 24 | X-Wing archives |
| .bart-corpus-v1 | 438 | Local input media and MARK.COM |

## Coverage limits

The copy case exercises a file larger than one segment. Its internal copy strategy requires observation. Revision 1 has no independently identified Pascal far-procedure fixture, C far-data fixture, indirect-branch COM with known targets, or replaceable overlay pair. Keep these cases open when reporting compatibility. A change to development membership gets a new revision.

## Blind release pair

The independent custodian sealed one DOS COM and one unpacked MZ with a relocated startup far call into a second code segment. Both cases have private input bytes, source locators, commands and expected results. The custodian checked re-extraction against both selections. The salted manifest commitment is `e26c8df8328cbc2b7bff898d84b623be7191a0ad740ca90114555bb5fb081280`.

The durable copy lives in the owner's ignored software directory. Reserve access for the custodian until F freezes the translator and firmware. At G, verify the commitment before revealing the cases and record the first result for each.
