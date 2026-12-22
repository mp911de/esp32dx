---
type: C4 Component
title: UART trace
status: stable
groma:
  id: p4-trace
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/trace/trace.h
    - scanner: c
      file: firmware/components/trace/trace.c
description: Encodes timing markers on a dedicated serial channel.
---
