typedef struct {
	u16 ordinal, last, pos[3], width;
	u32 entry;
	u8 key[48];
} NeBundleSegment;
typedef struct {
	u32 magic, generation, count, bytes;
	u8 source[32];
	u16 image_segments;
	u8 name_size, name[13];
} NeBundleHeader;
_Static_assert(sizeof(NeBundleSegment) == 64 && sizeof(NeBundleHeader) == 64,
			   "NE bundle layout");
typedef struct NeBundle {
	struct NeBundle* next;
	char path[96];
	NeBundleHeader head;
	u8* payload;
	u32 used;
	u16 owner_selector, sibling;
	unsigned long long retired;
	bool rejected;
	NeBundleSegment rows[];
} NeBundle;
typedef struct {
	NeBundle* owner;
	unsigned row;
	bool needs_owner;
	NeCached map;
} NeBundleCache;
static NeBundle* ne_bundles;
static unsigned bundle_loads;
static NeBundle *bundle_active, *bundle_pending;
static Candidate bundle_request;
static void bart_drop(void);
#ifdef BUILD_ESP32
extern void* bart_bundle_load(const char*, size_t*);
#endif
static void bundle_release(void) {
	if (!bundle_active) {
		return;
	}
#ifdef BUILD_ESP32
	size_t n;
	bart_load(NULL, &n);
#else
	free(bundle_active->payload);
#endif
	bundle_active->payload = NULL;
	bundle_active = NULL;
}
static NeBundleCache* bundle_cache;
enum { BUNDLE_CACHE_SLOTS = 32 };

static void bundle_report(void) {
	for (NeBundle* b = ne_bundles; b; b = b->next) {
		if (b->retired) {
			printf("BART NE owner=%s generation=%u segments=%u retired=%llu\n",
				   b->path, b->head.generation, b->used, b->retired);
		}
	}
}
static void bundle_clear(void) {
	while (ne_bundles) {
		NeBundle* next = ne_bundles->next;

		bart_free(ne_bundles);
		ne_bundles = next;
	}
	bundle_pending = NULL;
	bundle_loads = 0;
	bart_free(bundle_cache);
	bundle_cache = NULL;
}

