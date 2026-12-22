---
type: C4 Component
title: Entry discovery
status: stable
groma:
  id: entry-discovery
  parent: bart
  code:
    - scanner: python
      file: x86bart/tools/seeds.py
    - scanner: python
      file: x86bart/tools/topbench/seeds.py
    - scanner: python
      file: x86bart/tools/ne_roots.py
    - scanner: python
      file: x86bart/tools/dosdriver.py
description: Derives translation starts from file structures or workload traces.
---
