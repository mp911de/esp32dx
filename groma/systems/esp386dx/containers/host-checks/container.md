---
type: C4 Container
title: Gates
status: stable
groma:
  id: host-checks
  parent: esp386dx
description: Gates and host checks that run scenarios and collect proof.
---

firmware/tests/gates.cmake selects the Gates. The shell Gates use Python helpers. Gates that need the former Mac build refer to firmware/native, which is gone.
