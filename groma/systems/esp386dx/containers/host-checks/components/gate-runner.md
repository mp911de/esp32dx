---
type: C4 Component
title: Gate runner
status: stable
groma:
  id: gate-runner
  parent: host-checks
  code:
    - scanner: python
      file: firmware/tools/process_group.py
    - scanner: python
      file: firmware/tools/gate-run.py
description: Manages process groups and records scenario outcomes including skips.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/tools/gate-run.py](../../../../../../firmware/tools/gate-run.py) | [Guest scenarios](guest-scenarios.md "guest-scenarios") | Supervises scenarios | Subprocess |
