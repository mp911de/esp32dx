---
type: C4 Component
title: Device I2C bus
status: stable
groma:
  id: p4-i2c
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/i2c/board-i2c.h
      symbol: board_i2c_start
    - scanner: c
      file: firmware/components/i2c/board-i2c.c
      symbol: board_i2c_start
description: Shares the control bus of the Device with peripheral drivers.
---
