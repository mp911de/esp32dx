#pragma once

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#ifdef CONFIG_ESP386_DISPLAY_ALTERNATE_PANEL
#include "alternate/panel-modes.h"
#else
#include "panel-modes.h"
#endif