#include "ne-owner.h"
static bool bundle_head(const NeBundleHeader* h, size_t size) {
	return (h->magic == 0x32454e42 ||
			(h->magic == 0x33454e42 && h->name_size && h->name_size <= 13 &&
			 h->image_segments)) &&
		   h->generation && h->count && h->count <= BART_CATALOG_LIMIT &&
		   size <= 3u << 20 && h->bytes == size &&
		   size >= sizeof(*h) + h->count * sizeof(NeBundleSegment) + 4;
}
static bool bundle_rows(const NeBundleHeader* h, const NeBundleSegment* rows) {
	size_t dir_bytes = h->count * sizeof(*rows);
	bool ok = true, has_strong = false;
	for (unsigned i = 0; i < h->count && ok; i++) {
		const NeBundleSegment* r = &rows[i];
		unsigned width = r->width ? r->width : 16;
		has_strong |= !r->width;
		ok = (!r->width || (h->magic == 0x33454e42 &&
							(width == 8 || width == 4 || width == 2))) &&
			 (h->magic != 0x33454e42 || r->ordinal <= h->image_segments) &&
			 r->ordinal && (!i || r->ordinal > rows[i - 1].ordinal) &&
			 !(r->entry & 3) &&
			 r->entry - 0x4a000000u >= sizeof(*h) + dir_bytes &&
			 r->entry - 0x4a000000u <= h->bytes - 4;
		for (unsigned j = 0; j < 3; j++) {
			ok &= r->pos[j] + width - 1 <= r->last;
			if (r->width && j) {
				ok &= r->pos[j - 1] + width <= r->pos[j];
			}
		}
	}
	return ok && has_strong;
}
#ifdef BUILD_ESP32
int bart_bundle_bind(void* payload, size_t size);
int bart_bundle_bind(void* payload, size_t size) {
	const NeBundleHeader* h = payload;
	return size >= sizeof(*h) && bundle_head(h, size) &&
				   bundle_rows(h, (const NeBundleSegment*)(h + 1))
			   ? 0
			   : -1;
}
#endif
static bool bundle_read(FILE* f, const char* path, unsigned left) {
	u32 outer[4];
	NeBundleHeader h;
	if (fread(outer, sizeof(outer), 1, f) != 1 || outer[0] != 0x54524142 ||
		outer[1] != 0x70001 || outer[3] != 0x4a000000 || outer[2] > 3u << 20 ||
		fseek(f, 80, SEEK_SET) || fread(&h, sizeof(h), 1, f) != 1 ||
		h.count > left || !bundle_head(&h, outer[2])) {
		return false;
	}
	size_t dir_bytes = h.count * sizeof(NeBundleSegment);
	size_t size = sizeof(NeBundle) + dir_bytes + (h.count + 7) / 8;
	NeBundle* b = bart_resize(NULL, size);
	if (!b) {
		return false;
	}
	memset(b, 0, size);
	bool ok = fread(b->rows, 1, dir_bytes, f) == dir_bytes &&
			  !fseek(f, 0, SEEK_END) && ftell(f) == (long)h.bytes + 80;
	ok = ok && bundle_rows(&h, b->rows);
	if (!ok) {
		bart_free(b);
		return false;
	}
	strcpy(b->path, path);
	b->head = h;
	if (!bundle_cache) {
		bundle_cache =
			bart_resize(NULL, BUNDLE_CACHE_SLOTS * sizeof(*bundle_cache));
		if (!bundle_cache) {
			bart_free(b);
			return false;
		}
		memset(bundle_cache, 0, BUNDLE_CACHE_SLOTS * sizeof(*bundle_cache));
	}
	b->next = ne_bundles;
	ne_bundles = b;
	return true;
}
static void bundle_discover(const char* name, unsigned* left) {
	char path[sizeof(ne_bundles->path)];
	if (snprintf(path, sizeof(path), BART_DIR "/%s", name) >=
		(int)sizeof(path)) {
		return;
	}
	FILE* f = fopen(path, "rb");
	if (f) {
		if (bundle_read(f, path, *left)) {
			*left -= ne_bundles->head.count;
		} else {
			printf("BART rejected %s\n", path);
		}
		fclose(f);
	}
}
enum {
	BUNDLE_RAM = 0x30000000,
	BUNDLE_PC = 8,
	BUNDLE_STEPS = 28,
	BUNDLE_MEM = 34,
	BUNDLE_FETCH = 168
};
static bool bundle_activate(NeBundle* b, u32 cycle) {
	bart_drop();
#ifdef BUILD_ESP32
	size_t bytes;
	u8* data = bart_bundle_load(b->path, &bytes);
	bool ok = data && bytes == b->head.bytes &&
			  !memcmp(data, &b->head, sizeof(b->head)) &&
			  !memcmp(data + sizeof(b->head), b->rows,
					  b->head.count * sizeof(*b->rows));
	if (!ok && data) {
		bart_load(NULL, &bytes);
	}
#else
	FILE *f = fopen(b->path, "rb"), *snapshot = NULL;
	u8 envelope[80], *data = malloc(b->head.bytes);
	bool ok = f && data && fread(envelope, 1, 80, f) == 80 &&
			  fread(data, 1, b->head.bytes, f) == b->head.bytes &&
			  fgetc(f) == EOF && !ferror(f) &&
			  !memcmp(data, &b->head, sizeof(b->head)) &&
			  !memcmp(data + sizeof(b->head), b->rows,
					  b->head.count * sizeof(*b->rows));
	if (f) {
		fclose(f);
	}
	if (ok) {
		snapshot = tmpfile();
		ok = snapshot && fwrite(envelope, 1, 80, snapshot) == 80 &&
			 fwrite(data, 1, b->head.bytes, snapshot) == b->head.bytes &&
			 !fseek(snapshot, 0, SEEK_SET) && bart_le_auth_kind(snapshot, "7");
	}
	if (snapshot) {
		fclose(snapshot);
	}
	if (!ok) {
		free(data);
	}
#endif
	if (!ok) {
		b->rejected = true;
		printf("BART rejected %s\n", b->path);
		return false;
	}
	b->payload = data;
	bundle_active = b;
	ne_recent = true;
	ne_load_cycle = cycle;
	printf("BART NE loaded %s generation=%u segments=%u loads=%u resident=%u\n",
		   b->path, b->head.generation, b->head.count, ++bundle_loads,
		   b->head.bytes);
	return true;
}
static bool bundle_witness(CPUI386* cpu, NeBundle* b, const NeBundleSegment* r,
						   u32 ip, const u8* fetched, u32 n) {
	BartHint hint = {0};
	u8* h = (u8*)&hint;
	memcpy(h + 68, r->pos, sizeof(r->pos));
	memcpy(h + 74, r->key, sizeof(r->key));
	memcpy(h + 122, &r->last, sizeof(r->last));
	hint.segs[52] = BART_WIN16;
	if (!r->width) {
		return bart_ne_probe(cpu, &hint, ip, fetched, n);
	}
	return cpu->seg[SEG_CS].limit >= r->last &&
		   cpu->seg[SEG_CS].limit - r->last < 256 &&
		   bart_ne_probe_width(cpu, &hint, ip, fetched, n, 2, r->width) &&
		   bundle_owned(cpu, b, r);
}
static bool bundle_find(CPUI386* cpu, NeBundleCache* cache, u32 ip,
						const u8* fetched, u32 n, bool owned) {
	NeBundle* selected = NULL;
	unsigned row = 0;
	for (NeBundle* b = ne_bundles; b; b = b->next) {
		if (b->rejected) {
			continue;
		}
		for (unsigned i = 0; i < b->head.count; i++) {
			NeBundleSegment* r = &b->rows[i];
			if (!bundle_witness(cpu, b, r, ip, fetched, n) ||
				(owned && !r->width && !bundle_owned(cpu, b, r))) {
				continue;
			}
			if (selected) {
				if (selected->rows[row].ordinal != r->ordinal ||
					memcmp(selected->head.source, b->head.source,
						   sizeof(b->head.source))) {
					return false;
				}
				if (selected->head.generation >= b->head.generation) {
					continue;
				}
			}
			selected = b;
			row = i;
		}
	}
	cache->owner = selected;
	cache->row = row;
	cache->needs_owner = owned;
	return true;
}
static int bundle_step(CPUI386* cpu, u32 ip, const u8* fetched, u32 n) {
	const struct I386Segment* cs = &cpu->seg[SEG_CS];
	if (!ne_bundles || !bundle_cache || !cpu->code16 || cpu->cpl != 3 ||
		(cs->sel & 7) != 7) {
		return false;
	}
	u32 cycle = cpu->cycle;
	NeBundleCache* cache = &bundle_cache[(cs->sel >> 3) % BUNDLE_CACHE_SLOTS];
	NeCached* m = &cache->map;
	if (m->valid && m->selector == cs->sel && m->base == cs->base &&
		m->cr3 == cpu->cr3 && m->limit == cs->limit) {
		if (cache->owner && !cache->owner->rejected &&
			bundle_witness(cpu, cache->owner, &cache->owner->rows[cache->row],
						   ip, fetched, n) &&
			(!cache->needs_owner || cache->owner->rows[cache->row].width ||
			 bundle_owned(cpu, cache->owner,
						  &cache->owner->rows[cache->row]))) {
			goto selected;
		}
		if ((s32)(cycle - m->until) < 0) {
			return false;
		}
	}
	*m = (NeCached){cs->base, cpu->cr3, cs->limit, cycle + NE_REPROBE_CYCLES,
					0,        cs->sel,  true};
	cache->owner = NULL;
	if (!bundle_find(cpu, cache, ip, fetched, n, false) &&
		!bundle_find(cpu, cache, ip, fetched, n, true)) {
		return false;
	}
	if (!cache->owner) {
		return false;
	}
selected:;
	NeBundle* b = cache->owner;
	if (b != bundle_active) {
		if (bart_is_full(bart_active) && cycle - bart_full_last_cycle < NE_RESIDENCY_CYCLES) return 0;
		if ((bart_tried_handoff && bart_handoff_cycle == cycle) ||
			((bundle_active || bart) && ne_recent &&
			 (u32)(cycle - ne_load_cycle) < NE_RESIDENCY_CYCLES)) {
			return 0;
		}
		bundle_pending = b;
		handoff = &bundle_request;
		return 2;
	}
	const NeBundleSegment* r = &b->rows[cache->row];
	u32 result[8];
#ifdef BUILD_ESP32
	AotState frame = {.eip = ip, .steps = 1, .mem = (u8*)fetched};
	for (unsigned i = 0; i < 8; i++) {
		frame.r[i] = cpu->gprx[i].r32;
	}
	if (((AotFn*)(uintptr_t)r->entry)(&frame, 0x4e45) != AOT_LEAVE ||
		frame.steps || frame.eip != ip + n) {
		return 0;
	}
	memcpy(result, frame.r, sizeof(result));
#else
	u32 regs[32] = {0}, frame[96] = {0};
	for (unsigned i = 0; i < 8; i++) {
		frame[i] = cpu->gprx[i].r32;
	}
	frame[BUNDLE_PC] = ip;
	frame[BUNDLE_STEPS] = 1;
	frame[BUNDLE_MEM] = BUNDLE_RAM + BUNDLE_FETCH;
	memcpy((u8*)frame + BUNDLE_FETCH, fetched, n);
	regs[1] = 0xdead0000;
	regs[2] = BUNDLE_RAM + sizeof(frame);
	regs[10] = BUNDLE_RAM;
	regs[11] = 0x4e45;
	if (!bart_rv_call(b->payload, b->head.bytes, r->entry, regs, (u8*)frame,
					  sizeof(frame)) ||
		regs[10] != AOT_LEAVE || frame[BUNDLE_STEPS] ||
		frame[BUNDLE_PC] != ip + n) {
		return false;
	}
	memcpy(result, frame, sizeof(result));
#endif
	u8* seen = (u8*)(b->rows + b->head.count) + cache->row / 8;
	unsigned bit = 1u << (cache->row % 8);
	if (!(*seen & bit)) {
		*seen |= bit;
		b->used++;
	}
	b->retired++;
	for (unsigned i = 0; i < 8; i++) {
		cpu->gprx[i].r32 = result[i];
	}
	return true;
}
