---
type: C4 Component
title: Build checks
status: stable
groma:
  id: build-checks
  parent: host-checks
---

firmware/tools/check-build.sh and firmware/tests/gates.cmake define build coverage. The radio has its own presets.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [Build checks](build-checks.md "build-checks") | [Firmware build](../../image-builder/components/firmware-build.md "firmware-build") | Checks variants | CMake presets |
