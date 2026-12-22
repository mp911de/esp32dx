---
type: C4 Component
title: PC chipset
status: stable
groma:
  id: pc-chipset
  parent: p4-firmware
---

Tiny386 pc.c dispatches I/O to emulated devices including the DMA controller, interrupt controller and PC speaker. See firmware/cmake/tiny386.cmake.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [PC chipset](pc-chipset.md "pc-chipset") | [VGA controller](vga-controller.md "vga-controller") | Hosts video device | VGA |
| [PC chipset](pc-chipset.md "pc-chipset") | [tiny386](../../../../../externals/tiny386.md "tiny386") | Builds from pinned source | firmware/patches |
