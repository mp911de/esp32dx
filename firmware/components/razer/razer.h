#pragma once

#include "razer-report.h"

typedef void RazerPaint(void* context, RazerColour leds[RAZER_LEDS]);

bool razer_start(RazerPaint* paint, void* context);
