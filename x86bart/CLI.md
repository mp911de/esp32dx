# BART command line

The contract for every BART tool. The last section says what is built.

## From a program to its Bartfile

```sh
clets WOLF3D.EXE
qgen WOLF3D.EXE.cle
frinc WOLF3D.EXE
```

This writes `WOLF3D.EXE.bart`. With a Tier applied first:

```sh
lisa --tier flags WOLF3D.EXE.ir
frinc WOLF3D.EXE.cle WOLF3D.EXE.flags.ir
```

`frinc-dump WOLF3D.EXE.bart` prints what is in the result.

## Tools

| Tool | In | Out |
|---|---|---|
| `clets` | Guest program | CLE file: what the program is |
| `qgen` | CLE file | Translation IR: what its code does |
| `lisa` | Translation IR | Translation IR, with a Tier applied |
| `frinc` | CLE file and Translation IR | Bartfile |
| `frinc-dump` | CLE file or Bartfile | text |

`frinc` does everything after the Translation IR: it writes the code, compiles, links and packs. These steps have no tools of their own. Their files go to the working folder.

The CLE file and the Translation IR are two files on purpose. One CLE file can have several Translation IR files, one for each Tier. The Translation IR names the CLE file it was made from, by its CRC, in the line `cle`. `lisa` keeps that line. No tool compares the two files yet.

## Rules for every tool

| Rule | Detail |
|---|---|
| Output | `-o FILE` names it. Without `-o` the name comes from the input, in the current folder. An existing file is replaced. |
| Options | In any position, before or after the input. One parser for all tools. |
| Success | Prints nothing. Exit status 0. |
| `-v` | Progress on standard error: each step, how long it took, and each file written. Nothing else. |
| Results | Counts, tables and findings go into a file, never to the screen. `frinc-dump` is the one tool whose result is its printed text. |
| Failure | One line on standard error: `tool: file: reason`. Exit status 1. The output is not written. |
| No arguments | The usage line and `Try 'tool --help'.` on standard error. Exit status 1. |
| `--help` | The full help on standard output. Exit status 0. |
| `-` | Standard input as the input, standard output with `-o -`. Not for a folder, and not for the report of `lisa`. |
| Environment | No tool reads its inputs from environment variables. |

## Output names

`clets` adds `.cle` to the whole name. `qgen` and `frinc` replace the last suffix.

| Input | Tool | Output |
|---|---|---|
| `WOLF3D.EXE` | `clets` | `WOLF3D.EXE.cle` |
| `WOLF3D.EXE.cle` | `qgen` | `WOLF3D.EXE.ir` |
| `WOLF3D.EXE.ir` | `lisa --tier flags` | `WOLF3D.EXE.flags.ir` and `WOLF3D.EXE.flags.report.txt` |
| `WOLF3D.EXE.ir` | `lisa --tier none` or `--tier 0` | `WOLF3D.EXE.none.ir` and `WOLF3D.EXE.none.report.txt` |
| `WOLF3D.EXE.ir` | `lisa --passes ...` | none, `-o` is required |
| `WOLF3D.EXE.cle` and any of its IR files | `frinc` | `WOLF3D.EXE.bart` |

## frinc

```text
$ frinc
Usage: frinc [options] FILE
       frinc [options] FILE.cle FILE.ir
Try 'frinc --help'.
```

```text
$ frinc --help
Usage: frinc [options] FILE.cle FILE.ir

Build the Bartfile of a Guest program from its CLE file and its
Translation IR. The two files must belong together.

  -o FILE          write the Bartfile to FILE
  -w DIR           working folder for the files in between,
                   default the current folder. It must exist.
  --backend=NAME   c (default, the cross compiler) or direct
  --clock=NAME     counted (default, the code counts Guest instructions) or
                   timer (it only tests whether it was asked to leave)
  -j N             run N compile jobs
  -n               print the steps and run nothing
  -v               print each step, how long it took, and each file written
  --help           print this help
```

