#pragma once

typedef enum {
	TRACE_START = 1,
	TRACE_BIOS_START = 2,
	TRACE_MARK = 3,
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
