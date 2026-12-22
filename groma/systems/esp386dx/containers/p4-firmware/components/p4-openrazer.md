---
type: C4 Component
title: Mouse lights
status: stable
groma:
  id: p4-openrazer
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/openrazer/razer-report.h
    - scanner: c
      file: firmware/components/openrazer/include/openrazer.h
      symbol: openrazer_start
    - scanner: c
      file: firmware/components/openrazer/mood.h
      symbol: picture_mood
    - scanner: c
      file: firmware/components/openrazer/razer-report.c
    - scanner: c
      file: firmware/components/openrazer/lighting.h
    - scanner: c
      file: firmware/components/openrazer/usb.c
    - scanner: c
      file: firmware/components/openrazer/openrazer.c
    - scanner: c
      file: firmware/components/openrazer/mood.c
description: Encodes Razer lighting reports from system activity.
---
