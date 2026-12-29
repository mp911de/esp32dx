# CLE: interface design

CLE Loads Everything. A pre-processor for Guest programs, and one of the four
parts of BART. The library is `cle`, the program is `clets`, and the file it
writes is the CLE file, `win.exe.cle` for `win.exe`. The code is in
`x86bart/cle`, with the prefix `cle_`.

Its steps spell SPUCLR:

1. Scan the file and detect the format.
2. Parse headers and fixups.
3. Unpack: LZEXE, PKLITE, DIET, UPX, aPACK, WWPack, AINEXE, UCEXE, EXEPACK,
   SLR, ProPack, PMWLITE and CauseWay.
4. Check which bytes depend on the load address.
5. Load the program as the Guest would.
6. Reject parts that cannot be parsed or processed, each with its reason.

Finding where code begins also belongs to the Check step. How to do that
without a recording of a real run is open, see
[issue 0003](../docs/issues/0003-find-code-starts-without-a-recording.md).

## clets

`clets [options] FILE` reads one program and writes its CLE file. The command line is in
[CLI.md](../CLI.md).

- A rejected input gives exit 1, `clets: IN: reason` on stderr and no output
  file.
- A device driver gets the strategy and interrupt entries of every header in its
  chain. Any other program gets its header entry, and the driver entries if its
  image starts with a device header.
- `--member` takes a driver out of a Dynamix resource file or volume and unpacks it.
- A file that fails to read is tried again with `CLE_SHORT_FINAL_PAGE`, then
  `CLE_DOS_PRIMARY`, then both. The reason printed is the first one.
- Without `--format`, a COM file is known by the `.com` name, so a COM file from
  stdin is rejected.
- `--format` overrides the file name and the content. `com` takes 1 to 65,280
  bytes as they are, also when they start with `MZ`. `exe` rejects a file that
  does not start with `MZ`. `driver` takes flat code that a program loads at
  offset 0 and finds its entries in its tables of pointers. `rom` takes an option
  ROM, or a system ROM and keeps its last 64 KiB. `kernel` takes a DOS kernel
  file. `le` takes an LE, W3 or PMW1 file, with or without a DOS program in front,
  or a CauseWay 3P program. It also takes a program bound to DOS/4G or DOS/4GW:
  an MZ extender, a chain of `BW` modules, then an MZ program with the LE header.
- An MZ file that also holds LE, W3, PMW1 or 3P is read as a DOS program without
  `--format le`. A file that starts with `LE` is read as LE without it.
- A DOS kernel file starts with a near jump, `E9` and a 16-bit distance, then a
  word with the origin. The whole file is the image. The entry is the origin
  plus the target of the jump. The target has to lie after the origin word and
  inside the file, the origin has to be on a paragraph, and origin plus size has
  to fit in 64 KiB. IO.SYS of MS-DOS 6.22 reads the same word and subtracts it
  from the load segment in paragraphs.
- A DOS kernel is not detected without `--format kernel`. The header has no
  signature. Eight `.DRV` files of `temim` and several COM files pass the same
  checks and would get a wrong origin.
- `boot` takes IO.SYS of MS-DOS 6.22: a loader, then an image that starts with a
  near jump and a far jump. The segment of the far jump is the one the image is
  linked for. Its other segments come from far pointers it jumps through and from
  constants it loads into a segment register. Its entries come from far calls and
  jumps, the interrupt vectors it writes, the chain of driver headers with their
  tables of commands, and interrupt handlers with the `KB` header. It is not
  detected without `--format boot`.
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
| then | CRC-32 of the whole program file, as `clets` read it, before unpacking | 4 |
| end | CRC-32 of everything before it | 4 |

A Windows NE program has several code segments, and Windows gives each its own selector. Its CLE file differs in four places:

| Field | In a file with segments |
|---|---|
| Offset 0 | `0x80000000` plus the number of segments of the NE program, in place of the origin |
| After offset 16 | The size of each segment, 4 bytes each. 0 for a segment that is not code or cannot be read. The image follows and holds the segments one after another |
| Fixups | Each is one byte that the Windows loader changes. In a DOS program each is a word |
| Entries | Offset, then the number of the segment, counted from 1 as in the NE file |

A flat 32-bit program, which is an LE, W3, PMW1 or CauseWay 3P file, has one segment for each 32-bit code object. In a W3 file the objects of all members are numbered in one row. Its CLE file differs from one with 16-bit segments in these places:

