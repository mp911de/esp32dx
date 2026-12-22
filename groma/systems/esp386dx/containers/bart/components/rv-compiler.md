---
type: C4 Component
title: RISC-V compilation
status: stable
groma:
  id: rv-compiler
  parent: bart
  code:
    - scanner: python
      file: x86bart/tools/rvmodule.py
description: Drives the cross compiler and publishes packed modules, the form before the Bartfile.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/tools/rvmodule.py](../../../../../../x86bart/tools/rvmodule.py) | [RISC V GCC](../../../../../externals/risc-v-gcc.md "risc-v-gcc") | Compiles generated C | RV32 |
| [x86bart/tools/rvmodule.py](../../../../../../x86bart/tools/rvmodule.py) | [x86bart/modules/pack.py](../../../../../../x86bart/modules/pack.py) | Packages payload | Python |
