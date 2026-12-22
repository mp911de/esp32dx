---
type: C4 Component
title: Display output
status: stable
groma:
  id: p4-display
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/display/controls-overlay.h
    - scanner: c
      file: firmware/components/display/output.h
    - scanner: c
      file: firmware/components/display/port-display.h
    - scanner: c
      file: firmware/components/display/board-display.h
    - scanner: c
      file: firmware/components/display/display-ppa.c
    - scanner: c
      file: firmware/components/display/output.c
    - scanner: c
      file: firmware/components/display/controls-overlay.c
    - scanner: c
      file: firmware/components/display/board-lt8912b.c
    - scanner: c
      file: firmware/components/display/fps-overlay.h
    - scanner: c
      file: firmware/components/display/display.c
    - scanner: c
      file: firmware/components/display/display-ppa.h
    - scanner: c
      file: firmware/components/display/port-p4.c
    - scanner: c
      file: firmware/components/display/display.h
    - scanner: c
      file: firmware/components/display/fps-overlay.c
    - scanner: c
      file: firmware/components/display/board-lt8912b.h
description: Transforms frames, draws overlays and submits panel updates.
---

The P4 output uses the Raspberry Pi Touch Display 2 driver and ESP LCD. The display component registers a separate source set for the Linux target. See firmware/components/display/CMakeLists.txt.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/display/port-p4.c](../../../../../../firmware/components/display/port-p4.c) | [firmware/components/framebuffer/framebuffer.c](../../../../../../firmware/components/framebuffer/framebuffer.c) | Reads frame | Framebuffer |
| [firmware/components/display/output.c](../../../../../../firmware/components/display/output.c) | [firmware/components/i2c/board-i2c.c](../../../../../../firmware/components/i2c/board-i2c.c) | Probes panel | I2C |
