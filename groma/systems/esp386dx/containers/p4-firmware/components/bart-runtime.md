---
type: C4 Component
title: Translation dispatch
status: stable
groma:
  id: bart-runtime
  parent: p4-firmware
  code:
    - scanner: c
      file: x86bart/runtime/aot_undef.h
    - scanner: c
      file: x86bart/runtime/aot_gen.h
    - scanner: c
      file: x86bart/runtime/aot_run.h
    - scanner: c
      file: x86bart/runtime/aot_io.h
    - scanner: c
      file: x86bart/runtime/aot_rt.c
    - scanner: c
      file: x86bart/runtime/aot_verify.h
    - scanner: c
      file: x86bart/runtime/kernel-gen.h
description: Checks guest code and dispatches eligible translations with interpreter fallback.
---

The integration applies x86bart/modules/runtime.diff to a copy of aot_run.h. That patch includes catalog.h, where the loader binding functions live. The normal P4 image has no such integration.

## Relationships

| Source | Target | Description | Technology |
| --- | --- | --- | --- |
| [x86bart/runtime/aot_run.h](../../../../../../x86bart/runtime/aot_run.h) | [Tiny386 CPU](tiny386-cpu.md "tiny386-cpu") | Falls back on miss | x86 |
