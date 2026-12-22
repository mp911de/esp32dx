---
type: C4 Component
title: Panel touch
status: stable
groma:
  id: p4-touch
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/touch/port-touch.c
    - scanner: c
      file: firmware/components/touch/port-touch.h
      symbol: touch_port_start
description: Reads panel contacts and hands them to the gesture decoder in USB and input routing.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/touch/port-touch.c](../../../../../../firmware/components/touch/port-touch.c) | [firmware/components/i2c/board-i2c.c](../../../../../../firmware/components/i2c/board-i2c.c) | Opens touch bus | I2C |
