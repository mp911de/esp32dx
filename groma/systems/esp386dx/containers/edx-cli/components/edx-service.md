---
type: C4 Component
title: Service client
status: stable
groma:
  id: edx-service
  parent: edx-cli
  code:
    - scanner: python
      file: edx/edxlib/service.py
description: Encodes HTTP requests and handles service responses.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [edx/edxlib/service.py](../../../../../../edx/edxlib/service.py) | [firmware/components/service/src/server.c](../../../../../../firmware/components/service/src/server.c) | Calls service | HTTP |
