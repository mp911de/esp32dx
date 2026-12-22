---
type: C4 Component
title: QGen
status: stable
groma:
  id: bart-qgen
  parent: bart
  code:
    - scanner: c
      file: x86bart/qgen/src/glue.c
    - scanner: c
      file: x86bart/qgen/src/qgen.h
    - scanner: c
      file: x86bart/qgen/src/adapter.c
    - scanner: c
      file: x86bart/qgen/src/emit-main.c
      symbol: main
    - scanner: c
      file: x86bart/qgen/src/emit.c
description: Reads x86 code into the Translation IR and writes C from the Translation IR.
---

glue.c reads a CLE file and adapter.c links the x86 front end of QEMU 8.0.5 to produce the Translation IR. emit.c and emit-main.c form the qgen-emit program that writes C. Only the adapter links QEMU. QGen handles 16-bit real mode today. Protected mode is decided and not built (ADR 0012).

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/qgen/src/adapter.c](../../../../../../x86bart/qgen/src/adapter.c) | [QEMU TCG](../../../../../externals/qemu-tcg.md "qemu-tcg") | Lifts x86 instructions | TCG |
| [x86bart/qgen/src/glue.c](../../../../../../x86bart/qgen/src/glue.c) | [x86bart/cle/cle.h](../../../../../../x86bart/cle/cle.h) | Reads CLE programs | CLE |
