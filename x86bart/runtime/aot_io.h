typedef struct { u32 addr, value, kind; bool intr; } AotEvent;
static AotEvent *aot_events;
static size_t aot_event_count, aot_capacity, aot_pos;
static enum { AOT_IO_DIRECT, AOT_IO_RECORDING, AOT_IO_REPLAYING } aot_io_mode;
static __typeof__(((CPUI386 *)0)->cb) aot_callbacks;

static u32 aot_record_or_replay_event(u32 addr, u32 value, u32 kind)
{
	if (aot_io_mode == AOT_IO_REPLAYING) {
		if (aot_pos == aot_event_count) aot_replay_abort("extra reference I/O");
		AotEvent e = aot_events[aot_pos++];
		if (addr != e.addr || kind != e.kind || ((kind & 1) && value != e.value))
			aot_replay_abort("ordered I/O differs");
		aot_cpu->intr |= e.intr;
		return e.value;
	}
	if (aot_event_count == aot_capacity) {
		aot_capacity = aot_capacity ? aot_capacity * 2 : 64;
		aot_events = (realloc)(aot_events, aot_capacity * sizeof(*aot_events));
		if (!aot_events) aot_replay_abort("I/O log allocation");
	}
	aot_events[aot_event_count++] = (AotEvent){addr, value, kind, aot_cpu->intr};
	return value;
}

#define AOT_IO(bus, addr, tag, bits) \
static u##bits traced_##bus##_read##bits(void *ctx, addr a) { \
	u32 v = aot_io_mode == AOT_IO_REPLAYING ? 0 : aot_callbacks.bus##_read##bits(ctx, a); \
	return aot_record_or_replay_event(a, v, tag + bits); \
} \
static void traced_##bus##_write##bits(void *ctx, addr a, u##bits v) { \
	if (aot_io_mode == AOT_IO_RECORDING) aot_callbacks.bus##_write##bits(ctx, a, v); \
	aot_record_or_replay_event(a, v, tag + bits + 1); \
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
	aot_io_mode = AOT_IO_RECORDING;
	aot_event_count = aot_pos = 0;
#define WRAP(fn) if (cpu->cb.fn) cpu->cb.fn = traced_##fn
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

static void aot_replay_io(void)
{
	aot_io_mode = AOT_IO_REPLAYING;
}

static void aot_finish_replay_io(CPUI386 *cpu)
{
	if (aot_pos != aot_event_count) aot_replay_abort("extra translated I/O");
	cpu->cb = aot_callbacks;
	aot_io_mode = AOT_IO_DIRECT;
}
