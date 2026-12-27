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
description: Manages process groups and records scenario outcomes including skips.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
