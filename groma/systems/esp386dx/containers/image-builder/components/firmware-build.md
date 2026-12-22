---
type: C4 Component
title: Firmware build
status: stable
groma:
  id: firmware-build
  parent: image-builder
---

Root presets drive ESP-IDF and CMake. firmware/cmake/dependencies.json pins source archives. The build applies ordered patches before compiling.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [Firmware build](firmware-build.md "firmware-build") | [ESP IDF](../../../../../externals/esp-idf.md "esp-idf") | Builds applications | CMake |
| [Firmware build](firmware-build.md "firmware-build") | [firmware/tools/flash-assets.py](../../../../../../firmware/tools/flash-assets.py) | Packages assets | CMake |
| [Firmware build](firmware-build.md "firmware-build") | [radio/main/radio.c](../../../../../../radio/main/radio.c) | Builds Radio module image | ESP-IDF |
| [Firmware build](firmware-build.md "firmware-build") | [firmware/main/main.c](../../../../../../firmware/main/main.c) | Builds Device image | ESP-IDF |
