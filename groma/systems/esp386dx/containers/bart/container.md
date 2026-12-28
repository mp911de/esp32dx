---
type: C4 Container
title: BART
status: stable
groma:
  id: bart
  parent: esp386dx
description: Turns whole Guest programs into native code for the Device.
---

BART is CLE, QGen, LISA and FRINC, each written in C, with stored files between them (ADR 0010). CLE hands QGen the CLE file. QGen, LISA and FRINC hand each other the Translation IR. FRINC is the driver and delivers the Bartfile. The driver role is not built, so the Mac emulator runs the four programs in turn. Links marked as draft are decided and not yet built.
