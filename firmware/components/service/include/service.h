#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "pcm.h"

enum {
	SERVICE_REVISION = 17,
	SERVICE_SOUND_CHUNK_BYTES = PCM_RATE / 25 * PCM_FRAME_BYTES,
	SERVICE_SOUND_PENDING_BYTES = 8 * SERVICE_SOUND_CHUNK_BYTES,
	SERVICE_TRANSFERS = 2,
	SERVICE_TRANSFER_BLOCK = 32768,
	SERVICE_TRANSFER_ALIGN = 128,
	SERVICE_TRANSFER_BYTES =
		SERVICE_TRANSFERS * SERVICE_TRANSFER_BLOCK + SERVICE_TRANSFER_ALIGN
};

#define SERVICE_SCREEN_PICTURE_BYTES(width, height) \
	((size_t)(width) * (size_t)(height) * sizeof(uint16_t))
#define SERVICE_SCREEN_SLACK_BYTES 128U
#define SERVICE_SCREEN_PSRAM_BYTES(width, height)               \
	(2U * SERVICE_SCREEN_PICTURE_BYTES(width, height) + 4096U + \
	 SERVICE_SCREEN_SLACK_BYTES)

typedef struct {
	const uint16_t* rgb565;
	int width;
	int height;
	int stride;
	int across;
} ServiceFrame;

typedef enum { SERVICE_DRIVE_FLOPPY, SERVICE_DRIVE_CDROM } ServiceDrive;

typedef bool (*ServiceTextSink)(void* context, const char* data, size_t length);

typedef struct {
	void* context;
	void (*key)(void* context, int code, bool down);
	void (*mouse)(void* context, int dx, int dy, int wheel, unsigned buttons);
	void (*console_line)(void* context, const char* line);
	void (*describe)(void* context);
	void (*faults)(void* context);
	bool (*frame_acquire)(void* context, ServiceFrame* frame);
	void (*frame_release)(void* context);
	size_t (*status)(void* context, char* json, size_t capacity);
	bool (*text)(void* context, ServiceTextSink send, void* sink);
	bool (*insert)(void* context, ServiceDrive drive, const char* file,
				   const char* expected);
	bool (*floppy)(void* context, const char* file, const char* expected,
				   bool read_write, bool fork, char* revision);
	void (*reset)(void* context);
} ServiceSystem;

struct InputPort;

typedef size_t (*ServicePanel)(char* json, size_t capacity);

typedef struct {
	bool (*pull)(void);
	const char* (*json)(void);
	ServicePanel panel;
	bool (*clear)(void);
} ServiceTranslation;

typedef struct {
	uint16_t port;
	uint16_t control_port;
	const char* storage_root;
	const char* version;
	const char* variant;
	size_t (*device_status)(char* json, size_t capacity);
	size_t (*usb_table)(char* json, size_t capacity);
	bool (*eject_optical)(void);
	const ServiceTranslation* translation;
	const void* crash_dump;
	size_t crash_dump_size;
} ServiceConfig;

esp_err_t service_start(const ServiceConfig* config,
						const ServiceSystem* system);
void service_poll(void);
void service_input_run(const struct InputPort* port, bool live,
					   uint64_t now_us);
void service_input_stop(const char* reason);
bool service_panel_add(const char* name, const char* title, ServicePanel build);
void service_console_write(const char* text, size_t length);
void service_sound_write(const int16_t* stereo, size_t frames);
size_t service_screen_bytes(void);
void service_radio_describe(void);
bool service_wifi_address(char* address, size_t capacity);
void service_console_printf(const char* format, ...)
	__attribute__((format(printf, 1, 2)));
