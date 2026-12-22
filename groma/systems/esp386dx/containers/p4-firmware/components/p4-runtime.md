---
type: C4 Component
title: Memory and task budgets
status: stable
groma:
  id: p4-runtime
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/runtime/task-stacks.h
    - scanner: c
      file: firmware/components/runtime/psram.c
    - scanner: c
      file: firmware/components/runtime/config.h
    - scanner: c
      file: firmware/components/runtime/pcm.h
    - scanner: c
      file: firmware/components/runtime/psram.h
    - scanner: c
      file: firmware/components/runtime/priority.h
description: Defines stack sizes, priorities and PSRAM allocation helpers.
---
