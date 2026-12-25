---
type: C4 Actor
title: Operator
status: stable
groma:
  id: operator
---

Runs Guest software and manages removable media and Device settings.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [Operator](operator.md "operator") | [firmware/main/main.c](../../firmware/main/main.c) | Powers on | Board |
| [Operator](operator.md "operator") | [firmware/components/service/web/app.js](../../firmware/components/service/web/app.js) | Opens console | Browser |
| [Operator](operator.md "operator") | [edx/edxlib/cli.py](../../edx/edxlib/cli.py) | Runs command | edx |
| [Operator](operator.md "operator") | [claude-win311/claude.c](../../claude-win311/claude.c) | Sends message | Win16 |
