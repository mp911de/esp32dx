---
type: C4 Component
title: Guest session
status: stable
groma:
  id: p4-guest
  parent: p4-firmware
  code:
    - scanner: c
      file: firmware/components/guest/include/guest-service.h
    - scanner: c
      file: firmware/components/guest/text-request.h
    - scanner: c
      file: firmware/components/guest/guest-runtime.h
    - scanner: c
      file: firmware/components/guest/text-stream.c
      symbol: stream_text
    - scanner: c
      file: firmware/components/guest/guest.c
    - scanner: c
      file: firmware/components/guest/guest-media.c
    - scanner: c
      file: firmware/components/guest/guest-service.c
    - scanner: c
      file: firmware/components/guest/led.h
      symbol: led_tick
    - scanner: c
      file: firmware/components/guest/floppy.h
    - scanner: c
      file: firmware/components/guest/guest-media.h
    - scanner: c
      file: firmware/components/guest/include/text-stream.h
      symbol: stream_text
    - scanner: c
      file: firmware/components/guest/floppy.c
    - scanner: c
      file: firmware/components/guest/include/guest.h
description: Runs the machine, delivers queued events and distributes audio.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [firmware/components/guest/guest.c](../../../../../../firmware/components/guest/guest.c) | [firmware/components/guest/boot.c](../../../../../../firmware/components/guest/boot.c) | Enters preboot | boot_show |
| [firmware/components/guest/guest.c](../../../../../../firmware/components/guest/guest.c) | [firmware/components/machine/machine.c](../../../../../../firmware/components/machine/machine.c) | Steps machine | machine_step |
| [firmware/components/guest/guest.c](../../../../../../firmware/components/guest/guest.c) | [firmware/components/machine/ps2.c](../../../../../../firmware/components/machine/ps2.c) | Injects key events | machine_key |
| [firmware/components/guest/guest.c](../../../../../../firmware/components/guest/guest.c) | [firmware/components/machine/video.c](../../../../../../firmware/components/machine/video.c) | Requests redraw | machine_draw |
| [firmware/components/guest/guest.c](../../../../../../firmware/components/guest/guest.c) | [firmware/components/machine/audio.c](../../../../../../firmware/components/machine/audio.c) | Mixes due samples | machine_mix_audio |
| [firmware/components/guest/guest.c](../../../../../../firmware/components/guest/guest.c) | [firmware/components/sound/port-p4.c](../../../../../../firmware/components/sound/port-p4.c) | Queues local audio | Sound sink |
| [firmware/components/guest/guest.c](../../../../../../firmware/components/guest/guest.c) | [firmware/components/service/src/sound.c](../../../../../../firmware/components/service/src/sound.c) | Publishes audio | service_sound_write |
| [firmware/components/guest/guest-media.c](../../../../../../firmware/components/guest/guest-media.c) | [firmware/components/machine/drives.c](../../../../../../firmware/components/machine/drives.c) | Changes disc | machine_cdrom |
| [firmware/components/guest/guest.c](../../../../../../firmware/components/guest/guest.c) | [firmware/components/machine/ne2000-port.c](../../../../../../firmware/components/machine/ne2000-port.c) | Attaches adapter | machine_network_port |
