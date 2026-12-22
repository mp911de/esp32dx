---
type: Groma Flow
title: Translate a Guest program
groma:
  id: translate-a-guest-program
---

The decided path of ADR 0010. FRINC drives every stage and a stored file sits between every two. Only the CLE and QEMU steps are built. The other steps use draft links.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Developer](../actors/developer.md "developer") | [FRINC](../systems/esp386dx/containers/bart/components/bart-frinc.md "bart-frinc") | Name the Guest program. |
| [FRINC](../systems/esp386dx/containers/bart/components/bart-frinc.md "bart-frinc") | [CLE](../systems/esp386dx/containers/bart/components/bart-cle.md "bart-cle") | Make the program ready and write its CLE file. |
| [FRINC](../systems/esp386dx/containers/bart/components/bart-frinc.md "bart-frinc") | [QGen](../systems/esp386dx/containers/bart/components/bart-qgen.md "bart-qgen") | Turn the CLE file into the Translation IR. |
| [QGen](../systems/esp386dx/containers/bart/components/bart-qgen.md "bart-qgen") | [QEMU TCG](../externals/qemu-tcg.md "qemu-tcg") | Decode x86 code with the QEMU front end. |
| [FRINC](../systems/esp386dx/containers/bart/components/bart-frinc.md "bart-frinc") | [LISA](../systems/esp386dx/containers/bart/components/bart-lisa.md "bart-lisa") | Apply the Passes of the chosen Tier to the Translation IR. |
| [FRINC](../systems/esp386dx/containers/bart/components/bart-frinc.md "bart-frinc") | [QGen](../systems/esp386dx/containers/bart/components/bart-qgen.md "bart-qgen") | Write C from the Translation IR. |
| [FRINC](../systems/esp386dx/containers/bart/components/bart-frinc.md "bart-frinc") | [RISC V GCC](../externals/risc-v-gcc.md "risc-v-gcc") | Compile the C to RV32 code. |
| [FRINC](../systems/esp386dx/containers/bart/components/bart-frinc.md "bart-frinc") | [Bartfile loader](../systems/esp386dx/containers/p4-firmware/components/module-loader.md "module-loader") | Cut the code into Banks and write the Bartfile for the Device. |
