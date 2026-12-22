---
type: C4 Container
title: Firmware resources
status: stable
groma:
  id: image-builder
  parent: esp386dx
description: Packages boot assets for flashing.
---

firmware/cmake/resources.cmake invokes the FAT image and layout tools. Boot ROMs come from the pinned SeaBIOS dependency.
