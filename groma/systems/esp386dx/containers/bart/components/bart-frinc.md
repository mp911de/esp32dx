---
type: C4 Component
title: FRINC
status: stable
groma:
  id: bart-frinc
  parent: bart
  code:
    - scanner: c
      file: x86bart/frinc/load.h
    - scanner: c
      file: x86bart/frinc/unlz.c
    - scanner: c
      file: x86bart/frinc/unlz.h
      symbol: unlz
    - scanner: c
      file: x86bart/frinc/load.c
    - scanner: c
      file: x86bart/frinc/kernel.c
    - scanner: c
      file: x86bart/frinc/build.h
    - scanner: c
      file: x86bart/frinc/main.c
      symbol: main
description: Takes a Guest program and delivers its Bartfile, using CLE, QGen and LISA on the way.
---

ADR 0010 makes FRINC the driver that runs the other parts, cuts the native code into Banks and writes the Bartfile. x86bart/frinc/main.c offers unlz, load, driver and members today. It reads programs through the CLE library, and `x86bart/tools/frinc.py` calls it. The driver role is not built.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/frinc/load.c](../../../../../../x86bart/frinc/load.c) | [x86bart/cle/cle.h](../../../../../../x86bart/cle/cle.h) | Reads Guest programs | CLE library |
| [x86bart/frinc/main.c](../../../../../../x86bart/frinc/main.c) | [x86bart/modules/catalog.h](../../../../../../x86bart/modules/catalog.h) | Delivers the Bartfile that the catalog binds | Bartfile |

## Draft relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/frinc/main.c](../../../../../../x86bart/frinc/main.c) | [x86bart/qgen/src/glue.c](../../../../../../x86bart/qgen/src/glue.c) | Runs x86 to IR | Translation IR file |
| [x86bart/frinc/main.c](../../../../../../x86bart/frinc/main.c) | [x86bart/lisa/main.c](../../../../../../x86bart/lisa/main.c) | Runs a Tier | Translation IR file |
| [x86bart/frinc/main.c](../../../../../../x86bart/frinc/main.c) | [x86bart/qgen/src/emit-main.c](../../../../../../x86bart/qgen/src/emit-main.c) | Runs IR to C | qgen-emit |
| [x86bart/frinc/main.c](../../../../../../x86bart/frinc/main.c) | [RISC V GCC](../../../../../externals/risc-v-gcc.md "risc-v-gcc") | Compiles generated C | RV32 |
