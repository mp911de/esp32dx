---
type: C4 Component
title: Console views
status: stable
groma:
  id: web-panel
  parent: service-browser
  code:
    - scanner: javascript
      file: firmware/components/service/web/app.js
description: Displays the screen and status and sends input and settings.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/service/web/app.js](../../../../../../firmware/components/service/web/app.js) | [firmware/components/service/src/server.c](../../../../../../firmware/components/service/src/server.c) | Requests service | HTTP and WebSocket |
