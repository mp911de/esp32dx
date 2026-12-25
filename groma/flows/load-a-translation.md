---
type: Groma Flow
title: Load a Translation
groma:
  id: load-a-translation
---

Only the BART firmware variant includes this path. x86bart/runtime/aot_run.h includes catalog.h in the runtime. An unhandled address returns to Tiny386.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Developer](../actors/developer.md "developer") | [Device integration](../systems/esp386dx/containers/bart/components/bart-integration.md "bart-integration") | Prepare the variant using patched copies of the runtime and CPU sources. |
| [Device integration](../systems/esp386dx/containers/bart/components/bart-integration.md "bart-integration") | [Bartfile loader](../systems/esp386dx/containers/p4-firmware/components/module-loader.md "module-loader") | Link the loader into the P4 image. |
| [Bartfile loader](../systems/esp386dx/containers/p4-firmware/components/module-loader.md "module-loader") | [SD storage](../systems/esp386dx/containers/p4-firmware/components/p4-storage.md "p4-storage") | Search the mounted card for candidate modules at runtime. |
| [Bartfile loader](../systems/esp386dx/containers/p4-firmware/components/module-loader.md "module-loader") | [Translation dispatch](../systems/esp386dx/containers/p4-firmware/components/bart-runtime.md "bart-runtime") | Validate firmware version and CRC and bind a compatible payload through the catalog. |
| [Translation dispatch](../systems/esp386dx/containers/p4-firmware/components/bart-runtime.md "bart-runtime") | [Tiny386 CPU](../systems/esp386dx/containers/p4-firmware/components/tiny386-cpu.md "tiny386-cpu") | Resume ordinary execution when the translation cannot handle the current Guest state. |
