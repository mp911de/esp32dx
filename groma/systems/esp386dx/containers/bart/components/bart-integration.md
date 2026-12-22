---
type: C4 Component
title: Device integration
status: stable
groma:
  id: bart-integration
  parent: bart
  code:
    - scanner: python
      file: x86bart/modules/build.py
    - scanner: python
      file: x86bart/modules/p4/link.py
description: Prepares patched source copies and wires the loader into the Device firmware.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/modules/p4/link.py](../../../../../../x86bart/modules/p4/link.py) | [x86bart/modules/p4/loader.c](../../../../../../x86bart/modules/p4/loader.c) | Links loader | Ninja |
| [x86bart/modules/build.py](../../../../../../x86bart/modules/build.py) | [x86bart/runtime/aot_run.h](../../../../../../x86bart/runtime/aot_run.h) | Applies runtime overlay | Tiny386 patch |
