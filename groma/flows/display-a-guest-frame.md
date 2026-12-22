---
type: Groma Flow
title: Display a guest frame
groma:
  id: display-a-guest-frame
---

The producer and display task share a framebuffer. The display reads it on its own schedule.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Guest session](../systems/esp386dx/containers/p4-firmware/components/p4-guest.md "p4-guest") | [VGA presentation](../systems/esp386dx/containers/p4-firmware/components/guest-video.md "guest-video") | Request a redraw from the guest loop. |
| [VGA presentation](../systems/esp386dx/containers/p4-firmware/components/guest-video.md "guest-video") | [VGA controller](../systems/esp386dx/containers/p4-firmware/components/vga-controller.md "vga-controller") | Refresh VGA pixels when a redraw is due. |
| [VGA presentation](../systems/esp386dx/containers/p4-firmware/components/guest-video.md "guest-video") | [Shared framebuffer](../systems/esp386dx/containers/p4-firmware/components/p4-framebuffer.md "p4-framebuffer") | Publish the frame. |
| [Display output](../systems/esp386dx/containers/p4-firmware/components/p4-display.md "p4-display") | [Shared framebuffer](../systems/esp386dx/containers/p4-firmware/components/p4-framebuffer.md "p4-framebuffer") | Read the pixels, apply the display transform and submit the bitmap. |
