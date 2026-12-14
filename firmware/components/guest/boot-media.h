#pragma once

#include "preboot.h"

enum { GUEST_PATH = 384 };

const char* guest_relative_media(const char* media_root, const char* path);
void guest_record_cdrom(const char* media_root, const char* path);
bool guest_image_path(const char* media_root, char* resolved, const char* name);
bool guest_active_image(const char* media_root, char* disk);
void guest_choose_image(const char* media_root, PrebootSetup* truth);
const char* guest_recorded_disc(const char* media_root, char* inserted);
bool guest_image_named(const char* name);
void guest_describe_card(PrebootSetup* truth, char* text, size_t capacity);
