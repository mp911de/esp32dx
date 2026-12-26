#ifndef LE_FULL_CALL_H
#define LE_FULL_CALL_H
#include "le-frame.h"
struct LeFull;
typedef struct {
    LeFrame guest;
    u8 *held;
    u32 writes;
    struct { u8 *at; u32 value, size; } log[12];
} LeCall;
static bool lef_on, lef_check;
static struct {
    bool pending;
    u32 ip;
    long cycle;
    LeCall call;
    struct LeFull *owner;
} lef_expect;
static int lef_step(CPUI386 *, u32, const u8 *, LeCall *, struct LeFull **);
static void lef_commit(CPUI386 *, const LeCall *);
static void lef_count(struct LeFull *, bool);
static void lef_compare(CPUI386 *, u32, long);
static void lef_skip(void);
static bool lef_string(CPUI386 *, LeCall *, int *, int);
static bool lef_interrupt(CPUI386 *, u32, u32, u8);
#endif
