#pragma once

#include "service.h"
#include "text-screen.h"

typedef struct {
	TextScreen screen;
	char chunk[4096];
} TextStream;

bool stream_text(TextStream* stream, ServiceTextSink send, void* context);