| Field | In a flat 32-bit program |
|---|---|
| Offset 0 | `0xC0000000` plus the number of segments |
| Segment size | At most `0xA0000` bytes |
| Image | An absolute fixup holds its addend: the offset inside the target object |
| Fixups | Two 32-bit words each: the image offset, then the width in bytes in bits 16 to 31, 1 in bits 8 to 15 for a relative fixup, and the target object in bits 0 to 7. The targets of a segment count from 0 in the order they first appear |
| Entries | Two 32-bit words, the number of the segment, counted from 1, then the offset |

- A reader uses nothing from the file before the CRC has matched. Memory after the image reads as zero. Every entry is a `proc` start.
- The last field is also the name of the CLE file. The Translation IR carries it. A CRC-32 over the whole file, its own CRC included, is the same number for every CLE file.
- `tools/dosblocks.py` has no program file at hand and writes 0 as the program CRC.
- There is no magic and no version, by owner decision. A later change of the layout has to come with all its readers. A file without the program CRC, as an older `clets` wrote it, is known by its sizes and its CRC. The reader refuses it and says that it has to be made again.
- A start that QGen finds in its own output is not in the file. That loop belongs in QGen.

Derived from a prototype in `firmware/build/bart-suite/cle-proto`, whose `prove.sh` now builds and checks this library and `clets`. 172 of 172 programs gave the same QGen output through the file as without it, at two load addresses. Of the 2,130 recorded emitter jobs, 1,344 are identical. The others hold facts that are not in the program file. This shows that the file loses nothing. It does not show that a Translation runs correctly.

The CLE file of a DOS kernel has one entry, its startup code. The INT 21h functions are reached through a table in the image, and the file does not list them. QGen does not follow that table: the kernel calls INT 2Ah between the comparison of the index and the jump, and QGen takes the index as unknown after an interrupt. `qgen --starts` takes the functions.

Not carried: boot sectors. Wolf3D's recorded job skips three addresses where the code changes itself. The file does not carry them, and the effect on a run is not tested.

Flat, MZ, drivers, ROMs, the DOS kernel, the DOS boot file, NE, LE, W3, PMW1 and CauseWay 3P are built.

PMW1 is the LE that PMWLITE compresses for the DOS extender PMODE/W. Its
objects and its blocks of fixups are packed one by one. `cle/pmw1.c` unpacks
them. The layout is in `docs/pmw1fmt.txt` of the PMODE/W 1.33 source. The CLE
file is the same as that of the LE before PMWLITE, except for the CRCs.
Only fixups with a 32-bit offset are read.

## Intent

One C library that reads Guest program files and writes and reads CLE files. It
does format detection, unpacking and fixup parsing. The Gate `corpus` calls it
through `frinc` and `tests/frinc.py`.

It returns what is in the file, unrelocated. The caller picks the load segment
and decides what to reject. ADR 0010 names CLE as the fourth part of BART.

## Built: `cle.h`

| Call | Gives | Python reader it replaced or matches |
|---|---|---|
| `cle_read(data, size, flags, program, error)` | image, header CS and IP, fixups, packers in the order removed | `load_image` before relocation |
| `cle_place(program, segment, start, error)` | the load rules: entry and image limits, sorted non-overlapping fixups, relocated image | rest of `load_image` |
| `cle_lzexe(data, size, image, stack, error)` | LZEXE 0.91 image, relocations, entry, stack | `frinc unlz` |
| `cle_driver(data, size, mz, entry, most, error)` | strategy and interrupt offsets of each header in the chain, and their number | none |
| `cle_flat(data, size, entry, most)` | the number and the entries of a flat driver | none |
| `cle_rom(data, size, from, entry, most, error)` | the start of the last 64 KiB and the entries of a ROM | none |
| `cle_dynamix(data, size, member, out, bytes, error)` | a member of a Dynamix resource file, unpacked | none |
| `cle_kernel(data, size, origin, entry, error)` | origin and entry of a DOS kernel file | none |
| `cle_boot(data, size, from, entry, most, error)` | where the image of a DOS boot file starts, and its entries | none |
| `cle_next_member(data, size, from, member)` | embedded MZ images | `mz_members.members` |
| `cle_crc32(crc, data, size)` | the CRC-32 of both CRC fields, 0 to start | none |
| `cle_read_ne(data, size, ne, error)` | the code segments of an NE program, the bytes its loader changes, and its entries: the entry table, the start address and the far addresses inside the program that its relocations name | none. It replaced `win16.code_segment` with the same bytes and fixups for all 1,567 code segments of the Windows for Workgroups 3.11 disk. It adds the three bytes `1E 58 90` or `8C D8 90` at an exported entry, which the loader changes |
| `cle_le(data, size, segments, error)` | the 32-bit code objects of an LE, W3, PMW1 or CauseWay 3P file, its fixups with their target objects, and its entries: the start address and the places in 32-bit code objects that its 32-bit fixups name | none |
| `cle_file_write(f, origin, image, size, fixup, nfixup, entry, nentry, program_crc, layout, segment, nsegment)` | a CLE file | none |
| `cle_file_read(data, size, file)` | the parts of a CLE file, or the reason it is refused | none |

