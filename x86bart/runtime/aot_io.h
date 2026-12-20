typedef struct { u32 addr, value, kind; } AotEvent;
static AotEvent *aot_events;
static size_t aot_count, aot_capacity, aot_pos;
static bool aot_replay;
static __typeof__(((CPUI386 *)0)->cb) aot_callbacks;

static u32 aot_event(u32 addr, u32 value, u32 kind)
{
	if (aot_replay) {
		if (aot_pos == aot_count) aot_lost("extra reference I/O");
		AotEvent e = aot_events[aot_pos++];
		if (addr != e.addr || kind != e.kind || ((kind & 1) && value != e.value))
			aot_lost("ordered I/O differs");
		return e.value;
	}
	if (aot_count == aot_capacity) {
		aot_capacity = aot_capacity ? aot_capacity * 2 : 64;
		aot_events = (realloc)(aot_events, aot_capacity * sizeof(*aot_events));
		if (!aot_events) aot_lost("I/O log allocation");
	}
	aot_events[aot_count++] = (AotEvent){addr, value, kind};
	return value;
}

#define AOT_IO(bus, addr, tag, bits) \
static u##bits replay_##bus##_read##bits(void *ctx, addr a) { \
	u32 v = aot_replay ? 0 : aot_callbacks.bus##_read##bits(ctx, a); \
	return aot_event(a, v, tag + bits); \
} \
static void replay_##bus##_write##bits(void *ctx, addr a, u##bits v) { \
	aot_event(a, v, tag + bits + 1); \
	if (!aot_replay) aot_callbacks.bus##_write##bits(ctx, a, v); \
}
AOT_IO(io, int, 0, 8)
AOT_IO(io, int, 0, 16)
AOT_IO(io, int, 0, 32)
AOT_IO(iomem, uword, 64, 8)
AOT_IO(iomem, uword, 64, 16)
AOT_IO(iomem, uword, 64, 32)
#undef AOT_IO

static void aot_record_io(CPUI386 *cpu)
{
	aot_callbacks = cpu->cb;
	aot_replay = false;
	aot_count = aot_pos = 0;
#define WRAP(fn) if (cpu->cb.fn) cpu->cb.fn = replay_##fn
	WRAP(io_read8); WRAP(io_read16); WRAP(io_read32);
	WRAP(io_write8); WRAP(io_write16); WRAP(io_write32);
	WRAP(iomem_read8); WRAP(iomem_read16); WRAP(iomem_read32);
	WRAP(iomem_write8); WRAP(iomem_write16); WRAP(iomem_write32);
#undef WRAP
	cpu->cb.io_read_string = NULL;
	cpu->cb.io_write_string = NULL;
	cpu->cb.iomem_write_string = NULL;
	cpu->cb.iomem_fill = NULL;
}
