---
type: C4 Component
title: Guest sound mixer
status: stable
groma:
  id: guest-audio
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/machine/sound-card.c
      symbol: machine_sound_card
    - scanner: c
      file: firmware/components/machine/audio.c
description: Selects the sound card and mixes Sound Blaster, speaker and CD samples.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/machine/audio.c](../../../../../../firmware/components/machine/audio.c) | [firmware/components/optical/cdda.c](../../../../../../firmware/components/optical/cdda.c) | Mixes CD audio | CDDA |
