---
type: Groma Flow
title: Upload a disk image
groma:
  id: upload-a-disk-image
---

edx storage upload sends a file to the card. Selecting an active disk is a separate operation.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Operator](../actors/operator.md "operator") | [Commands and setup](../systems/esp386dx/containers/edx-cli/components/edx-commands.md "edx-commands") | Choose the service target, local image and remote destination. |
| [Commands and setup](../systems/esp386dx/containers/edx-cli/components/edx-commands.md "edx-commands") | [Media operations](../systems/esp386dx/containers/edx-cli/components/edx-media.md "edx-media") | Resolve the destination against the requested storage scope. |
| [Commands and setup](../systems/esp386dx/containers/edx-cli/components/edx-commands.md "edx-commands") | [Service client](../systems/esp386dx/containers/edx-cli/components/edx-service.md "edx-service") | Pass the file and overwrite policy to Client.upload. |
| [Service client](../systems/esp386dx/containers/edx-cli/components/edx-service.md "edx-service") | [Service interface](../systems/esp386dx/containers/p4-firmware/components/http-service.md "http-service") | Send the HTTP request to the selected host. |
| [Service interface](../systems/esp386dx/containers/p4-firmware/components/http-service.md "http-service") | [Media transfers](../systems/esp386dx/containers/p4-firmware/components/http-files.md "http-files") | Dispatch to the registered file handler. |
| [Media transfers](../systems/esp386dx/containers/p4-firmware/components/http-files.md "http-files") | [SD storage](../systems/esp386dx/containers/p4-firmware/components/p4-storage.md "p4-storage") | Reserve the destination and stage incoming data on SD. |
