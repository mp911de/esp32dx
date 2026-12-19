# CLE: interface design

CLE Loads Everything. A pre-processor for Guest programs, and one of the four
parts of BART. The library is `cle`, the program is `clets`, and the file it
writes is the CLE file, `win.exe.cle` for `win.exe`. The code is in
`x86bart/cle`, with the prefix `cle_`.

Its steps spell SPUCLR:

1. Scan the file and detect the format.
2. Parse headers and fixups.
3. Unpack: LZEXE, PKLITE, EXEPACK and SLR.
4. Check which bytes depend on the load address.
5. Load the program as the Guest would.
6. Reject parts that cannot be parsed or processed, each with its reason.

Finding where code begins also belongs to the Check step. How to do that
without a recording of a real run is open, see
[issue 0003](../docs/issues/0003-find-code-starts-without-a-recording.md).

## clets

`clets IN -o OUT [--format com|exe]` reads one program and writes its CLE file. `-` is stdin or
stdout.

- A rejected input gives exit 1, `clets: IN: reason` on stderr and no output
  file.
- A device driver gets its strategy and interrupt entries. Any other program
  gets its header entry, and the two driver entries if its image starts with a
  device header.
- A file that fails to read is tried again with `CLE_SHORT_FINAL_PAGE`, then
  `CLE_DOS_PRIMARY`, then both. The reason printed is the first one.
- Without `--format`, a COM file is known by the `.com` name, so a COM file from
  stdin is rejected.
- `--format` overrides the file name and the content. `com` takes 1 to 65,280
  bytes as they are, also when they start with `MZ`. `exe` rejects a file that
  does not start with `MZ`.
- A program embedded in a file is not reached. Cut it out first, at the offset
  and size that `frinc members` prints.

## CLE file

Little-endian. Covers the DOS programs that QGen reads today.

| Offset | Field | Size |
|---|---|---|
| 0 | Origin: segment offset of the first image byte | 4 |
| 4 | Image size | 4 |
| 8 | Number of fixups | 4 |
| 12 | Number of entries | 4 |
| 16 | Image, unpacked, not relocated | image size |
| then | Fixups: image offsets, ascending | 4 each |
| then | Entries: offset, then segment relative to the load segment | 2 + 2 each |
| end | CRC-32 of everything before it | 4 |

- A reader uses nothing from the file before the CRC has matched. Memory after the image reads as zero. Every entry is a `proc` start.
- There is no magic and no version, by owner decision. A later change of the layout has to come with all its readers.
- A start that QGen finds in its own output is not in the file. That loop belongs in QGen.

Derived from a prototype in `firmware/build/bart-suite/cle-proto`, whose `prove.sh` now builds and checks this library and `clets`. 172 of 172 programs gave the same QGen output through the file as without it, at two load addresses. Of the 2,130 recorded emitter jobs, 1,344 are identical. The others hold facts that are not in the program file. This shows that the file loses nothing. It does not show that a Translation runs correctly.

Not carried: the DOS kernel, whose starts are of another kind. The boot files need facts from the boot sector. `TOPBENCH.EXE` has an unsupported PKLITE version. NE, LE and W3 wait until QGen reads them. Wolf3D's recorded job skips three addresses where the code changes itself. The file does not carry them, and the effect on a run is not tested.

Flat and MZ are built. NE, LE and W3 are design only.

## Intent

One C library that reads Guest program files and writes and reads CLE files. It
does format detection, unpacking and fixup parsing. The Python producers call it
through `frinc` and `tools/frinc.py`.

It returns what is in the file, unrelocated. The caller picks the load segment
and decides what to reject. ADR 0010 names CLE as the fourth part of BART.

## Built: `cle.h`

| Call | Gives | Python reader it replaced or matches |
|---|---|---|
| `cle_read(data, size, flags, program, error)` | image, header CS and IP, fixups, packers in the order removed | `load_image` before relocation |
| `cle_place(program, segment, start, error)` | the load rules: entry and image limits, sorted non-overlapping fixups, relocated image | rest of `load_image` |
| `cle_lzexe(data, size, image, stack, error)` | LZEXE 0.91 image, relocations, entry, stack | `frinc unlz` |
| `cle_driver(data, size, roots, error)` | strategy and interrupt offsets | `dosdriver.entry_points` |
| `cle_next_member(data, size, from, member)` | embedded MZ images | `mz_members.members` |
| `cle_file_write(f, origin, image, size, fixup, nfixup, entry, nentry)` | a CLE file | none |
| `cle_file_read(data, size, file)` | the parts of a CLE file, or the reason it is refused | none |

Flags: `CLE_COM` (the name ends in `.com`), `CLE_SHORT_FINAL_PAGE`,
`CLE_DOS_PRIMARY`.

- Fixups stay in file order until `cle_place` sorts them.
- Packers stack. First the header packer, LZEXE or PKLITE. Then, only if no
  fixups remain, EXEPACK or SLR.
- With `CLE_DOS_PRIMARY` the result is the DOS program in front of an NE, LE or
  W3 header. Without it such a file is rejected.
- A file without `MZ` is only accepted as COM. A device driver is read with
  `cle_driver`.
- `tools/frinc.py` adds a SHA-256 per member for the inventory. No producer
  input depends on it, so the library does not compute it.
- MS-DOS kernel and boot file layouts (`dos622.py`, `dosboot.py`) are not
  container formats and stay with their producers.

`frinc load`, `frinc driver`, `frinc members` and `frinc unlz` use the library.

## Planned: NE, LE, W3

Answers to the seven review findings. None of the NE, LE or W3 parts is built or
tested. The repro scripts are in `firmware/build/bart-suite/container/reviewers/`.

| Finding | Design |
|---|---|
| Failing the whole file is too strict | Each segment or object carries its own status and message. A call fails only when the file cannot be parsed at all. Leniency is a flag, as `CLE_SHORT_FINAL_PAGE` is now. |
| The DOS program inside NE, LE and W3 is unreachable | It is always listed as its own program, read as `CLE_DOS_PRIMARY` does today. |
| The entry loses CS:IP | An entry is a segment or object number and an offset. MZ keeps header CS and IP (built). |
| NE fixups cannot say internal, import or additive | A fixup has a source kind, a target kind (internal, import by ordinal, import by name, OS fixup), an additive flag and the OS subtype. |
| LE without MZ counts as flat, COM and driver rules missing | `LE` and `W3` at offset 0 are detected before the flat rule. COM and driver rules are built as above. |
| File facts are lost | Segment sector, names at full length, fixups in file order and member length are kept as parsed. |
| Packers stack | A list in removal order (built). |

## Proof

`x86bart/tests/check-qgen.py` compares every CLE file with what `frinc load`
gives for the same program. It fills the marked IR that `qgen` writes from it
for three load addresses with `lisa`, and compares each with the IR from the
memory image at that address.

`x86bart/tests/check-cle.py` compares a new `frinc` with one built before
the change, on every distinct file it is given, in all four flag combinations,
and on damaged copies of the packed ones. Device driver entries are also
compared with `dosdriver.entry_points`.

`x86bart/tests/cle-damage.c` damages good CLE files and fails if
`cle_file_read` accepts one. Build it with the `cle-damage` target and give it
CLE files.

## Order

1. Flat and MZ with LZEXE, PKLITE, EXEPACK and SLR. Built.
2. Producers read through `frinc`, and `exepack.py`, `slr.py`, `pklite.py`,
   `mz_members.py` and `load_image` are deleted. Built.
3. NE.
4. LE and W3.
