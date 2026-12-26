---
type: C4 Component
title: Windows producers
status: stable
groma:
  id: windows-code
  parent: bart
  code:
    - scanner: python
      file: x86bart/tools/le32full.py
    - scanner: python
      file: x86bart/tools/le.py
    - scanner: python
      file: x86bart/tools/le_module.py
    - scanner: python
      file: x86bart/tools/win16.py
description: Python tools that translate NE segments and LE objects.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
