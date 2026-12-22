---
type: C4 Component
title: Chat window
status: stable
groma:
  id: chat-ui
  parent: win16-client
  code:
    - scanner: c
      file: claude-win311/talk.c
    - scanner: c
      file: claude-win311/chat.c
    - scanner: c
      file: claude-win311/chat.h
    - scanner: c
      file: claude-win311/store.c
    - scanner: c
      file: claude-win311/talk.h
    - scanner: c
      file: claude-win311/session.h
    - scanner: c
      file: claude-win311/session.c
    - scanner: c
      file: claude-win311/claude.c
    - scanner: c
      file: claude-win311/claude.h
    - scanner: c
      file: claude-win311/store.h
description: Manages conversations, settings and local history.
---

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [claude-win311/claude.c](../../../../../../claude-win311/claude.c) | [claude-win311/gateway.c](../../../../../../claude-win311/gateway.c) | Starts request | Winsock |
| [claude-win311/claude.c](../../../../../../claude-win311/claude.c) | [Open Watcom](../../../../../externals/open-watcom.md "open-watcom") | Compiles Win16 program | compile.cmake |
