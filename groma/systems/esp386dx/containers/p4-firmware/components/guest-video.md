---
type: C4 Component
title: VGA presentation
status: stable
groma:
  id: guest-video
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/machine/cp437.c
      symbol: cp437_to_utf8
    - scanner: c
      file: firmware/components/machine/video.c
    - scanner: c
      file: firmware/components/machine/vga-text.h
      symbol: capture_text
    - scanner: c
      file: firmware/components/machine/cp437.h
      symbol: cp437_to_utf8
    - scanner: c
      file: firmware/components/machine/text-screen.h
      symbol: TextScreen
    - scanner: c
      file: firmware/components/machine/vga-text.c
description: Refreshes guest pixels and decodes text cells for inspection.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/machine/video.c](../../../../../../firmware/components/machine/video.c) | [VGA controller](vga-controller.md "vga-controller") | Refreshes video | VGA |
| [firmware/components/machine/video.c](../../../../../../firmware/components/machine/video.c) | [firmware/components/framebuffer/framebuffer.c](../../../../../../firmware/components/framebuffer/framebuffer.c) | Publishes pixels | Framebuffer |
