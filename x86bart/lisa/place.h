#ifndef BART_PLACE_H
#define BART_PLACE_H

#include "ir.h"

enum { PLACE_TERMS = 4, PLACE_OVERFLOW };

typedef struct {
	struct {
		const IrArg* value;
		int def;
	} term[PLACE_TERMS];
	int n, bytes;
	uint32_t off;
} Place;

typedef struct {
	const IrArg *base, *segment;
	uint32_t offset;
	int at;
} Origin;

void place_trace(const IrBlock* block, const IrArg* value, int at, Place* p);
Place place(const IrBlock* block, int at);
bool places_share_base(const Place* first, const Place* second);
int place_span(const Place* first, const Place* second);
bool same_ops_within_64_bytes(const IrBlock* block, int i, int j);
Origin trace_segment_base_offset(const IrBlock* block, int at,
								 const IrArg* value);

bool places_adjacent(const Place* first, const Place* second);
bool places_overlap(const Place* first, const Place* second);
int find_adjacent_next_access(const IrBlock* block, int i, int* step);
bool is_pointer_step(const IrBlock* block, int at, const IrArg* reg);
bool already_paired(const IrBlock* block, int i);
bool can_restart_before(const IrBlock* block, int i);
int find_separated_pair_head(const IrBlock* block, int j);

#endif
