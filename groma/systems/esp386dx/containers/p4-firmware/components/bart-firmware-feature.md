---
type: C4 Component
title: BART firmware feature
description: 'Planned: the firmware feature +bart builds the BART runtime into the Device firmware.'
status: draft
groma:
  id: bart-firmware-feature
  parent: p4-firmware
  technology: CMake, ESP-IDF
---

Planned, not built. The build folder name chooses the firmware features, such as p4pc+radio+trace. The feature +bart adds the BART runtime and the Bartfile loader to the P4 image through CMake. The firmware without +bart stays as it is.
