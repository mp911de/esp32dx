---
type: C4 Component
title: Machine lifecycle
status: stable
groma:
  id: machine-core
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/machine/allocation.h
    - scanner: c
      file: firmware/components/machine/platform.c
    - scanner: c
      file: firmware/components/machine/machine-internal.h
    - scanner: c
      file: firmware/components/machine/allocation.c
    - scanner: c
      file: firmware/components/machine/faults.c
    - scanner: c
      file: firmware/components/machine/machine-core.h
    - scanner: c
      file: firmware/components/machine/core-guard.c
    - scanner: c
      file: firmware/components/machine/machine.h
    - scanner: c
      file: firmware/components/machine/machine.c
    - scanner: c
      file: firmware/components/machine/platform-host.c
    - scanner: c
      file: firmware/components/machine/marks.h
    - scanner: c
      file: firmware/components/machine/platform-esp.c
    - scanner: c
      file: firmware/components/machine/marks.c
description: Creates the PC, boots its ROMs and steps the processor.
---

firmware/components/machine/CMakeLists.txt selects fast/fast.c and the devices in firmware/cmake/tiny386.cmake. Pinned upstream code is represented by responsibilities below the emulator group.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/machine/machine.c](../../../../../../firmware/components/machine/machine.c) | [firmware/components/machine/cpu-clock.c](../../../../../../firmware/components/machine/cpu-clock.c) | Resets clock | cpu_clock_reset |
| [firmware/components/machine/machine.c](../../../../../../firmware/components/machine/machine.c) | [PC chipset](pc-chipset.md "pc-chipset") | Boots devices | pc_boot |
| [firmware/components/machine/machine.c](../../../../../../firmware/components/machine/machine.c) | [Tiny386 CPU](tiny386-cpu.md "tiny386-cpu") | Configures VRAM timing | cpui386_set_vram_wait |
