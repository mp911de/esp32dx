---
type: C4 Actor
title: Developer
status: stable
groma:
  id: developer
---

Builds firmware and translations and examines verification evidence.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [Developer](developer.md "developer") | [Firmware build](../systems/esp386dx/containers/image-builder/components/firmware-build.md "firmware-build") | Selects target | CMake presets |
| [Developer](developer.md "developer") | [firmware/tools/gate-run.py](../../firmware/tools/gate-run.py) | Runs verification | CTest |
| [Developer](developer.md "developer") | [light-eye/eye.py](../../light-eye/eye.py) | Collects readings | Python |
| [Developer](developer.md "developer") | [x86bart/tools/translate-mov.py](../../x86bart/tools/translate-mov.py) | Selects DOS executable | CLI |
| [Developer](developer.md "developer") | [x86bart/lisa/main.c](../../x86bart/lisa/main.c) | Runs optional IR stage | CLI |
| [Developer](developer.md "developer") | [x86bart/tests/ratio/check.py](../../x86bart/tests/ratio/check.py) | Checks translation ratios | Python |
| [Developer](developer.md "developer") | [Repository checks](../systems/esp386dx/containers/host-checks/components/project-rules.md "project-rules") | Checks repository conventions | Python |

## Draft relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [Developer](developer.md "developer") | [x86bart/frinc/main.c](../../x86bart/frinc/main.c) | Translates a Guest program | CLI |
| [Developer](developer.md "developer") | [BART firmware feature](../systems/esp386dx/containers/p4-firmware/components/bart-firmware-feature.md "bart-firmware-feature") | Builds the firmware with the feature +bart | CMake workflow |
