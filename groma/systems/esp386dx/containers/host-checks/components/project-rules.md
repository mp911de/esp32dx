---
type: C4 Component
title: Repository checks
status: stable
groma:
  id: project-rules
  parent: host-checks
  code:
    - scanner: python
      file: firmware/tests/host/rules.py
    - scanner: python
      file: tools/check-docs.py
description: Checks project conventions including Gate scripts and patches.
---
