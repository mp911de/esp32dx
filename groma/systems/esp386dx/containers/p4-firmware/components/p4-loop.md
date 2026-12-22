---
type: C4 Component
title: Event loop library
status: stable
groma:
  id: p4-loop
  parent: p4-firmware
  code:
    - scanner: cpp
      file: firmware/components/loop/include/loop.hpp
    - scanner: cpp
      file: firmware/components/loop/loop.cpp
description: Schedules work and deadlines on FreeRTOS.
---

The component has its own build registration. No application consumer is assumed.
