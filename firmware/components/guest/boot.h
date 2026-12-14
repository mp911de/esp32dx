#pragma once

#include "guest.h"

bool boot_init(const GuestConfig* config);
void boot_discard(void);
void boot_prepare(const GuestConfig* config);
void boot_refresh_task(void* unused);
void boot_apply_setup(void);
void boot_show(bool reset);
bool boot_visible(void);
void boot_key(int code);
void boot_tick(void);
void boot_draw(void);
