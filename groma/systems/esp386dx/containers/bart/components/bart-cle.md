---
type: C4 Component
title: CLE
status: stable
groma:
  id: bart-cle
  parent: bart
  code:
    - scanner: c
      file: x86bart/cle/lzexe.c
    - scanner: c
      file: x86bart/cle/cle-file.c
    - scanner: c
      file: x86bart/cle/exepack.c
    - scanner: c
      file: x86bart/cle/publish.h
    - scanner: c
      file: x86bart/cle/mz.c
    - scanner: c
      file: x86bart/cle/slr.c
    - scanner: c
      file: x86bart/cle/file.c
    - scanner: c
      file: x86bart/cle/file.h
    - scanner: c
      file: x86bart/cle/internal.h
    - scanner: c
      file: x86bart/cle/cle.h
    - scanner: c
      file: x86bart/cle/clets.c
    - scanner: c
      file: x86bart/cle/pklite.c
    - scanner: c
      file: x86bart/cle/ainexe.c
    - scanner: c
      file: x86bart/cle/ucexe.c
description: Makes a Guest program ready for Translation and writes its CLE file.
---

CLE detects the format, unpacks, finds the bytes that depend on the load address, places the program as the Guest would load it and reports what it left out. It is a library and a program of its own (ADR 0010).
