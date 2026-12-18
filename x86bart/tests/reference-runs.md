# DOS interpreter reference runs

All nine [development executables](corpus.md) passed on December 18, 2026. Eight passed on the original checker. Both Wolf3D scenarios passed after the host mixer diagnostic was corrected. All runs used disposable media copies. Each replay prints its output directory under `firmware/build/bart-corpus` and saves the command there. Run the scripts from the repository root.

| Replay with `python3 -B x86bart/tests/` | Guest observation |
|---|---|
| `replay-dos.py` | MARK returned 0 twice. MORE returned 0 twice and prefixed each input with CRLF. FIND emitted the BETA line and returned 0, then emitted nothing and returned 1. SORT returned 0 twice and sorted both inputs. XCOPY returned 0 and copied all 65,537 bytes. |
| `replay-mark.py` | QEMU observed exactly two writes to port 8910h, bytes 02 and 11. DOS subsequently emitted RETURNED to COM1. Set `QEMU` to the QEMU 8.0.5 tree containing the prebuilt i386 emulator. This independent port observation used QEMU's PC BIOS, 486 and 16 MiB. |
| `replay-scenes.py cat` | All 41 existing Alley Cat claims passed, including jump, dog and audio. The live replay switches direction with zero delay between release and press. Uses the existing macOS Vision helper for title text. |
| `replay-scenes.py pf` | The [17 result words and eight fault records](pf/reference.txt) repeated exactly. Sampled guest RAM at the INT 61h handler halt, CS:IP 0008:0000053D. Each row contains vector, error, CR2, saved CS, saved IP, EAX, ECX and EDI in guest order. |
| `replay-scenes.py top` | Five independent boots, seven current score samples per boot, all 223. The realtime screen showed five timings and a total. Esc returned to the menu each time. |
| `replay-scenes.py wolf-plain` and `replay-scenes.py wolf-emm` | Right moved the turquoise door left. Its edges at release and two guest seconds later matched, x=214..333 plain and 220..337 with EMM386. Each of the five named captures reported VM=0 plain and VM=1 with EMM386. Both replays exited 0. |

The tiny386 host executable had SHA-256 `38356ed24449386125e5222e510c2410897f857f9a6650746b1351f8978436a8`. It ran at 58 million emulated clocks per guest second with FPU off and the pinned ROMs. The five TopBench host wall times were 1.573, 1.572, 1.600, 1.624 and 1.632 seconds. Each includes emulator startup and capture over a 70 guest-second script. Retired guest instructions and translated performance remain unmeasured here.

Both original Wolf3D replays exited 2 after writing 00h to port 225h with mixer register 0Eh selected, at 2950:0607 plain and 24F4:0607 with EMM386. The [SB16 mixer](../../firmware/patches/tiny386/0002-cpu-timing-and-device-emulation.patch#L401) deliberately ignores this legacy Pro register. With the corrected [host checker](../../firmware/native/audio-ports.c#L108), both traces retained the write and both processes exited 0. The rebuilt host executable had SHA-256 `04972c18065cb98a737e40285043416ad12283a4abe35f6294636a714ebba7d1`.
