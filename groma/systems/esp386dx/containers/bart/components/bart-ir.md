---
type: C4 Component
title: Translation IR
status: stable
groma:
  id: bart-ir
  parent: bart
  code:
    - scanner: c
      file: x86bart/ir/ir.c
    - scanner: c
      file: x86bart/ir/ir.h
description: Reads, checks, fills and writes the Translation IR file.
---

The library holds the Translation IR format.
