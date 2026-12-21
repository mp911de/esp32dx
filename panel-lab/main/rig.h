#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "guard.h"
#include "packet.h"
#include "specs.h"

enum {
	RIG_MCU = 0x45,
	RIG_TOUCH = 0x41,
	RIG_SLAVE = 0x4f,
	RIG_HDMI = 0x48,
	RIG_HDMI_INPUT = 0x49,
	RIG_TOUCH_RELEASED = 0x03,
	RIG_TOUCH_VERSION = 4,
	RIG_TOUCH_INFO = 97
};

typedef struct {
	bool powered;
	bool bus_open;
	bool video_on;
	BusSpec bus;
	VideoSpec video;
	uint8_t light;
} RigState;

typedef struct {
	uint32_t frames;
	uint32_t underruns;
} RigFrames;

void rig_sleep_ms(uint32_t ms);
esp_err_t rig_start(void);
const RigState* rig_state(void);
SetupTable rig_table(void);
void rig_off(void);
esp_err_t rig_power_on(void);
esp_err_t rig_bus_open(BusSpec bus);
void rig_bus_close(void);
esp_err_t rig_send(int command, const uint8_t* params, size_t size);
esp_err_t rig_setup(ResetTiming reset, const uint8_t* colmod);
esp_err_t rig_video_start(VideoSpec video);
void rig_video_stop(void);
esp_err_t rig_light(uint8_t level);
esp_err_t rig_touch_reset(void);
bool rig_touch_packet(uint8_t bytes[TOUCH_PACKET_BYTES]);
esp_err_t rig_touch_info(uint8_t version[RIG_TOUCH_VERSION],
						 uint8_t info[RIG_TOUCH_INFO]);
bool rig_probe(uint8_t address);
esp_err_t rig_i2c_write(uint8_t address, const uint8_t* bytes, size_t size);
esp_err_t rig_i2c_read(uint8_t address, uint8_t* bytes, size_t size);
esp_err_t rig_touch_burst(const uint8_t* bytes, size_t size, unsigned int seconds,
						  uint32_t* sent);
esp_err_t rig_hdmi_read(uint8_t address, uint8_t reg, uint8_t* value);
esp_err_t rig_hdmi_write(uint8_t reg, uint8_t value);
RigFrames rig_frames(void);
