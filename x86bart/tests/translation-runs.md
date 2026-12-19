# Translation evidence, December 18, 2026

These runs start at the executable entry from each development image, with no captured RAM, trace or extra entry hints. The existing generator emits C at guest load segments 2000h and 3900h. A block classified as interpreted contains only an interpreter exit. Other blocks can still exit to the interpreter. Counts measure static discovery.

| Executable | Discovered blocks at 2000h | Interpreter-only blocks | Discovered dispatch entries at 2000h / 3900h |
|---|---:|---:|---:|
| MS-DOS COMMAND.COM | 534 | 0 | 181 / 181 |
| WfW WIN.COM | 1,112 | 3 | 418 / 418 |
| Alley Cat CAT.EXE | 1,783 | 63 | 700 / 700 |
| Wolf3D WOLF3D.EXE | 6,367 | 237 | 2,667 / 2,667 |
| Monkey Island MONKEY.EXE | 6,267 | 138 | 2,433 / 2,434 |

Run from the repository root with the prebuilt Wolf QEMU generator, its PC BIOS directory and a new output directory.

```sh
FRINC="$BUILD/frinc/frinc" python3 -B x86bart/tests/probe-entry.py "$QGEN" "$PC_BIOS" "$OUTPUT"
```

In Monkey Island a presumed return from an indirect call leads to relative 0f5c:4299. The byte at that location belongs to an MZ relocation word at image offset 13859h. Changing the load segment changed the decoded instruction count and produced an extra dispatch entry. A second experiment identified the overlapping block leader from the relocation table and excluded it from discovery. At segments 2000h, 3900h and 2a70h the resulting 6,266 block labels, classifications and instruction counts and 2,432 dispatch entries agreed. One 42-second interpreter run reached the quiz without visiting that leader. Instruction semantics and paths beyond the quiz remain open.

Neither COMMAND.COM nor WIN.COM covers its operating system. The Windows image contains raw DOS system binaries, 136 NE files containing code, 21 top-level LE files, and another 31 LE members in the enhanced-mode kernel. All 593 compressed KWAJ files are under the WFWSRCE installation directory. Record coverage separately for installed components and installation media.

The x86 interpreter passed all 60 Windows reference claims, including enhanced mode, a DOS box and the return to DOS. Monkey Island passed all 63 opening-scene claims. Both sets of captured frames required macOS Vision outside the sandbox for text recognition. A further Monkey Island run at the 33 MHz guest setting followed the opening-quiz route and pressed Esc at 45.5, 55 and 67.5 guest seconds. At 78 seconds Guybrush stood on the dock outside the Scumm Bar. Pressing O at 78.5 seconds changed the selected action from “Walk to” to “Open” by 80 seconds. Repeat this input and check the action text during native replay.

## Legacy controls

Two independent Wolf DOS captures reproduced the 557 functions and the entire archived generated C tree byte for byte. The historical tracer returned 2 on its obsolete mixer check after writing the captures. The rebuilt interpreter passed the same sound access. The prebuilt Wolf generation 1 RV32 ELF matched the x86 vectors in 32 starting states of one block, 258 RV instructions per trial.

TopBench's menu, loop and alternate-load DOS runs exited 0. The loop captures reconstructed both 169,520-byte input spans. The two generated trees disagreed on instruction count at 21e9:6464 and 21e9:647f. Excluding those addresses and using empty placement hints yielded 898 functions and 7,081 entries. Adding the archived 99-row placement list reproduced all 16 historical output files. Regenerating that list and producing installable packages from a clean toolchain remain open.
