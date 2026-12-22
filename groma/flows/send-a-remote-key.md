---
type: Groma Flow
title: Send a remote key
groma:
  id: send-a-remote-key
---

A browser key event crosses the service boundary and waits for the guest loop.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Operator](../actors/operator.md "operator") | [Console views](../systems/esp386dx/containers/service-browser/components/web-panel.md "web-panel") | Focus the remote console and press a key. |
| [Console views](../systems/esp386dx/containers/service-browser/components/web-panel.md "web-panel") | [Service interface](../systems/esp386dx/containers/p4-firmware/components/http-service.md "http-service") | Send the input event over the control socket. |
| [Service interface](../systems/esp386dx/containers/p4-firmware/components/http-service.md "http-service") | [Remote desktop](../systems/esp386dx/containers/p4-firmware/components/remote-console.md "remote-console") | Route the event to the input handler. |
| [Remote desktop](../systems/esp386dx/containers/p4-firmware/components/remote-console.md "remote-console") | [Guest session](../systems/esp386dx/containers/p4-firmware/components/p4-guest.md "p4-guest") | Merge key state and enqueue the event through the guest callback. |
| [Guest session](../systems/esp386dx/containers/p4-firmware/components/p4-guest.md "p4-guest") | [PC input](../systems/esp386dx/containers/p4-firmware/components/guest-input.md "guest-input") | Deliver the queued key to the emulated keyboard. |
