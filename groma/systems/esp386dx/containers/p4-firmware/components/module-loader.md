---
type: C4 Component
title: Bartfile loader
status: stable
groma:
  id: module-loader
  parent: p4-firmware
  code:
    - scanner: c
      file: x86bart/modules/dos-bartfile.h
    - scanner: c
      file: x86bart/modules/map.h
    - scanner: c
      file: x86bart/modules/le-guard.h
    - scanner: c
      file: x86bart/modules/rv32.h
    - scanner: c
      file: x86bart/modules/module.h
    - scanner: c
      file: x86bart/modules/abi.h
    - scanner: c
      file: x86bart/modules/ne-guard.h
    - scanner: c
      file: x86bart/modules/hma.h
description: Recognises, checks and binds translated code for the runtime. The Device firmware does not contain it yet.
---

It loads one kind of file, the Bartfile of ADR 0010, written by FRINC.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/modules/dos-bartfile.h](../../../../../../x86bart/modules/dos-bartfile.h) | [firmware/components/storage/storage-idf.c](../../../../../../firmware/components/storage/storage-idf.c) | Searches card | Mounted SD filesystem |
| [x86bart/modules/dos-bartfile.h](../../../../../../x86bart/modules/dos-bartfile.h) | [x86bart/runtime/aot_run.h](../../../../../../x86bart/runtime/aot_run.h) | Binds a Bartfile | BART |
