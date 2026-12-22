---
type: C4 Component
title: Audio output
status: stable
groma:
  id: p4-sound
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/sound/es8311-volume.c
    - scanner: c
      file: firmware/components/sound/feedback-mixer.h
    - scanner: c
      file: firmware/components/sound/port-sound.h
    - scanner: c
      file: firmware/components/sound/capture-files.c
    - scanner: c
      file: firmware/components/sound/es8311-volume.h
    - scanner: c
      file: firmware/components/sound/i2s-output.h
    - scanner: c
      file: firmware/components/sound/playback.h
    - scanner: c
      file: firmware/components/sound/i2s-output.c
    - scanner: c
      file: firmware/components/sound/capture.h
    - scanner: c
      file: firmware/components/sound/capture.c
    - scanner: c
      file: firmware/components/sound/feedback.c
    - scanner: c
      file: firmware/components/sound/feedback.h
    - scanner: c
      file: firmware/components/sound/feedback-mixer.c
    - scanner: c
      file: firmware/components/sound/port-p4.c
    - scanner: c
      file: firmware/components/sound/capture-files.h
    - scanner: c
      file: firmware/components/sound/es8311.c
    - scanner: c
      file: firmware/components/sound/es8311-output.h
    - scanner: c
      file: firmware/components/sound/playback.c
description: Queues playback, controls the ES8311 codec and records optional captures.
---

The device path uses esp_codec_dev for ES8311 control and the ESP-IDF I2S driver. Recording is conditional on CONFIG_ESP386_AUDIO_RECORDING.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/sound/es8311.c](../../../../../../firmware/components/sound/es8311.c) | [firmware/components/i2c/board-i2c.c](../../../../../../firmware/components/i2c/board-i2c.c) | Configures codec | I2C |
