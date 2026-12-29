#include "rv32.h"

enum { PRIMARY_GUEST = 0x48000000, PRIMARY_CALLS = 0x50000000, PRIMARY_BYTES = 0x110000 };
static u32 primary_state[16384];

static u32 (*const primary_repeat)(AotState *, u32) = aot_repeat;
static u32 (*const primary_system[])(AotState *, u32) = { aot_set_flags, aot_interrupt };
static u32 (*const primary_protected)(AotState *, u32, u32, u32) = aot_system;
static u64 (*const primary_port_read)(AotState *, u32, u32) = aot_port_read;
static u32 (*const primary_port_write)(AotState *, u32, u32, u32) = aot_port_write;
static void primary_enter(AotState *s) { memcpy(s, primary_state, AOT_AT_MEM); }
static void primary_leave(const AotState *s) { memcpy(primary_state, s, AOT_AT_MEM); }
static bool primary_call(BartRv *m, u32 pc) {
    AotState *s = m->context;
    enum {
#include "abi.h"
        , SLOTS };
    const u32 slot = pc - PRIMARY_CALLS < 4 * SLOTS ? (pc - PRIMARY_CALLS) / 4 : SLOTS;
    u32 *x = m->x, *a = x + 11;
    if (slot <= aot_modify32) {
        const u64 got = slot <= aot_read32 ? aot_read(s, a[0], 1 << (slot - aot_read8)) : aot_modify(s, a[0], 1 << (slot - aot_modify8));
        x[10] = (u32)got;
        x[11] = got >> 32;
        return true;
    }
    if (slot <= aot_write32) {
        x[10] = aot_write(s, a[0], 1 << (slot - aot_write8), slot == aot_write8 ? a[1] & 0xff : slot == aot_write16 ? a[1] & 0xffff : a[1]);
        return true;
    }
    primary_enter(s);
    if (slot == aot_port_read) {
        const u64 got = primary_port_read(s, a[0], a[1]);
        x[10] = (u32)got;
        x[11] = got >> 32;
        return true;
    }
    if (slot == aot_port_write) {
        x[10] = primary_port_write(s, a[0], a[1], a[2]);
        return true;
    }
    if (slot > aot_system) return false;
    x[10] = slot == aot_system ? primary_protected(s, a[0], a[1], a[2]) : slot == aot_repeat ? primary_repeat(s, a[0]) : primary_system[slot - aot_set_flags](s, a[0]);
    primary_leave(s);
    return true;
}

