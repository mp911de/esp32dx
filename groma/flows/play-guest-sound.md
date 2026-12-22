---
type: Groma Flow
title: Play guest sound
groma:
  id: play-guest-sound
---

The mixer follows guest time. Local playback requires a configured sink.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Guest session](../systems/esp386dx/containers/p4-firmware/components/p4-guest.md "p4-guest") | [Guest sound mixer](../systems/esp386dx/containers/p4-firmware/components/guest-audio.md "guest-audio") | Claim a due block and mix emulated audio, including active CD audio when enabled. |
| [Guest session](../systems/esp386dx/containers/p4-firmware/components/p4-guest.md "p4-guest") | [Remote desktop](../systems/esp386dx/containers/p4-firmware/components/remote-console.md "remote-console") | Publish stereo samples for remote listeners. |
| [Guest session](../systems/esp386dx/containers/p4-firmware/components/p4-guest.md "p4-guest") | [Audio output](../systems/esp386dx/containers/p4-firmware/components/p4-sound.md "p4-sound") | Queue the same block for I2S output through the codec. |
