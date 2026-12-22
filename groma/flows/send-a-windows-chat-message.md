---
type: Groma Flow
title: Send a Windows chat message
groma:
  id: send-a-windows-chat-message
---

The Win16 client addresses the configured gateway. The gateway defaults to Ollama.

## Steps

| From | To | Action |
| --- | --- | --- |
| [Operator](../actors/operator.md "operator") | [Chat window](../systems/esp386dx/containers/win16-client/components/chat-ui.md "chat-ui") | Submit a message in Windows. |
| [Chat window](../systems/esp386dx/containers/win16-client/components/chat-ui.md "chat-ui") | [Gateway client](../systems/esp386dx/containers/win16-client/components/chat-transport.md "chat-transport") | Start an asynchronous gateway request. |
| [Gateway client](../systems/esp386dx/containers/win16-client/components/chat-transport.md "chat-transport") | [Chat endpoint](../systems/esp386dx/containers/ai-gateway/components/chat-api.md "chat-api") | Send the conversation to the HTTP endpoint. |
| [Chat endpoint](../systems/esp386dx/containers/ai-gateway/components/chat-api.md "chat-api") | [Ollama](../externals/ollama.md "ollama") | Request the completion from the default model provider. |