The back end `direct` takes every kind of program: DOS programs, the DOS kernel, 16-bit protected mode and 32-bit programs. The CLE file tells the kind, so no option does. One Bartfile of a 32-bit program runs with and without paging. The loader looks at the paging bit when it enters the code.

`--clock=timer` needs the back end `direct`. It also writes `frinc.charge` to the working folder: the number of Guest instructions at each address of the code, for the Mac model.

## clets

```text
$ clets
Usage: clets [options] FILE
Try 'clets --help'.
```

```text
$ clets --help
Usage: clets [options] FILE

Read a Guest program and write its CLE file.
Unpacks LZEXE, PKLITE, DIET, UPX, aPACK, WWPack, AINEXE, UCEXE,
EXEPACK, SLR and ProPack. Reads the code segments of a Windows NE
program and the 32-bit code objects of LE, W3, PMW1, the compressed
LE of PMODE/W, and CauseWay 3P, compressed or not.

  -o FILE          write the CLE file to FILE
  --format KIND    take FILE as com, exe, driver, kernel, boot, le or rom,
                   whatever its name.
                   A driver is flat code that a program loads at offset 0.
                   A DOS kernel is read only with --format kernel,
                   IO.SYS only with --format boot.
                   A DOS program that also holds LE, W3, PMW1 or 3P is
                   read as a DOS program without --format le.
  --member NAME    take the driver NAME out of a Dynamix resource file.
                   NAME is CHUNK, or FILE:CHUNK in a RESOURCE volume.
  -v               print how long it took and the file written
  --help           print this help
```

A DOS kernel, such as `MSDOS.SYS`, needs `--format kernel`. Its header is a near jump and the origin, with no signature. COM files and some drivers start the same way, so `clets` does not guess.

A Windows 386 driver, such as `VPMTD.386`, and `WIN386.EXE` need `--format le`, and so does a program bound to DOS/4G or DOS/4GW, such as `DOOM.EXE`, or to PMODE/W or CauseWay, compressed or not. All of them start with a DOS program. A file that starts with `LE` needs no option.

## qgen

```text
$ qgen
Usage: qgen [options] FILE.cle
Try 'qgen --help'.
```

```text
$ qgen --help
Usage: qgen [options] FILE.cle

Translate the code of a CLE file into Translation IR.

  -o FILE          write the Translation IR to FILE
  --starts LIST    start at the entries in LIST and not at those of the CLE file
  --resident       translate a driver, a kernel, a ROM or a resident program:
                   take the code between known code too, which runs only
                   through pointers
  -v               print how long it took and the file written
  --help           print this help
```

`qgen` writes no report. What it found is in the Translation IR: a block that stays with the interpreter has the kind `interp`, and `reloc_exits` counts the blocks cut at a relocated value.

`qgen` follows the code from its starts: direct jumps and calls, jumps and calls through a table in the code segment, and handlers that the code writes into the interrupt vectors or sets through DOS. It follows a table only when every path to it compares the index with a constant upper limit. It takes the entries within that limit whose targets lie inside the image. The table ends where one of its own targets, or code already found, begins. It does not read on after a DOS call that ends the program. This holds with `--starts` too.

A start list has one line for each start: `proc` or `entry`, then segment and offset. The segment counts from the load segment.

## lisa

```text
$ lisa
Usage: lisa [options] FILE.ir
Try 'lisa --help'.
```

```text
$ lisa --help
Usage: lisa [options] FILE.ir

Apply a Tier, or a list of Passes, to Translation IR.

  -o FILE          write the Translation IR to FILE, defaults to FILE.<tier>.ir
  --tier NAME      Tier from lisa/tiers.def, none applies no Pass, 0 means none
  --passes LIST    apply the Passes in LIST, in that order, and no Tier.
                   LIST is Pass names with commas between them.
  --report FILE    write the report to FILE
  -v               print each Pass, how long it took, and the files written
  --help           print this help
```

