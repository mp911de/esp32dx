# BART plan

The order of work from here. What is decided and what is built is in [SUITE.md](SUITE.md). The commands are in [CLI.md](CLI.md).

A step is done when its check passes. A check on the Device needs the owner's clearance.

1. **Build `clets`, `qgen`, `lisa` and `frinc-dump` to CLI.md.** One parser, output names from the input, `--help`, exit status 1 for wrong use. `qgen` no longer reads `AOT_MEM`, `AOT_LIST` and `AOT_OUT`.
   Check: each tool prints the usage and help text of CLI.md word for word, and writes the output names of its table. The State table of CLI.md says Built for these rows.
2. **Tie the files together.** The CLE file holds the CRC of the program. The Translation IR holds the CRC of its CLE file.
   Check: `frinc-dump` prints the program CRC of a CLE file, and it equals the CRC of the program file. The line `cle` of a Translation IR equals the CRC of its CLE file, also after `lisa`.
3. **Build `frinc` with `--backend=c`, in C.** It writes the code, compiles, links and packs. The steps of `qgen-emit`, `tests/ratio/modules.py`, `tools/dosblocks.py`, `modules/pack.py` and `tools/dosbanks.py` move into it. The file reading in today's `frinc` program goes, because `clets` does it.
   Check: `clets`, `qgen` and `frinc` turn one plain DOS COM program and one MZ program into a Bartfile, and no Python runs. `frinc-dump` prints the Bartfile. The Bartfile holds no bytes of the program. A Translation IR beside another CLE file, or without the line `cle`, is refused with one line and exit status 1.
4. **Load a Bartfile on the Device.** The firmware reads it from `bart/cache` and the Guest path. It checks the CRC of the file, the CRC of the program and the firmware version.
   Check on the Device: both programs of step 3 show the same screen text with and without their Bartfile, and the count of native instructions is above 0 with it. With a changed program file, or with EMM386 loaded, the count is 0.
5. **Agree how the limits are measured.** The method gives two figures for one program: RISC-V instructions per x86 instruction run, and in the module.
   Check: the owner accepts the method. It is written in SUITE.md, and it gives both figures for the programs of step 3.
6. **Decide the baseline back end.** Measure `--backend=c` with step 5. Build `--backend=direct` if the owner chooses it.
   Check: the chosen back end passes step 4, and its figures are measured with step 5.
7. **Find code without taking data for code, and without a recorded run** ([issue 0003](docs/issues/0003-find-code-starts-without-a-recording.md)).
   Check: for MEM and TopBench no translated instruction lies in a known data range. Wolf3D and TopBench build with no start list from a recording, and pass step 4.
8. **Lower the cost of entering and leaving for small programs.**
   Check: the run figure of CHKDSK, FC and MEM by step 5, before and after.
9. **Bring the baseline within its limit.**
   Check: at most 8, run and in the module, for every program measured. The Translation stays in proportion to the program.
10. **Bring a Translation with Tiers within its limit.** The Passes exist. Name the Tier that holds every Pass that changes, and measure with step 5.
    Check: each Pass meets the acceptance rules of [ADR 0011](../docs/adr/0011-lisa-optimizes-in-tiers.md). At most 4, run and in the module.
11. **Widen QGen, one kind of Guest program at a time**: drivers, the DOS kernel and boot code, then 16-bit protected mode, then 32-bit protected mode ([ADR 0012](../docs/adr/0012-one-translator-for-all-guest-code.md)). CLE gets NE, LE and W3 with it.
    Check for each kind: step 4 passes for a program of that kind. The Python translator for that kind is deleted.
