---
type: C4 Component
title: Guest clock
status: stable
groma:
  id: guest-clock
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/machine/guest-timer.h
    - scanner: c
      file: firmware/components/machine/guest-timer.c
    - scanner: c
      file: firmware/components/machine/cpu-clock.c
description: Accounts for guest execution time and schedules timer events.
---
