---
type: C4 Component
title: Recovery service
status: stable
groma:
  id: p4-recovery
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/recovery/recovery.h
      symbol: recovery_system
    - scanner: c
      file: firmware/components/recovery/recovery.c
description: Keeps management available when Guest startup fails.
---
