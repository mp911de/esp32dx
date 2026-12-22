---
type: C4 Component
title: Exchange media
status: stable
groma:
  id: p4-media
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/media/include/floppy-image.h
    - scanner: c
      file: firmware/components/media/include/fat-volume.h
    - scanner: c
      file: firmware/components/media/shortname.c
    - scanner: c
      file: firmware/components/media/floppy-image.c
    - scanner: c
      file: firmware/components/media/shortname.h
    - scanner: c
      file: firmware/components/media/fat-volume.c
    - scanner: c
      file: firmware/components/media/exchange-disc.c
    - scanner: c
      file: firmware/components/media/include/exchange-disc.h
description: Builds disc and floppy views of files and FAT volumes.
---
