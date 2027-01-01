#include "bart_stats.h"
#include <stdarg.h>
#include <stdio.h>

typedef unsigned long long Count;

static const char *const keys[BART_EXIT_KINDS] = {
#define X(id, key, text) key,
    BART_EXITS(X)
#undef X
};
static const char *const texts[BART_EXIT_KINDS] = {
#define X(id, key, text) text,
    BART_EXITS(X)
#undef X
};

static size_t add(char *json, size_t capacity, size_t used, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    const int length = vsnprintf(json + (used < capacity ? used : capacity), used < capacity ? capacity - used : 0, format, arguments);
    va_end(arguments);
    return length < 0 ? capacity : used + (size_t)length;
}

static const char *key_of(unsigned reason) { return reason < BART_EXIT_KINDS ? keys[reason] : "unknown"; }
static const char *text_of(unsigned reason) { return reason < BART_EXIT_KINDS ? texts[reason] : "Unknown"; }
static const char *owner_of(const BartCopy *c, const BartSite *s) { return s->owner < c->programs ? c->program[s->owner].name : NULL; }
static unsigned share(Count part, Count all) { return all ? (unsigned)(part * 100 / all) : 0; }

size_t bart_stats_json(const BartCopy *c, const char *firmware, char *json, size_t capacity)
{
    size_t used = add(json, capacity, 0,
        "{\"uptime_ms\":%llu,\"since_ms\":%llu,\"clears\":%u,\"firmware\":\"%s\","
        "\"clocks\":{\"translated\":%llu,\"interpreted\":%llu},\"entries\":%llu,"
        "\"interpreter_runs\":{\"inside\":%llu,\"outside\":%llu},"
        "\"code\":{\"changed\":%llu,\"overwritten\":%llu},"
        "\"page_maps\":{\"checked\":%llu,\"refused\":%llu},"
        "\"memory_checks\":%llu,\"page_flips\":%llu,"
        "\"core\":{\"cycles\":%llu,\"instructions\":%llu},"
        "\"left\":{\"deadline\":%llu,\"waiting\":%llu},"
        "\"slow\":{\"page_lookups\":%llu,\"video_calls\":%llu,\"linear_clears\":%llu},"
        "\"loader\":{\"arena_used\":%u,\"arena_bytes\":%u,\"unloads\":%llu,\"read_bytes\":%llu,\"load_us\":%llu},"
        "\"state\":{\"paging\":%s,\"ram_window\":%u,\"store_window\":%u},"
        "\"interrupts\":{\"deepest\":%u,\"irq\":[",
        (Count)c->uptime_ms, (Count)c->since_ms, (unsigned)c->clears, firmware,
        (Count)c->translated, (Count)c->interpreted, (Count)c->entries, (Count)c->inside, (Count)c->outside,
        (Count)c->changed, (Count)c->overwritten, (Count)c->maps, (Count)c->maps_refused, (Count)c->checks, (Count)c->page_flips,
        (Count)c->cycles, (Count)c->retired, (Count)c->deadlines, (Count)c->waits,
        (Count)c->lookups, (Count)c->video, (Count)c->linear_clears,
        (unsigned)c->arena_used, (unsigned)c->arena_size, (Count)c->unloads, (Count)c->read_bytes, (Count)c->load_us,
        c->paging ? "true" : "false", (unsigned)c->ram_window, (unsigned)c->store_window, (unsigned)c->depth);
    for (int i = 0; i < BART_IRQS; i++) used = add(json, capacity, used, "%s%llu", i ? "," : "", (Count)c->irq[i]);
    used = add(json, capacity, used, "]},\"exits\":{\"total\":%llu,\"reasons\":[", (Count)c->exits);
    for (int i = 0; i < BART_EXIT_KINDS; i++)
        used = add(json, capacity, used, "%s{\"reason\":\"%s\",\"count\":%llu,\"clocks\":%llu}", i ? "," : "", keys[i], (Count)c->reason[i], (Count)c->work[i]);
    used = add(json, capacity, used, "]},\"sites\":[");
    for (uint32_t i = 0; i < c->sites && i < BART_TOP; i++) {
        const BartSite *s = &c->site[i];
        const char *owner = owner_of(c, s);
        used = add(json, capacity, used, "%s{\"address\":%u,\"reason\":\"%s\",\"owner\":%s%s%s,\"count\":%u,\"inherited\":%u}", i ? "," : "",
            (unsigned)s->at, key_of(s->reason), owner ? "\"" : "", owner ? owner : "null", owner ? "\"" : "", (unsigned)s->count, (unsigned)s->inherited);
    }
    used = add(json, capacity, used, "],\"programs\":{\"found\":%u,\"refused\":%u,\"loaded\":%u,\"list\":[", (unsigned)c->found, (unsigned)c->refused, (unsigned)c->loaded);
    for (uint32_t i = 0; i < c->programs && i < BART_PROGRAMS; i++) {
        const BartProgram *p = &c->program[i];
        used = add(json, capacity, used, "%s{\"name\":\"%s\",\"functions\":%u,\"code_bytes\":%u,\"loaded\":%s,\"instructions\":%llu,\"crc\":\"%08x\",\"program_crc\":\"%08x\"}",
            i ? "," : "", p->name, (unsigned)p->functions, (unsigned)p->code, p->loaded ? "true" : "false", (Count)p->instructions, (unsigned)p->crc, (unsigned)p->program_crc);
    }
    used = add(json, capacity, used, "]}}");
    return used < capacity ? used : 0;
}

