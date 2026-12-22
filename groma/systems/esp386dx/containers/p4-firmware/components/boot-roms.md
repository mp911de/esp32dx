---
type: C4 Component
title: Boot ROMs
status: stable
groma:
  id: boot-roms
  parent: p4-firmware
---

firmware/main/CMakeLists.txt prepares BIOS and VGA BIOS from the pinned SeaBIOS dependency.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [Boot ROMs](boot-roms.md "boot-roms") | [SeaBIOS](../../../../../externals/seabios.md "seabios") | Builds ROM images | CMake |
