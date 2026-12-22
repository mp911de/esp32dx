---
type: C4 Component
title: Tiny386 CPU
status: stable
groma:
  id: tiny386-cpu
  parent: p4-firmware
---

The pinned fast core executes x86 instructions. firmware/cmake/tiny386.cmake also lists the interpreter. Patches 0003 to 0005 cover control transfers and instruction timing.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [Tiny386 CPU](tiny386-cpu.md "tiny386-cpu") | [Guest software](../../../../../externals/guest-software.md "guest-software") | Executes instructions | x86 |
| [Tiny386 CPU](tiny386-cpu.md "tiny386-cpu") | [tiny386](../../../../../externals/tiny386.md "tiny386") | Builds from pinned source | firmware/patches |
