---
type: C4 Component
title: Bartfile loader
status: stable
groma:
  id: module-loader
  parent: p4-firmware
  code:
    - scanner: c
      file: x86bart/modules/ne-bundle.h
    - scanner: c
      file: x86bart/modules/p4/loader.c
    - scanner: c
      file: x86bart/modules/le-full-call.h
    - scanner: c
      file: x86bart/modules/ne-owner.h
    - scanner: c
      file: x86bart/modules/map.h
    - scanner: c
      file: x86bart/modules/p4/timing.h
    - scanner: c
      file: x86bart/modules/le-format.h
    - scanner: c
      file: x86bart/modules/driver-guard.h
      symbol: bart_driver_ready
    - scanner: c
      file: x86bart/modules/le-frame.h
    - scanner: c
      file: x86bart/modules/full-frame.h
    - scanner: c
      file: x86bart/modules/le-guard.h
    - scanner: c
      file: x86bart/modules/envelope.h
    - scanner: c
      file: x86bart/modules/le-rv32.h
    - scanner: c
      file: x86bart/modules/ne-index.h
    - scanner: c
      file: x86bart/modules/module.h
    - scanner: c
      file: x86bart/modules/dos-bank.h
    - scanner: c
      file: x86bart/modules/le-full.h
    - scanner: c
      file: x86bart/modules/kernel-memory.h
    - scanner: c
      file: x86bart/modules/catalog.h
    - scanner: c
      file: x86bart/modules/services.h
    - scanner: c
      file: x86bart/modules/le-host.h
      symbol: bart_le_load
    - scanner: c
      file: x86bart/modules/le-ops.h
    - scanner: c
      file: x86bart/modules/scaler.h
      symbol: bart_moves
    - scanner: c
      file: x86bart/modules/boot-guard.h
    - scanner: c
      file: x86bart/modules/full-step.h
    - scanner: c
      file: x86bart/modules/ne-guard.h
    - scanner: c
      file: x86bart/modules/hma.h
    - scanner: c
      file: x86bart/modules/full-format.h
      symbol: bart_full_valid
description: Picks the Translation of a Guest program from the SD card and checks version and CRC before binding.
---

The files it loads today are the modules that x86bart/modules/pack.py writes. ADR 0010 names the Bartfile, written by FRINC, as their successor.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/modules/p4/loader.c](../../../../../../x86bart/modules/p4/loader.c) | [x86bart/runtime/aot_run.h](../../../../../../x86bart/runtime/aot_run.h) | Binds compatible module | BART |
| [x86bart/modules/catalog.h](../../../../../../x86bart/modules/catalog.h) | [firmware/components/storage/storage-idf.c](../../../../../../firmware/components/storage/storage-idf.c) | Searches card | Mounted SD filesystem |
