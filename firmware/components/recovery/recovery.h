#pragma once

#include "framebuffer.h"
#include "service.h"

const ServiceSystem* recovery_system(Framebuffer* framebuffer, bool safe,
									 const char* failure);
