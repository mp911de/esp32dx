---
type: C4 Component
title: LISA
status: stable
groma:
  id: bart-lisa
  parent: bart
  code:
    - scanner: c
      file: x86bart/lisa/tier.c
    - scanner: c
      file: x86bart/lisa/ir.h
    - scanner: c
      file: x86bart/lisa/tier.h
    - scanner: c
      file: x86bart/lisa/ir.c
    - scanner: c
      file: x86bart/lisa/main.c
      symbol: main
description: Analyses the Translation IR and changes it through Passes.
---

LISA owns every change of the Translation IR (ADR 0010, ADR 0011). x86bart/lisa/tier.c registers Tier 0 with no Pass today, and the Python producers hand the Translation IR to qgen-emit without it.
