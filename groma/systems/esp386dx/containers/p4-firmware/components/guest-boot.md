---
type: C4 Component
title: Boot selection
status: stable
groma:
  id: guest-boot
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/guest/boot-media.c
    - scanner: c
      file: firmware/components/guest/boot.h
    - scanner: c
      file: firmware/components/guest/boot.c
    - scanner: c
      file: firmware/components/guest/include/boot-memory.h
    - scanner: c
      file: firmware/components/guest/boot-media.h
description: Applies the selected media, CPU speed and FPU configuration before boot.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/guest/boot.c](../../../../../../firmware/components/guest/boot.c) | [firmware/components/preboot/preboot.c](../../../../../../firmware/components/preboot/preboot.c) | Reads boot choices | Preboot screen |
| [firmware/components/guest/boot.c](../../../../../../firmware/components/guest/boot.c) | [firmware/components/machine/machine.c](../../../../../../firmware/components/machine/machine.c) | Boots configured PC | machine_boot |
