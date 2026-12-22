---
type: C4 Component
title: DOS producers
status: stable
groma:
  id: dos-code
  parent: bart
  code:
    - scanner: python
      file: x86bart/tools/dosbanks.py
    - scanner: python
      file: x86bart/tools/doskernel.py
    - scanner: python
      file: x86bart/tools/dosboot.py
      symbol: emit
    - scanner: python
      file: x86bart/tools/frinc.py
    - scanner: python
      file: x86bart/tools/dos622.py
    - scanner: python
      file: x86bart/tools/translate-mov.py
    - scanner: python
      file: x86bart/tools/seal.py
    - scanner: python
      file: x86bart/tools/dosblocks.py
    - scanner: python
      file: x86bart/tools/glue.py
    - scanner: python
      file: x86bart/tools/merge.py
    - scanner: python
      file: x86bart/tools/topbench/merge.py
description: Python tools that drive the Translation of DOS programs, drivers, kernel and boot code.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/tools/translate-mov.py](../../../../../../x86bart/tools/translate-mov.py) | [x86bart/frinc/main.c](../../../../../../x86bart/frinc/main.c) | Loads executable | Frinc |
| [x86bart/tools/dosblocks.py](../../../../../../x86bart/tools/dosblocks.py) | [x86bart/qgen/src/glue.c](../../../../../../x86bart/qgen/src/glue.c) | Generates intermediate code | qgen |
| [x86bart/tools/dosblocks.py](../../../../../../x86bart/tools/dosblocks.py) | [x86bart/qgen/src/emit-main.c](../../../../../../x86bart/qgen/src/emit-main.c) | Emits C from IR | qgen-emit |
| [x86bart/tools/translate-mov.py](../../../../../../x86bart/tools/translate-mov.py) | [x86bart/tools/rvmodule.py](../../../../../../x86bart/tools/rvmodule.py) | Publishes module | Python |
