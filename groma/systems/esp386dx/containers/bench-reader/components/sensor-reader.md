---
type: C4 Component
title: Serial measurements
status: stable
groma:
  id: sensor-reader
  parent: bench-reader
  code:
    - scanner: python
      file: light-eye/eye.py
description: Parses and checks EYE records from the instrument.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [light-eye/eye.py](../../../../../../light-eye/eye.py) | [light-eye/main/light-eye.c](../../../../../../light-eye/main/light-eye.c) | Reads measurements | Serial |
