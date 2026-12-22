---
type: Groma Flow
title: Translate DOS blocks with the Python producers
groma:
  id: translate-dos-blocks-with-the-python-producers
---

The path that runs today. The DOS producers use FRINC as a loader, then QGen and qgen-emit. LISA is not on this path.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Developer](../actors/developer.md "developer") | [DOS producers](../systems/esp386dx/containers/bart/components/dos-code.md "dos-code") | Select a supported DOS program and request full blocks. |
| [DOS producers](../systems/esp386dx/containers/bart/components/dos-code.md "dos-code") | [FRINC](../systems/esp386dx/containers/bart/components/bart-frinc.md "bart-frinc") | Load the executable and recover its image and entry point. |
| [DOS producers](../systems/esp386dx/containers/bart/components/dos-code.md "dos-code") | [QGen](../systems/esp386dx/containers/bart/components/bart-qgen.md "bart-qgen") | Request the Translation IR for the program. |
| [QGen](../systems/esp386dx/containers/bart/components/bart-qgen.md "bart-qgen") | [QEMU TCG](../externals/qemu-tcg.md "qemu-tcg") | Decode x86 code with the QEMU front end. |
| [DOS producers](../systems/esp386dx/containers/bart/components/dos-code.md "dos-code") | [QGen](../systems/esp386dx/containers/bart/components/bart-qgen.md "bart-qgen") | Pass the Translation IR to qgen-emit for C. |
| [DOS producers](../systems/esp386dx/containers/bart/components/dos-code.md "dos-code") | [RISC-V compilation](../systems/esp386dx/containers/bart/components/rv-compiler.md "rv-compiler") | Publish the generated program as a module. |
| [RISC-V compilation](../systems/esp386dx/containers/bart/components/rv-compiler.md "rv-compiler") | [RISC V GCC](../externals/risc-v-gcc.md "risc-v-gcc") | Compile and link RV32 code. |
| [RISC-V compilation](../systems/esp386dx/containers/bart/components/rv-compiler.md "rv-compiler") | [Module packaging](../systems/esp386dx/containers/bart/components/module-packer.md "module-packer") | Pack the payload and metadata for the SD card. |
