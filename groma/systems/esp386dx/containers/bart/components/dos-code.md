---
type: C4 Component
title: DOS block tools
status: stable
groma:
  id: dos-code
  parent: bart
  code:
    - scanner: python
      file: x86bart/tests/frinc.py
    - scanner: python
      file: x86bart/tests/seal.py
    - scanner: python
      file: x86bart/tools/dosblocks.py
description: Python tools that the Gates use to load DOS programs and to write modules.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/tools/dosblocks.py](../../../../../../x86bart/tools/dosblocks.py) | [x86bart/qgen/src/glue.c](../../../../../../x86bart/qgen/src/glue.c) | Generates intermediate code | qgen |
| [x86bart/tools/dosblocks.py](../../../../../../x86bart/tools/dosblocks.py) | [x86bart/qgen/src/emit-main.c](../../../../../../x86bart/qgen/src/emit-main.c) | Emits C from IR | qgen-emit |
