---
type: C4 Component
title: Work guards
status: stable
groma:
  id: work-guards
  parent: host-checks
  code:
    - scanner: python
      file: tools/guard.py
    - scanner: python
      file: tools/hook-stop.py
    - scanner: python
      file: tools/hook-background.py
      symbol: background
  technology: Python
description: Bound background jobs of agents and reject a stop without a valid ledger.
---

guard.py owns the process group and the deadline of a background job. hook-background.py rejects direct background launches. hook-stop.py rejects a stop request without the ledger from the investigate skill. AGENTS.md names all three as enforcement.
