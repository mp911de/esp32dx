---
type: C4 Component
title: Chat endpoint
status: stable
groma:
  id: chat-api
  parent: ai-gateway
  code:
    - scanner: java
      file: ai-gateway/src/main/java/com/example/ai_gateway/ChatCompletionsController.java
    - scanner: java
      file: ai-gateway/src/main/java/com/example/ai_gateway/AiGatewayApplication.java
      symbol: AiGatewayApplication
description: Converts client messages to model requests and returns completions.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [ai-gateway/src/main/java/com/example/ai_gateway/ChatCompletionsController.java](../../../../../../ai-gateway/src/main/java/com/example/ai_gateway/ChatCompletionsController.java) | [Ollama](../../../../../externals/ollama.md "ollama") | Requests completion | Spring AI default |