size_t bart_stats_panel(const BartCopy *c, char *json, size_t capacity)
{
    static struct { uint64_t uptime_ms, translated, interpreted; unsigned share; } last;
    if (c->uptime_ms != last.uptime_ms) {
        const bool on = c->translated >= last.translated && c->interpreted >= last.interpreted;
        const Count translated = c->translated - (on ? last.translated : 0), interpreted = c->interpreted - (on ? last.interpreted : 0);
        last.share = share(translated, translated + interpreted);
        last.uptime_ms = c->uptime_ms;
        last.translated = c->translated;
        last.interpreted = c->interpreted;
    }
    size_t used = add(json, capacity, 0,
        "{\"meters\":[{\"title\":\"Translated\",\"value\":%u,\"text\":\"%u %%\",\"series\":[[\"Translated\",%u]]}],"
        "\"facts\":[{\"title\":\"Guest work\",\"rows\":[[\"Translated\",\"%u %%\"],[\"Translated clocks\",\"%llu\"],"
        "[\"Interpreted clocks\",\"%llu\"],[\"Entries\",\"%llu\"],[\"Counted for\",\"%llu s\"]]},"
        "{\"title\":\"Interpreter\",\"rows\":[[\"Exits\",\"%llu\"],[\"Runs inside a program\",\"%llu\"],[\"Runs outside\",\"%llu\"],"
        "[\"Left at the deadline\",\"%llu\"],[\"Left for an interrupt\",\"%llu\"]]},"
        "{\"title\":\"Checks\",\"rows\":[[\"Code changed\",\"%llu\"],[\"Translated code overwritten\",\"%llu\"],[\"Page maps checked\",\"%llu\"],"
        "[\"Page maps refused\",\"%llu\"],[\"Memory comparisons\",\"%llu\"],[\"Page flips\",\"%llu\"]]},"
        "{\"title\":\"Slow paths\",\"rows\":[[\"Page look-ups\",\"%llu\"],[\"Video calls\",\"%llu\"],[\"Linear table clearings\",\"%llu\"],"
        "[\"Paging\",\"%s\"],[\"RAM window\",\"%u\"],[\"Store window\",\"%u\"]]},"
        "{\"title\":\"Core\",\"rows\":[[\"Cycles\",\"%llu\"],[\"Instructions\",\"%llu\"],[\"Deepest interrupt nesting\",\"%u\"]]},"
        "{\"title\":\"Programs\",\"rows\":[[\"Found\",\"%u\"],[\"Loaded\",\"%u\"],[\"Refused\",\"%u\"],[\"Unloads\",\"%llu\"],"
        "[\"Arena (KB)\",\"%u of %u\"],[\"Read (KB)\",\"%llu\"],[\"Loading (ms)\",\"%llu\"]]}],"
        "\"tables\":[{\"title\":\"Programs\",\"cols\":[\"Program\",\"Functions:n\",\"Code bytes:n\",\"Loaded\",\"Instructions:n\"],\"rows\":[",
        last.share, last.share, last.share,
        share(c->translated, c->translated + c->interpreted), (Count)c->translated, (Count)c->interpreted, (Count)c->entries,
        (Count)((c->uptime_ms - c->since_ms) / 1000),
        (Count)c->exits, (Count)c->inside, (Count)c->outside, (Count)c->deadlines, (Count)c->waits,
        (Count)c->changed, (Count)c->overwritten, (Count)c->maps, (Count)c->maps_refused, (Count)c->checks, (Count)c->page_flips,
        (Count)c->lookups, (Count)c->video, (Count)c->linear_clears, c->paging ? "on" : "off", (unsigned)c->ram_window, (unsigned)c->store_window,
        (Count)c->cycles, (Count)c->retired, (unsigned)c->depth,
        (unsigned)c->found, (unsigned)c->loaded, (unsigned)c->refused, (Count)c->unloads,
        (unsigned)(c->arena_used / 1024), (unsigned)(c->arena_size / 1024), (Count)(c->read_bytes / 1024), (Count)(c->load_us / 1000));
    for (uint32_t i = 0; i < c->programs && i < BART_PANEL_TOP; i++) {
        const BartProgram *p = &c->program[i];
        used = add(json, capacity, used, "%s[\"%s\",%u,%u,\"%s\",%llu]", i ? "," : "", p->name, (unsigned)p->functions, (unsigned)p->code,
            p->loaded ? "yes" : "no", (Count)p->instructions);
    }
    used = add(json, capacity, used, "]},{\"title\":\"Exits by reason\",\"cols\":[\"Reason\",\"Exits:n\",\"Share:%%\",\"Interpreted clocks:n\"],\"rows\":[");
    for (int i = 0; i < BART_EXIT_KINDS; i++)
        used = add(json, capacity, used, "%s[\"%s\",%llu,%u,%llu]", i ? "," : "", texts[i], (Count)c->reason[i], share(c->reason[i], c->exits), (Count)c->work[i]);
    used = add(json, capacity, used, "]},{\"title\":\"Top exit sites\",\"cols\":[\"Address\",\"Owner\",\"Reason\",\"Exits:n\",\"Possible error:n\"],\"rows\":[");
    for (uint32_t i = 0; i < c->sites && i < BART_PANEL_TOP; i++) {
        const BartSite *s = &c->site[i];
        const char *owner = owner_of(c, s);
        used = add(json, capacity, used, "%s[\"%08X\",\"%s\",\"%s\",%u,%u]", i ? "," : "", (unsigned)s->at, owner ? owner : "", text_of(s->reason),
            (unsigned)s->count, (unsigned)s->inherited);
    }
    used = add(json, capacity, used, "]},{\"title\":\"Interrupts\",\"cols\":[\"IRQ:n\",\"Delivered:n\"],\"rows\":[");
    for (int i = 0; i < BART_IRQS; i++) used = add(json, capacity, used, "%s[%d,%llu]", i ? "," : "", i, (Count)c->irq[i]);
    used = add(json, capacity, used, "]}]}");
    return used < capacity ? used : 0;
}
