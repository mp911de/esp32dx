---
type: C4 Component
title: Translation ratio Gate
status: stable
groma:
  id: ratio-gate
  parent: host-checks
  code:
    - scanner: python
      file: x86bart/tests/ratio/record.py
    - scanner: python
      file: x86bart/tests/ratio/experiment.py
    - scanner: python
      file: x86bart/tests/ratio/check.py
    - scanner: python
      file: x86bart/tests/ratio/modules.py
    - scanner: python
      file: x86bart/tests/ratio/census.py
    - scanner: python
      file: x86bart/tests/ratio/causes.py
    - scanner: python
      file: x86bart/tests/ratio/population.py
description: Records and replays workloads for the instruction ratio checks.
---
