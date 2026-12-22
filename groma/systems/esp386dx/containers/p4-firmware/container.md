---
type: C4 Container
title: Device firmware
status: stable
groma:
  id: p4-firmware
  parent: esp386dx
description: Hosts the PC, physical devices and management services.
---

firmware/main/CMakeLists.txt selects the Device entry. The machine target links the fast tiny386 core. The Bartfile loader and the Translation dispatch are only part of the image that the separate x86bart integration prepares.
