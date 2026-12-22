---
type: C4 Component
title: Commands and setup
status: stable
groma:
  id: edx-commands
  parent: edx-cli
  code:
    - scanner: python
      file: edx/edxlib/cli.py
    - scanner: python
      file: edx/edxlib/__init__.py
    - scanner: python
      file: edx/bootstrap.py
description: Parses targets and commands and stages installation media.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [edx/edxlib/cli.py](../../../../../../edx/edxlib/cli.py) | [edx/edxlib/media.py](../../../../../../edx/edxlib/media.py) | Resolves media path | Python |
| [edx/edxlib/cli.py](../../../../../../edx/edxlib/cli.py) | [edx/edxlib/player.py](../../../../../../edx/edxlib/player.py) | Plays script | Python |
| [edx/edxlib/cli.py](../../../../../../edx/edxlib/cli.py) | [edx/edxlib/service.py](../../../../../../edx/edxlib/service.py) | Uploads file | Client.upload |
