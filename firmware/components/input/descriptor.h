#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	DESCRIPTOR_USAGES = 64,
	DESCRIPTOR_CONSTANT = 0x01,
	DESCRIPTOR_VARIABLE = 0x02,
	DESCRIPTOR_RELATIVE = 0x04,
};

typedef struct {
	uint32_t application;
	uint32_t offset;
	uint32_t size;
	uint32_t count;
	int32_t minimum;
	uint8_t report_id;
	uint8_t flags;
	uint16_t page;
	uint32_t usages[DESCRIPTOR_USAGES];
	uint32_t usage_count;
	uint32_t usage_minimum;
	uint32_t usage_maximum;
	bool range;
} DescriptorInput;

typedef bool DescriptorVisit(void* context, const DescriptorInput* input);

bool descriptor_walk(const uint8_t* descriptor, size_t length,
					 DescriptorVisit* visit, void* context);
uint32_t descriptor_usage(const DescriptorInput* input, uint32_t index);
