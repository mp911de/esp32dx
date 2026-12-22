---
type: C4 Component
title: Windows producers
status: stable
groma:
  id: windows-code
  parent: bart
  code:
    - scanner: python
      file: x86bart/tools/ne-batch.py
    - scanner: python
      file: x86bart/tools/le32full.py
    - scanner: python
      file: x86bart/tools/le.py
    - scanner: python
      file: x86bart/tools/le_module.py
    - scanner: python
      file: x86bart/tools/ne-bundle.py
    - scanner: python
      file: x86bart/tools/win16full.py
    - scanner: python
      file: x86bart/tools/neindex.py
      symbol: identifier
    - scanner: python
      file: x86bart/tools/win16.py
description: Python tools that translate NE segments and LE objects.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/tools/win16full.py](../../../../../../x86bart/tools/win16full.py) | [x86bart/tools/ne_roots.py](../../../../../../x86bart/tools/ne_roots.py) | Discovers entry points | Python |
| [x86bart/tools/ne-batch.py](../../../../../../x86bart/tools/ne-batch.py) | [x86bart/tools/rvmodule.py](../../../../../../x86bart/tools/rvmodule.py) | Publishes NE modules | Python |
