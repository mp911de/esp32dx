---
type: C4 Component
title: VGA controller
status: stable
groma:
  id: vga-controller
  parent: p4-firmware
---

tiny386 vga.c owns video memory and retrace. See patches 0013 and 0031 in firmware/patches/tiny386.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [VGA controller](vga-controller.md "vga-controller") | [tiny386](../../../../../externals/tiny386.md "tiny386") | Builds from pinned source | firmware/patches |
