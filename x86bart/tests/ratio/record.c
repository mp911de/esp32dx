#include "aot_gen.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int active;
static FILE *out[5];
static u32 rng[5], samples[5], calls, period, words[1 << 21], used;
void hit(u32 v) {
  assert(used < 2097147);
  words[used++] = v;
}
static void state(AotState *s, u32 *w) {
  _Static_assert(__builtin_offsetof(AotState, rs) == 120 &&
                     __builtin_offsetof(AotState, extra) -
                             __builtin_offsetof(AotState, vm) ==
                         20,
                 "replay state layout");
  memcpy(w, s, 124);
  w[31] = *s->irq;
  w[32] = s->idt0;
  w[33] = s->flags_mask;
  memcpy(w + 34, &s->vm, 24);
}
static void done(void) {
  for (int i = 0; i < 5; i++) {
    fprintf(stderr, "SEED%d TRACE calls %u samples %u\n", i, calls, samples[i]);
    if (fclose(out[i]))
      abort();
  }
}
static u32 emu_call(u32 f, AotFn *native, AotState *s, u32 label) {
  if (!calls) {
    for (int i = 0; i < 5; i++) {
      char name[16];
      sprintf(name, "trace%d", i);
      out[i] = fopen(name, "ab");
      assert(out[i]);
      rng[i] = 1234567 + 65537 * i;
    }
    period = atoi(getenv("EVERY"));
    atexit(done);
  }
  calls++;
  for (int i = 0; i < 5; i++) {
    u32 v = rng[i];
    v ^= v << 13;
    v ^= v >> 17;
    v ^= v << 5;
    rng[i] = v;
    if (!(v % period))
      active |= 1 << i;
  }
  u32 h[84] = {f, label};
  if (active)
    state(s, h + 4);
  u32 ret = native(s, label);
  if (active) {
    state(s, h + 44);
    h[2] = ret;
    h[3] = used;
    for (int i = 0; i < 5; i++)
      if (active & (1 << i)) {
        samples[i]++;
        if (fwrite(h, 4, 84, out[i]) != 84)
          abort();
        if (fwrite(words, 4, used, out[i]) != used)
          abort();
      }
    active = used = 0;
  }
  return ret;
}
