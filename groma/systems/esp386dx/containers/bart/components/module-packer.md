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
      file: x86bart/modules/wolf_irq.py
    - scanner: python
      file: x86bart/modules/pack.py
    - scanner: python
      file: x86bart/modules/rvcheck.py
      symbol: verify
    - scanner: python
      file: x86bart/modules/segments.py
    - scanner: python
      file: x86bart/modules/host.py
description: Builds module metadata and checks RISC-V payloads.
---
