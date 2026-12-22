---
type: C4 Component
title: Pre-boot screen
status: stable
groma:
  id: p4-preboot
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/preboot/problem.h
      symbol: problem_draw
    - scanner: c
      file: firmware/components/preboot/splash.h
    - scanner: c
      file: firmware/components/preboot/splash.c
    - scanner: c
      file: firmware/components/preboot/preboot.c
    - scanner: c
      file: firmware/components/preboot/preboot.h
description: Shows startup choices, problems and the countdown.
---
