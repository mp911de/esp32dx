---
type: C4 Component
title: Module packaging
status: stable
groma:
  id: module-packer
  parent: bart
  code:
    - scanner: c
      file: x86bart/modules/check.c
    - scanner: python
      file: x86bart/modules/pack.py
description: Builds module metadata and checks RISC-V payloads.
---
