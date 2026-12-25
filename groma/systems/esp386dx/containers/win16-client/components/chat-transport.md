---
type: C4 Component
title: Gateway client
status: stable
groma:
  id: chat-transport
  parent: win16-client
  code:
    - scanner: c
      file: claude-win311/gateway.c
    - scanner: c
      file: claude-win311/gateway.h
    - scanner: c
      file: claude-win311/http.h
    - scanner: c
      file: claude-win311/http.c
description: Sends chat requests using the Guest network stack.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [claude-win311/http.c](../../../../../../claude-win311/http.c) | [ai-gateway/src/main/java/com/example/ai_gateway/ChatCompletionsController.java](../../../../../../ai-gateway/src/main/java/com/example/ai_gateway/ChatCompletionsController.java) | Posts messages | HTTP |
