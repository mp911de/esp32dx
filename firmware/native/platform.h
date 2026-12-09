#ifndef ESP386DX_NATIVE_PLATFORM_H
#define ESP386DX_NATIVE_PLATFORM_H

#include <stdint.h>
#include <time.h>

enum { GUEST_STEP_US = 1024 };

uint64_t guest_time_us(void);
void guest_clock_step(void);
time_t native_time(time_t* result);
int native_clock_gettime(clockid_t clock_id, struct timespec* result);

#endif
