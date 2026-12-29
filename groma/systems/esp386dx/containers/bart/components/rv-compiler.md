---
type: C4 Component
title: RISC-V compilation
status: stable
groma:
  id: rv-compiler
  parent: bart
  code:
    - scanner: python
      file: x86bart/tests/verify-linked.py
description: Drives the cross compiler and packs a module in the form before the Bartfile, for a Gate.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/tests/verify-linked.py](../../../../../../x86bart/tests/verify-linked.py) | [RISC V GCC](../../../../../externals/risc-v-gcc.md "risc-v-gcc") | Compiles generated C | RV32 |
| [x86bart/tests/verify-linked.py](../../../../../../x86bart/tests/verify-linked.py) | [x86bart/modules/pack.py](../../../../../../x86bart/modules/pack.py) | Packages payload | Python |