`lisa` writes a report with every run. Without `--report` its name is the name of the output with `.report.txt` in place of `.ir`. With `-o -` it is required. The report is text with one line for each Pass, in the order applied: `pass NAME matches N ops BEFORE AFTER`. These are its Matches, and the operations in the Translation IR before and after it.

| Tier | What its Passes do |
|---|---|
| `none`, `0` | Nothing. The output equals the input. |
| `flags` | Change how flags are computed and drop flag work nobody reads. |
| `conditions` | Change compares, branches and selects. |
| `constants` | Change work on known values. |
| `bit_fields` | Change masks, shifts and extensions. |
| `copies` | Remove moves. |
| `schedule` | Change addresses and the order of memory access. |
| `loops` | Join the blocks of a loop into one block, check once per round that the stack pointer does not wrap, and drop repeated calculations, unread writes and needless branches. Nothing changes in a program with segments. |
| `built` | Write the byte store and the byte load that a program builds at run time as `built` operations at the start of the block for such code. `frinc --backend=direct` makes its fast loop from them. |
| `survey` | Report only. The Translation IR stays as it is. |

`survey` is several Tiers in one, each also a Tier of its own: `survey_size`, `survey_flags`, `survey_branches`, `survey_loops`, `survey_registers`, `survey_arithmetic`, `survey_addressing`, `survey_memory_pairs`, `survey_memory_lines`, `survey_fusion`, `survey_fusion_length`.

A Pass that changes the Translation IR is checked again after it ran. A Pass that reports and still changes the Translation IR stops `lisa` with an error.

## frinc-dump

```text
$ frinc-dump
Usage: frinc-dump [options] FILE
Try 'frinc-dump --help'.
```

```text
$ frinc-dump --help
Usage: frinc-dump [options] FILE

Print what is in a CLE file or a Bartfile.

  --verbose        print the bytes as well
  --help           print this help
```

## Where we depart from GCC

| GCC | BART | Why |
|---|---|---|
| `gcc -c x.c` replaces the suffix | `clets` adds `.cle` to the whole name | `X.COM` and `X.EXE` in one folder stay apart. |
| `gcc` with no arguments prints an error | The usage line | A person who types the name wants to know how to call it. |
| `gcc` creates what it writes | `frinc` needs an existing working folder | A tool does not create folders. |
| `gcc` takes one input for one output | `frinc` takes two | The CLE file holds the facts of the program, the Translation IR its code. |

## State

| Part of this page | State |
|---|---|
| One parser, options in any position, `--help`, exit status 1, `-o` optional, `-v` with times | Built for `clets`, `qgen`, `lisa` and `frinc-dump`, in `cli/cli.c`. `qgen-emit` is not on this page and keeps its old command line. `frinc` uses the parser for a CLE file and a Translation IR, and keeps the old command lines `unlz`, `load`, `driver` and `members`, which the tests call through `tests/frinc.py` |
| `clets` | Built |
| `lisa` | Built, with the Tiers above. It also takes `--base SEGMENT`, which this page does not have. Without `--tier` it needs `-o` |
| `lisa` writes a report | Built |
| One Tier with every Pass that changes | Not built. The Tiers are applied one by one, or their Passes are named with `--passes` |
| `frinc-dump` | Built for a CLE file and a Bartfile |
| `qgen` | Built |
| CRC of the program in the CLE file, CRC of the CLE file in the Translation IR | Built. `clets` and `qgen` write them, and `frinc-dump` prints the first. `frinc` refuses a pair that does not match |
| `frinc` builds the Bartfile | Built. The one-file form `frinc FILE` is not built |
| `--backend=c` | Built for every kind of program, and written as format 21. Functions that do not fit into the Bank stay with the interpreter, and `frinc` prints how many |
| `--backend=direct` | Built for every kind of program, and written as format 21. `frinc-dump` prints the kind as `paragraph`, `selector` or `flat` |
