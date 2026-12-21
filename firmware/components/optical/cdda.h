#pragma once
#include <stdbool.h>
#include <stdint.h>
bool cdda_play(uint32_t generation, uint32_t start, uint32_t end);
void cdda_controls(const uint8_t* page);
void cdda_stop(void);
bool cdda_pause(bool pause);
uint8_t cdda_position(uint32_t* lba);
void cdda_mix(int16_t* stereo, unsigned frames);
bool cdda_request(uint32_t generation, uint32_t* lba, unsigned* sectors);
void cdda_submit(const uint8_t* data);