Flags: `CLE_COM` (the name ends in `.com`), `CLE_SHORT_FINAL_PAGE`,
`CLE_DOS_PRIMARY`.

- Fixups stay in file order until `cle_place` sorts them.
- PKLITE 1.00 to 2.01 is recognised by its stub code, because the version
  field in the file does not name the encoding. Scrambled stubs are decoded
  first. Rejected: load-high files, files with uncompressed regions and files
  whose stored original header disagrees with the image. A COM file packed by
  PKLITE has no MZ header and is read as a flat program. The format reference
  was `pklite.c` of the Deark project. No code was copied from it.
- Packers stack. First the header packer, LZEXE, PKLITE, DIET, UPX, aPACK,
  WWPack, AINEXE or UCEXE. Then, only if no fixups remain, EXEPACK, SLR or
  ProPack.
- An unpacked image that is itself packed is unpacked again, up to 4 packers.
  Its own DOS header is gone, so LZEXE, PKLITE, WWPack, AINEXE and UCEXE are known
  by their image there. PKLITE inside another packer is rejected, because its
  reader needs that header.
- DIET 1.00 to 1.45f is read, for EXE and COM programs. DIET keeps the original
  DOS header behind the image, and the entry and the fixups come from there. A
  COM program that DIET wrote as an MZ file is read as the original COM file. A
  device driver packed with DIET stays packed.
- UPX is read in its `dos/exe` format with NRV2B, NRV2D, NRV2E or
  LZMA. The checksums of the packed and the unpacked data have to match.
  `cle/lzma.c` was written from the LZMA specification by Igor Pavlov,
  `lzma-specification.7z` on 7-zip.org. Its reference decoder is in the public
  domain.
- aPACK leaves no signature. `cle_unpack_apack` knows a COM or MZ file by the code of
  its depacker and reads every encoding parameter from that code. It knows the
  depackers of aPACK 1.00. A file with an unknown start or decoder is read as not
  packed. A known decoder followed by unknown code is rejected.
- A COM file is unpacked only when it is known by its `.com` name. `--format com`
  takes the bytes as they are.
- WWPack files of the commands `P` and `PR` are read, from 3.00 to 3.05 beta 5.
  Any other file with the `WWP ` mark is rejected.
- With `CLE_DOS_PRIMARY` the result is the DOS program in front of an NE, LE or
  W3 header. Without it such a file is rejected.
- A file without `MZ` is only accepted as COM. A device driver is read with
  `cle_driver`, a DOS kernel with `cle_kernel`.
- `tests/frinc.py` adds a SHA-256 per member for the inventory. No producer
  input depends on it, so the library does not compute it.

`frinc load`, `frinc driver`, `frinc members` and `frinc unlz` use the library.

## CauseWay

A program bound to CauseWay is the CauseWay stub and behind it an LE module or
a 3P module. `LE23P` turns the LE module into a 3P module. `CWC` compresses only
the 3P module. CauseWay does not run an LE program after `CWC`.

- The 3P module starts where the MZ header ends the stub. `causeway.c` reads its
  segments, fixups and image, compressed or not. All three are compressed as
  blocks of their own.
- Each flat 32-bit code segment is one segment of the CLE file. Its size is
  rounded up to a page by `LE23P`. A 32-bit value that points into the own segment
  names that segment and holds the offset in it. Any other value names one more
  target and stays as it is in the image.
- A program with an import from a DLL is rejected, and one without a flat 32-bit
  code segment.
- The format reference was the CauseWay source in Open Watcom v2, `bld/causeway`
  at commit `4ce778374d7b`.

## Planned: NE, LE, W3

