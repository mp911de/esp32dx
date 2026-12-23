#pragma once

#include "framebuffer.h"
#include "problem.h"

void failure_show(Framebuffer* framebuffer, Problem* problem);
void failure_memory(Problem* problem, size_t requested, size_t largest);
void failure_startup(Problem* problem, const char* stage);
void failure_cpu(Framebuffer* framebuffer, uint32_t cs, uint32_t ip);
void failure_storage(Framebuffer* framebuffer, const char* disk);
void failure_disk(Framebuffer* framebuffer, const char* reason);
bool failure_previous_boot(Problem* problem);
const void* failure_crash_dump(size_t* size);
