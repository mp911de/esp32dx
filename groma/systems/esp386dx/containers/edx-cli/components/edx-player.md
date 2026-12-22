---
type: C4 Component
title: Script playback
status: stable
groma:
  id: edx-player
  parent: edx-cli
  code:
    - scanner: python
      file: edx/edxlib/player.py
description: Sends input and waits for guest screen evidence.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [edx/edxlib/player.py](../../../../../../edx/edxlib/player.py) | [edx/edxlib/service.py](../../../../../../edx/edxlib/service.py) | Sends input and probes | Python |