Answers to the seven review findings. `cle_read_ne` and `cle_le` read the code
without them. A part is built only where its row says so. The repro scripts are in `firmware/build/bart-suite/container/reviewers/`.

| Finding | Design |
|---|---|
| Failing the whole file is too strict | Each segment or object carries its own status and message. A call fails only when the file cannot be parsed at all. Leniency is a flag, as `CLE_SHORT_FINAL_PAGE` is now. |
| The DOS program inside NE, LE and W3 is unreachable | It is always listed as its own program, read as `CLE_DOS_PRIMARY` does today. |
| The entry loses CS:IP | An entry is a segment or object number and an offset. MZ keeps header CS and IP (built). |
| NE fixups cannot say internal, import or additive | A fixup has a source kind, a target kind (internal, import by ordinal, import by name, OS fixup), an additive flag and the OS subtype. |
| LE without MZ counts as flat, COM and driver rules missing | `LE` at offset 0 is detected before the flat rule (built). `W3` at offset 0 is read only with `--format le`. COM and driver rules are built as above. |
| File facts are lost | Segment sector, names at full length, fixups in file order and member length are kept as parsed. |
| Packers stack | A list in removal order (built). |

## Proof

`x86bart/tests/check-qgen.py` compares every CLE file with what `frinc load`
gives for the same program.

`x86bart/tests/check-cle.py` compares a new `frinc` with one built before
the change, on every distinct file it is given, in all four flag combinations.
No second reader checks `cle_driver`: a mistake that both builds make
is not found.

`x86bart/tests/check-clets.c` runs `clets` on small files that it writes
itself. `ctest` in the build folder of `cle` runs its 24 cases.

| Cases | Program | Checks |
|---|---|---|
| `check-clets-diet.unpacks` | A small MZ program packed with DIET | The image, the fixups and the entry. |
| `check-clets-upx.*` | The same program packed with UPX, and with LZEXE inside UPX. PKLITE inside UPX | The same. For PKLITE the reason, the exit status and that no CLE file is left. |
| `check-clets-apack.unpacks` | The same program packed with aPACK | The same. |
| `check-clets-wwpack.unpacks` | The same program packed with WWPack | The same. |
| `check-clets-ainexe.unpacks` | The same program packed with AINEXE | The same. |
| `check-clets-ucexe.unpacks` | The same program packed with UCEXE | The same. |
| `check-clets-kernel.*` | One DOS kernel | The CLE file. |
| `check-clets-boot.*` | A small boot file, and its loader alone | The CLE file with every entry, and the reason for refusing the loader. |
| `check-clets-ne.*` | One good Windows NE program, one with a data segment only | The CLE file of the good one. For the other the reason, the exit status and that no CLE file is left. |
| `check-clets-le.*` | One good LE driver, the same behind a bound DOS extender, one whose only fixup is a 16-bit offset, one with a start address, one with an object without file pages, one with a data object only | The same. |
| `check-clets-pmw1.*` | One good PMW1 program, one with a wrong unpacked size | The same. |
| `check-clets-causeway.*` | One 3P program, the same one compressed | The same. |
| `check-clets-crc.*` | A small MZ program | The program CRC in the CLE file. |

`x86bart/tests/qgen-ne.c` writes a small NE program, runs `clets` and `qgen` on it
and compares the blocks in the Translation IR with `x86bart/tests/qgen-ne.ir`.
`x86bart/tests/qgen-le.c` does the same for an LE driver and
`x86bart/tests/qgen-le.ir`. `x86bart/tests/qgen-flat.c` does it for three LE
programs with a data object and `x86bart/tests/qgen-flat.ir`: one stores through a
table in its data, one names a function that data also points into, one keeps a
word behind its code. `x86bart/tests/qgen-dos.c` does it for two DOS
programs and `x86bart/tests/qgen-dos.ir`: one keeps a segment word behind a call,
one calls a function through a table in its data segment. The build of `cle` makes
all four, but `ctest` does not run them, because `qgen/build.sh` builds `qgen`.
`x86bart/tests/verify.py` runs them as the Gate `segments`.

## Order

1. Flat and MZ with LZEXE, PKLITE, DIET, UPX, aPACK, WWPack, AINEXE, UCEXE,
   EXEPACK, SLR and ProPack. Built.
2. Producers read through `frinc`, and `exepack.py`, `slr.py`, `pklite.py`,
   `mz_members.py` and `load_image` are deleted. Built.
3. NE. Built.
4. LE and W3. Built.
