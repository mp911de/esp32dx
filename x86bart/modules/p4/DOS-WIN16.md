# DOS high memory and Win16 protected mode on ESP386DX

The initial test used the supplied German MS-DOS 6.22 kernel and Windows for Workgroups 3.11 USER.EXE. The original guest files stayed on their DOS volumes. The firmware loaded signed RV32 code from two SD files. [Subsequent coverage and verification](OS-COVERAGE.md)

| SD file | Translation input | Static sites | Signed bytes |
|---|---|---:|---:|
| bhma.bin | MSDOS.SYS resident image, immediate register MOV | 808 | 128,988 |
| buser.bin | USER.EXE, NE segment 1, register MOV, XCHG, CBW and CWD | 640 | 110,398 |

Use the existing ESP RISC-V GCC toolchain and a key trusted by the experimental loader. The kernel producer uses `ndisasm`. The two producers take the original file as input.

```sh
python3 x86bart/tools/translate-mov.py MSDOS.SYS bhma.bin --msdos622 \
  --flags "$P4_CFLAGS" --key-dir "$SIGNING_DIR"
python3 x86bart/tools/translate-mov.py USER.EXE buser.bin --ne-segment 1 \
  --generation 57002 --flags "$P4_CFLAGS" --key-dir "$SIGNING_DIR"
```

Install the files in the SD root and issue `bart` on the USB console. Each report gives boot-cumulative committed instructions by mode before refreshing the catalog. Compare two reports for a workload. Guest resets and module eviction preserve the counters. A firmware reboot clears them.

## What executes

The DOS producer derives the resident extent from this kernel's initialization code. Dispatch verifies the current code bytes and high-memory mapping. In the host reference, DOS1.EXE read seven bytes through INT 21h function 3Fh and DOS2.EXE found the file through function 4Eh. Instrumentation counted from each client's INT to its matching return address. In plain DOS, 12 and 108 translated kernel instructions committed in those two intervals. With EMM386, 12 and 120 committed. Sampled host execution matched x86 on 26,985 states in plain DOS and 48,546 with EMM386. The linked RV32 code matched all 808 sites at four guest segment bases.

The producer used for Windows generation 57002 excluded instructions containing NE relocation operands. It emitted native operations with their file-derived operands. The runtime checked the current 16-bit code descriptor, privilege, paging, instruction bytes and three independently located 16-byte sequences from the segment. Those sequences uniquely identified USER.EXE segment 1 among 1,567 installed NE code segments in the host inventory. The original x86 decoder supplied the current instruction boundary. The Calculator host run exercised 164 different sites, all of which matched x86 in RV32 replay.

Coverage is partial. DOS initialization, other kernel opcodes and drivers still use the interpreter. Protected-mode support here covers this Win16 user segment. Relocated selector operands, memory operations, the Windows kernel and 32-bit VxDs remain interpreted.

## P4 results

The ESP32-P4 rev 1.3 ran one firmware image for both workloads. The application partition at `0x90000` received image SHA-256 `0951cbba1ef4bf4f79f1d51d8ab7744399a647f3028ad7d594e3a54ef5a1d7a1`. The flash tool verified the write. Both signed SD modules were read back and matched the local files. [Flash log](../../../firmware/build/bart-modes-Aq4uWV/firmware/flash.log)

| Workload | Guest result | Native instructions committed on the P4 |
|---|---|---:|
| Plain DOS, from boot through MEM and the two clients | MEM reported HMA residency. READ returned `HMA-622` and FIND returned `HMA.DAT`, both seven bytes. | 45,720 HMA |
| EMM386, two-client batch | Both file services passed with the kernel in HMA. | 5,977 HMA |
| Windows 3.11, Calculator ready through entering 17 × 23 | Calculator displayed 391. | 1,699 USER.EXE |

The DOS counts cover the indicated intervals. The per-service host counts above use narrower boundaries. The P4 executed HMA code at linear address `0x106d60`, including in VM86 with paging enabled. Windows executed USER.EXE with CS `0x047f`, base `0x2d0e0`, CPL 3, VM clear and paging enabled. The host loaded the same segment at `0x340c0`. [Device screenshots](../../../firmware/build/proof/bart-dos-high-win16.png) · [Native run](../../../firmware/build/bart-modes-Aq4uWV/native.log) · [Windows CPU state](../../../firmware/build/bart-modes-Aq4uWV/native-win-391.txt) · [EMM386 CPU state](../../../firmware/build/bart-modes-Aq4uWV/vm-after.txt)

Removing both mode modules and refreshing the catalog on the same firmware restored interpreted execution of those sites. Both DOS clients produced the same name, length and contents. Calculator displayed 391 again. The HMA and Win16 counters each advanced by zero across their respective workloads. [Removal log](../../../firmware/build/bart-modes-Aq4uWV/removal.log) · [DOS control screenshot](../../../firmware/build/bart-modes-Aq4uWV/removed-dos.jpg) · [Windows control screenshot](../../../firmware/build/bart-modes-Aq4uWV/removed-391.jpg)

## Win16 frame 3

Notepad exercised two of its five NE code segments while displaying the typed line “native text”. Generate both modules from the original executable.

```sh
python3 x86bart/tools/win16full.py NOTEPAD.EXE --segment 1 --frame-version 3 --generation 60431 --key "$KEY" -o bnote1.bin
python3 x86bart/tools/win16full.py NOTEPAD.EXE --segment 2 --frame-version 2 --generation 60432 --key "$KEY" -o bnote2.bin
```

Install both files in the SD root. Frame 3 adds byte scan and comparison with the guest scheduler's repeat deadline. Its signed header requires feature mask 1 in payload word 7. The existing fetch guard declines instructions that cross a page boundary. Frames 1 and 2 retain their original contract.

The host catalog attributed 8,871 and 2,155 native retirements to the two modules. In a separate signed RV32 run, all 8,763 and 2,155 original x86 attempts matched on architectural state, guest memory and cycle charge. Both runs recorded zero faults and zero fallback on the exercised path. [Signed packages and reproduction](../../../firmware/build/bart-frame3-release/RESULTS.md), [host editor screen](../../../firmware/build/bart-frame3-release/ordinary/answer.png)
