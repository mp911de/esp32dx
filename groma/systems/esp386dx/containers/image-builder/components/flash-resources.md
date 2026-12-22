---
type: C4 Component
title: Flash layout
status: stable
groma:
  id: flash-resources
  parent: image-builder
  code:
    - scanner: python
      file: firmware/tools/flash-layout.py
      symbol: layout
    - scanner: python
      file: firmware/tools/flash-assets.py
      symbol: main
description: Prepares the FAT resource image and flash placement.
---
