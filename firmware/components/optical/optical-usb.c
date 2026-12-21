#include "optical-usb.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/hcd.h"
#include "host/usbh.h"
#include "host/usbh_pvt.h"
#include "optical.h"
#include "priority.h"
#include "task-stacks.h"
#include "tusb.h"

enum {
	VENDOR_APPLE = 0x05AC,
	APPLE_OPTICAL = 0x1500,

	CBW_TAG = 0x4F505431,
};

typedef struct {
	atomic_uint serial;
	atomic_bool apple;
	unsigned probed;
} Attachment;

static Attachment attachments[CFG_TUH_DEVICE_MAX + 1];
static uint8_t selected;
static unsigned serial;
EXT_RAM_BSS_ATTR static StackType_t stack[STACK_OPTICAL];
EXT_RAM_BSS_ATTR CFG_TUH_MEM_ALIGN uint8_t optical_buffer[OPTICAL_BUFFER];
static StaticTask_t task;
static _Atomic(TaskHandle_t) worker;

static struct {
	msc_cbw_t command;
	OpticalResult result;
	uint32_t received;
	bool reset;
	bool active;
	atomic_bool done;
} request;

void optical_wake(void) {
	TaskHandle_t handle = atomic_load(&worker);
	if (handle) {
		xTaskNotifyGive(handle);
	}
}

bool optical_connected(void) {
	return atomic_load(&attachments[selected].serial) == serial;
}

static void finish(OpticalResult result) {
	if (request.active) {
		request.active = false;
		request.result = result;
		atomic_store(&request.done, true);
		optical_wake();
	}
}

static bool command_done(uint8_t address,
						 const tuh_msc_complete_data_t* reply) {
	(void)address;

	OpticalResult result = OPTICAL_BROKEN;
	if (address == selected && optical_connected() &&
		reply->csw->signature == MSC_CSW_SIGNATURE &&
		reply->csw->tag == request.command.tag) {
		if (reply->csw->status == MSC_CSW_STATUS_PASSED &&
			reply->csw->data_residue <= request.command.total_bytes) {
			const uint32_t valid =
				request.command.total_bytes - reply->csw->data_residue;
			request.received =
				reply->transferred < valid ? reply->transferred : valid;
			result = OPTICAL_OK;
		} else if (reply->csw->status == MSC_CSW_STATUS_FAILED) {
			result = OPTICAL_CHECK;
		}
	}
	finish(result);
	return true;
}

static void reset_done(uint8_t address, bool success, uintptr_t unused) {
	(void)address;
	(void)unused;
	finish(success ? OPTICAL_OK : OPTICAL_BROKEN);
}

static void submit(void* unused) {
	(void)unused;
	request.active = true;
	const uint8_t address = selected;
	if (!optical_connected()) {
		finish(OPTICAL_GONE);
	} else if (!(request.reset
					 ? tuh_msc_reset(address, reset_done, 0)
					 : tuh_msc_scsi_command(address, &request.command,
											optical_buffer, command_done, 0))) {
		finish(OPTICAL_BROKEN);
	}
}

static void cancel_bulk(void* tag) {
	if (request.active && optical_connected()) {
		(void)tuh_msc_abort_bulk(selected, (uint32_t)(uintptr_t)tag);
	}
}

static OpticalResult perform(bool reset) {
	request.reset = reset;
	atomic_store(&request.done, false);
	usbh_defer_func(submit, NULL, false);
	TickType_t start = xTaskGetTickCount();
	TickType_t deadline = pdMS_TO_TICKS(OPTICAL_TIMEOUT_MS);
	while (!atomic_load(&request.done)) {
		const TickType_t waited = xTaskGetTickCount() - start;
		if (waited >= deadline) {
			if (!reset && deadline == pdMS_TO_TICKS(OPTICAL_TIMEOUT_MS)) {
				usbh_defer_func(cancel_bulk,
								(void*)(uintptr_t)request.command.tag, false);
				start = xTaskGetTickCount();
				deadline = pdMS_TO_TICKS(1000);
				continue;
			}
			ESP_LOGE("optical", "USB command timed out, reconnect drive");
			return OPTICAL_GONE;
		}
		(void)ulTaskNotifyTake(pdTRUE, deadline - waited);
	}
	return request.result;
}

OpticalResult optical_command(const uint8_t* command, uint8_t length,
							  uint32_t size) {
	if (!atomic_load(&request.done) || !optical_connected()) {
		return OPTICAL_GONE;
	}
	static uint32_t tag = CBW_TAG;
	request.received = 0;
	request.command = (msc_cbw_t){.signature = MSC_CBW_SIGNATURE,
								  .tag = ++tag,
								  .total_bytes = size,
								  .dir = size ? TUSB_DIR_IN_MASK : TUSB_DIR_OUT,
								  .cmd_len = length};
	memcpy(request.command.command, command, length);

	const OpticalResult result = perform(false);
	if (result == OPTICAL_BROKEN && optical_connected()) {
		if (perform(true) != OPTICAL_OK) {
			return OPTICAL_GONE;
		}
	}
	return result;
}

uint32_t optical_received(void) { return request.received; }

static void optical_task(void* unused) {
	(void)unused;
	atomic_store(&worker, xTaskGetCurrentTaskHandle());
	atomic_store(&request.done, true);
	for (;;) {
		for (uint8_t address = 1; address <= CFG_TUH_DEVICE_MAX; address++) {
			Attachment* device = &attachments[address];
			const unsigned id = atomic_load(&device->serial);
			if ((id & 1U) && device->probed != id &&
				atomic_load(&request.done)) {
				selected = address;
				serial = id;
				device->probed = id;
				optical_run(address, atomic_load(&device->apple));
				address = 0;
			}
		}
		(void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
	}
}

void optical_attach(uint8_t address) {
	if (address == 0 || address > CFG_TUH_DEVICE_MAX ||
		!tuh_msc_get_maxlun(address)) {
		return;
	}
	uint16_t vendor = 0;
	uint16_t product = 0;
	(void)tuh_vid_pid_get(address, &vendor, &product);
	Attachment* device = &attachments[address];
	atomic_store(&device->apple,
				 vendor == VENDOR_APPLE && product == APPLE_OPTICAL);
	atomic_fetch_add(&device->serial, 1);
	static bool started;
	if (!started) {
		started = xTaskCreateStaticPinnedToCore(
					  optical_task, "optical", STACK_OPTICAL, NULL,
					  PRIORITY_OPTICAL, stack, &task, CORE_DEVICES) != NULL;
	} else {
		optical_wake();
	}
}

void optical_detach(uint8_t address) {
	if (address == 0 || address > CFG_TUH_DEVICE_MAX ||
		!(atomic_load(&attachments[address].serial) & 1U)) {
		return;
	}
	atomic_fetch_add(&attachments[address].serial, 1);
	if (request.active && selected == address) {
		finish(OPTICAL_GONE);
	}
	optical_wake();
}
