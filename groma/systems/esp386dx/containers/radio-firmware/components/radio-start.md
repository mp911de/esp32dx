---
type: C4 Component
title: Radio startup
status: stable
groma:
  id: radio-start
  parent: radio-firmware
  code:
    - scanner: c
      file: radio/main/radio.c
      symbol: app_main
description: Initializes NVS and the event loop for the hosted stack.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [radio/main/radio.c](../../../../../../radio/main/radio.c) | [ESP IDF](../../../../../externals/esp-idf.md "esp-idf") | Initializes NVS and events | ESP-IDF |
| [radio/main/radio.c](../../../../../../radio/main/radio.c) | [ESP-Hosted](../../../../../externals/esp-hosted.md "esp-hosted") | Serves the link | SDIO |
