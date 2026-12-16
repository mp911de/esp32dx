#pragma once

typedef enum {
	TRACE_START = 1,
	TRACE_AUDIO_CLOCK_ON = 2,
	TRACE_CODEC_WRITE = 3,
	TRACE_DRAW_BEGIN = 4,
	TRACE_DRAW_END = 5,
	TRACE_SPEAKER = 6,
	TRACE_SOUND_FILL = 7,
	TRACE_MARK = 8,
} TraceEvent;

#ifdef TRACE_ENABLED
void trace_start(void);
void trace_send(TraceEvent event, unsigned value);
#else
static inline void trace_start(void) {}
static inline void trace_send(TraceEvent event, unsigned value) {
	(void)event;
	(void)value;
}
#endif
