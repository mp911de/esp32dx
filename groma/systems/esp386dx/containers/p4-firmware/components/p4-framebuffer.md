---
type: C4 Component
title: Shared framebuffer
status: stable
groma:
  id: p4-framebuffer
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/framebuffer/framebuffer.h
    - scanner: c
      file: firmware/components/framebuffer/framebuffer.c
description: Publishes Guest pixels to local and remote readers.
---
