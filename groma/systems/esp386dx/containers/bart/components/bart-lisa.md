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
      file: x86bart/lisa/tier.h
    - scanner: c
      file: x86bart/lisa/main.c
      symbol: main
description: Analyses the Translation IR and changes it through Passes.
---

LISA owns every change of the Translation IR (ADR 0010, ADR 0011). x86bart/lisa/tier.c registers Tier 0 with no Pass today. `clets`, `qgen`, `lisa` and `frinc` run in this order. The Mac emulator applies the Tier `loops` to the DOS kernel and no Pass to other programs.
