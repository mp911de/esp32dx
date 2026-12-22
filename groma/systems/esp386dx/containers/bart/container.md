---
type: C4 Container
title: BART
status: stable
groma:
  id: bart
  parent: esp386dx
description: Turns whole Guest programs into native code for the Device.
---

BART is CLE, QGen, LISA and FRINC, each written in C, with stored files between them (ADR 0010). CLE hands QGen the CLE file. QGen, LISA and FRINC hand each other the Translation IR. FRINC is the driver and delivers the Bartfile. The Python producers under x86bart/tools still do the driving today. Each one goes when QGen covers its programs (ADR 0012). Links marked as draft are decided and not yet built.
