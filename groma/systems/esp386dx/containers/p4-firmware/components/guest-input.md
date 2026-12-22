---
type: C4 Component
title: PC input
status: stable
groma:
  id: guest-input
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/machine/ps2.c
    - scanner: c
      file: firmware/components/machine/pointer.c
description: Delivers keyboard, relative mouse and absolute pointer events to the PC.
---
