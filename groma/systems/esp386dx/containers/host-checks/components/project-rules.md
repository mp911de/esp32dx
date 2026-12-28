---
type: C4 Component
title: Repository checks
status: stable
groma:
  id: project-rules
  parent: host-checks
  code:
    - scanner: python
      file: tools/check-docs.py
description: Checks that the paths named in the documentation exist.
---
