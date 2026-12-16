#pragma once

#ifdef TRACE_ENABLED
void marks_attach(void);
#else
static inline void marks_attach(void) {}
#endif
