#pragma once

#include "guest.h"
#include "service.h"

bool guest_point(void* context, uint16_t x, uint16_t y);
const ServiceSystem* guest_service_start(const GuestConfig* config);
