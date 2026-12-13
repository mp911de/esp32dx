#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_bt_main.h"
#include "esp_event.h"
#include "esp_gap_bt_api.h"
#include "esp_hidh.h"
#include "esp_hosted_bt_host_stack.h"
#include "esp_hosted_event.h"
#include "esp_hosted_misc.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "link.h"
#include "nvs.h"

enum {
	HID_STACK = 4096,
	HEARTBEAT_S = 1,
	INQUIRY_UNITS = 8,
	PIN_DIGITS = 6,
	PIN_LONG = 16,
	OPEN = 4,
	BONDS = 16,
};

typedef struct {
	esp_hidh_dev_t* dev;
	uint8_t address[PAIRING_ADDRESS];
	bool leds;
	uint8_t led_map;
	uint8_t led_report;
} Open;

static const char* const TAG = "bluetooth";
static const char* const STORE = "radio";
static const char* const PAIRED = "paired";

static SemaphoreHandle_t lock;
static atomic_bool up;
static atomic_bool beat;
static Open opened[OPEN];
static bool attempting;
static bool confirming;
static uint8_t attempt_address[PAIRING_ADDRESS];
static PairingKind attempt_kind;

static bool attempt_at(const uint8_t address[PAIRING_ADDRESS]) {
	return attempting && memcmp(attempt_address, address, PAIRING_ADDRESS) == 0;
}

static bool attempt(const uint8_t address[PAIRING_ADDRESS], PairingKind* kind,
					bool end) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool ours = attempt_at(address);
	if (ours && kind != NULL) {
		*kind = attempt_kind;
	}
	if (ours && end) {
		attempting = false;
	}
	xSemaphoreGive(lock);
	return ours;
}

static Open* open_at(const uint8_t address[PAIRING_ADDRESS]) {
	for (size_t index = 0; index < OPEN; index++) {
		if (opened[index].dev != NULL &&
			memcmp(opened[index].address, address, PAIRING_ADDRESS) == 0) {
			return &opened[index];
		}
	}
	return NULL;
}

static void found(const esp_bt_gap_cb_param_t* param) {
	PairingDevice device = {.kind = PAIRING_OTHER};
	memcpy(device.address, param->disc_res.bda, PAIRING_ADDRESS);
	for (int index = 0; index < param->disc_res.num_prop; index++) {
		const esp_bt_gap_dev_prop_t* property = &param->disc_res.prop[index];
		if (property->type == ESP_BT_GAP_DEV_PROP_BDNAME) {
			(void)pairing_name(device.name, (const char*)property->val,
							   (size_t)property->len);
		} else if (property->type == ESP_BT_GAP_DEV_PROP_RSSI) {
			const int raw = *(const uint8_t*)property->val;
			device.signal = raw > INT8_MAX ? raw - UINT8_MAX - 1 : raw;
		} else if (property->type == ESP_BT_GAP_DEV_PROP_COD) {
			uint32_t class_of_device = 0;
			memcpy(&class_of_device, property->val, sizeof(class_of_device));
			device.kind = pairing_kind_of_class(class_of_device);
		} else if (property->type == ESP_BT_GAP_DEV_PROP_EIR &&
				   device.name[0] == '\0') {
			uint8_t length = 0;
			const uint8_t* name = esp_bt_gap_resolve_eir_data(
				property->val, ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &length);
			if (name == NULL) {
				name = esp_bt_gap_resolve_eir_data(
					property->val, ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &length);
			}
			if (name != NULL) {
				(void)pairing_name(device.name, (const char*)name, length);
			}
		}
	}
	radio_found(&device);
}

static void pin(esp_bt_gap_cb_param_t* param) {
	PairingKind kind = PAIRING_OTHER;
	esp_bt_pin_code_t code = {0};
	if (!attempt(param->pin_req.bda, &kind, false)) {
		(void)esp_bt_gap_pin_reply(param->pin_req.bda, false, 0, code);
		return;
	}
	char text[PAIRING_CODE] = "0000";
	uint8_t digits = 4;
	if (kind == PAIRING_KEYBOARD) {
		digits = param->pin_req.min_16_digit ? PIN_LONG : PIN_DIGITS;
		for (uint8_t index = 0; index < digits; index++) {
			text[index] = (char)('0' + (esp_random() % 10U));
		}
		text[digits] = '\0';
	}
	memcpy(code, text, digits);
	(void)esp_bt_gap_pin_reply(param->pin_req.bda, true, digits, code);
	if (kind == PAIRING_KEYBOARD) {
		(void)radio_prompt(param->pin_req.bda, PAIRING_PROMPT_PIN, text);
	}
}

static void compare(esp_bt_gap_cb_param_t* param) {
	char code[PAIRING_CODE];
	(void)snprintf(code, sizeof(code), "%06" PRIu32, param->cfm_req.num_val);
	if (!attempt(param->cfm_req.bda, NULL, false) ||
		!radio_prompt(param->cfm_req.bda, PAIRING_PROMPT_COMPARE, code)) {
		(void)esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, false);
		return;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	confirming = true;
	xSemaphoreGive(lock);
}

static PairingState failure(esp_bt_status_t status) {
	if (status == ESP_BT_STATUS_RMT_DEV_DOWN) {
		return PAIRING_GONE;
	}
	return status == ESP_BT_STATUS_AUTH_FAILURE ? PAIRING_WRONG_CODE
												: PAIRING_REFUSED;
}

static void gap(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t* param) {
	char code[PAIRING_CODE];
	switch (event) {
		case ESP_BT_GAP_DISC_RES_EVT:
			found(param);
			break;
		case ESP_BT_GAP_DISC_STATE_CHANGED_EVT:
			if (param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED) {
				radio_scan_done();
			}
			break;
		case ESP_BT_GAP_KEY_NOTIF_EVT:
			(void)snprintf(code, sizeof(code), "%06" PRIu32,
						   param->key_notif.passkey);
			radio_prompt(param->key_notif.bda, PAIRING_PROMPT_PASSKEY, code);
			break;
		case ESP_BT_GAP_PIN_REQ_EVT:
			pin(param);
			break;
		case ESP_BT_GAP_CFM_REQ_EVT:
			compare(param);
			break;
		case ESP_BT_GAP_KEY_REQ_EVT:
			(void)esp_bt_gap_ssp_passkey_reply(param->key_req.bda, false, 0);
			break;
		case ESP_BT_GAP_AUTH_CMPL_EVT:
			ESP_LOGI(TAG, "Authentication with %s: status %d",
					 param->auth_cmpl.device_name, param->auth_cmpl.stat);
			if (!attempt(param->auth_cmpl.bda, NULL, true)) {
				break;
			}
			if (param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
				radio_authenticated(param->auth_cmpl.bda);
			} else {
				radio_finished(param->auth_cmpl.bda,
							   failure(param->auth_cmpl.stat));
			}
			break;
		default:
			break;
	}
}

static bool keyboard_reports(esp_hidh_dev_t* dev, Open* slot) {
	size_t count = 0;
	esp_hid_report_item_t* reports = NULL;
	if (esp_hidh_dev_reports_get(dev, &count, &reports) != ESP_OK) {
		return false;
	}
	bool keyboard = false;
	for (size_t index = 0; index < count; index++) {
		const esp_hid_report_item_t* report = &reports[index];
		keyboard |= report->usage == ESP_HID_USAGE_KEYBOARD &&
					report->report_type == ESP_HID_REPORT_TYPE_INPUT;
		if (!slot->leds && report->report_type == ESP_HID_REPORT_TYPE_OUTPUT &&
			report->usage == ESP_HID_USAGE_KEYBOARD &&
			report->protocol_mode == ESP_HID_PROTOCOL_MODE_REPORT) {
			slot->leds = true;
			slot->led_map = report->map_index;
			slot->led_report = report->report_id;
		}
	}
	free(reports);
	return keyboard;
}

static Open* free_slot(void) {
	for (size_t index = 0; index < OPEN; index++) {
		if (opened[index].dev == NULL) {
			return &opened[index];
		}
	}
	return NULL;
}

static void opened_event(esp_hidh_event_data_t* event) {
	esp_hidh_dev_t* dev = event->open.dev;
	const uint8_t* bda = dev != NULL ? esp_hidh_dev_bda_get(dev) : NULL;
	if (bda == NULL) {
		return;
	}
	uint8_t address[PAIRING_ADDRESS];
	memcpy(address, bda, sizeof(address));
	if (event->open.status != ESP_OK) {
		if (attempt(address, NULL, true)) {
			radio_finished(address, PAIRING_TIMEOUT);
		}
		return;
	}
	Open slot = {.dev = dev};
	memcpy(slot.address, address, PAIRING_ADDRESS);
	const bool keyboard = keyboard_reports(dev, &slot);
	size_t maps = 0;
	esp_hid_raw_report_map_t* map = NULL;
	const bool described =
		!keyboard && esp_hidh_dev_report_maps_get(dev, &maps, &map) == ESP_OK &&
		maps > 0;
	xSemaphoreTake(lock, portMAX_DELAY);
	Open* kept = free_slot();
	if (kept != NULL) {
		*kept = slot;
	}
	xSemaphoreGive(lock);
	const bool accepted =
		kept != NULL &&
		radio_connected(address, true, described ? map[0].data : NULL,
						described ? map[0].len : 0);
	if (!accepted) {
		ESP_LOGW(TAG, "Closing a connection nobody is pairing");
		xSemaphoreTake(lock, portMAX_DELAY);
		if (kept != NULL) {
			kept->dev = NULL;
		}
		xSemaphoreGive(lock);
		(void)esp_hidh_dev_close(dev);
		esp_bd_addr_t device;
		memcpy(device, address, sizeof(device));
		(void)esp_bt_gap_remove_bond_device(device);
		return;
	}
	if (keyboard &&
		esp_hidh_dev_set_protocol(dev, ESP_HID_PROTOCOL_MODE_BOOT) != ESP_OK) {
		radio_protocol(address, false);
	}
}

static void feature_event(esp_hidh_event_data_t* event) {
	const uint8_t* bda = esp_hidh_dev_bda_get(event->feature.dev);
	if (bda != NULL &&
		event->feature.trans_type == ESP_HID_TRANS_SET_PROTOCOL) {
		radio_protocol(bda, event->feature.status == ESP_OK);
	}
}

static void closed_event(esp_hidh_event_data_t* event) {
	const uint8_t* bda = esp_hidh_dev_bda_get(event->close.dev);
	uint8_t address[PAIRING_ADDRESS];
	if (bda == NULL) {
		return;
	}
	memcpy(address, bda, sizeof(address));
	xSemaphoreTake(lock, portMAX_DELAY);
	Open* slot = open_at(address);
	if (slot != NULL) {
		slot->dev = NULL;
	}
	(void)esp_hidh_dev_free(event->close.dev);
	xSemaphoreGive(lock);
	radio_connected(address, false, NULL, 0);
}

static void input_event(esp_hidh_event_data_t* event) {
	const uint8_t* bda = esp_hidh_dev_bda_get(event->input.dev);
	PairingKind usage = PAIRING_OTHER;
	if (event->input.usage == ESP_HID_USAGE_KEYBOARD) {
		usage = PAIRING_KEYBOARD;
	} else if (event->input.usage == ESP_HID_USAGE_MOUSE) {
		usage = PAIRING_MOUSE;
	}
	if (bda != NULL && usage != PAIRING_OTHER) {
		radio_report(bda, usage, (uint8_t)event->input.report_id,
					 event->input.data, event->input.length);
	}
}

static void transport(void* context, esp_event_base_t base, int32_t id,
					  void* data) {
	(void)context;
	(void)base;
	(void)data;
	if (id == ESP_HOSTED_EVENT_TRANSPORT_FAILURE ||
		id == ESP_HOSTED_EVENT_TRANSPORT_DOWN) {
		atomic_store(&up, false);
		radio_transport(LINK_FAILED);
	} else if (id == ESP_HOSTED_EVENT_CP_HEARTBEAT) {
		radio_transport(LINK_HEARTBEAT);
	}
}

static void hid(void* context, esp_event_base_t base, int32_t id, void* data) {
	(void)context;
	(void)base;
	if (id == ESP_HIDH_OPEN_EVENT) {
		opened_event(data);
	} else if (id == ESP_HIDH_CLOSE_EVENT) {
		closed_event(data);
	} else if (id == ESP_HIDH_INPUT_EVENT) {
		input_event(data);
	} else if (id == ESP_HIDH_FEATURE_EVENT) {
		feature_event(data);
	}
}

uint64_t link_now_ms(void) {
	return (uint64_t)pdTICKS_TO_MS(xTaskGetTickCount());
}

LinkStart link_start(void) {
	lock = xSemaphoreCreateMutex();
	esp_hosted_bt_host_stack_cfg_t stack =
		ESP_HOSTED_BT_HOST_STACK_CONFIG_DEFAULT();
	esp_err_t result =
		lock != NULL ? esp_hosted_bt_host_stack_setup(&stack) : ESP_ERR_NO_MEM;
	if (result == ESP_OK) {
		result = esp_bluedroid_init();
	}
	if (result == ESP_OK) {
		result = esp_bluedroid_enable();
	}
	if (result == ESP_OK) {
		result = esp_bt_gap_register_callback(gap);
	}
	esp_bt_io_cap_t display = ESP_BT_IO_CAP_IO;
	if (result == ESP_OK) {
		result = esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &display,
											   sizeof(display));
	}
	esp_bt_pin_code_t none = {0};
	if (result == ESP_OK) {
		result = esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_VARIABLE, 0, none);
	}
	if (result == ESP_OK) {
		result = esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE,
										  ESP_BT_NON_DISCOVERABLE);
	}
	const esp_hidh_config_t host = {.callback = hid,
									.event_stack_size = HID_STACK};
	if (result == ESP_OK) {
		result = esp_hidh_init(&host);
	}
	if (result == ESP_OK) {
		const esp_err_t loop = esp_event_loop_create_default();
		result = loop == ESP_ERR_INVALID_STATE ? ESP_OK : loop;
	}
	if (result == ESP_OK) {
		result = esp_event_handler_register(ESP_HOSTED_EVENT, ESP_EVENT_ANY_ID,
											transport, NULL);
	}
	if (result != ESP_OK) {
		ESP_LOGW(TAG, "The Radio module does not answer: %s",
				 esp_err_to_name(result));
		return LINK_SILENT;
	}
	atomic_store(&up, true);
	atomic_store(&beat, true);
	ESP_LOGI(TAG, "Bluetooth Classic host ready on the Radio module");
	return LINK_READY;
}

void link_tend(void) {
	if (atomic_exchange(&beat, false) &&
		esp_hosted_configure_heartbeat(true, HEARTBEAT_S) != ESP_OK) {
		ESP_LOGW(TAG, "The Radio module sends no heartbeat");
	}
}

bool link_scan(void) {
	return atomic_load(&up) &&
		   esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY,
									  INQUIRY_UNITS, 0) == ESP_OK;
}

void link_scan_stop(void) {
	if (atomic_load(&up)) {
		(void)esp_bt_gap_cancel_discovery();
	}
}

bool link_pair(const uint8_t address[PAIRING_ADDRESS], PairingKind kind) {
	if (!atomic_load(&up)) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	attempting = true;
	attempt_kind = kind;
	memcpy(attempt_address, address, PAIRING_ADDRESS);
	xSemaphoreGive(lock);
	esp_bd_addr_t device;
	memcpy(device, address, sizeof(device));
	if (esp_hidh_dev_open(device, ESP_HID_TRANSPORT_BT, 0) != NULL) {
		return true;
	}
	(void)attempt(address, NULL, true);
	return false;
}

bool link_confirm(const uint8_t address[PAIRING_ADDRESS], bool same) {
	xSemaphoreTake(lock, portMAX_DELAY);
	confirming = false;
	xSemaphoreGive(lock);
	if (!atomic_load(&up) || !attempt(address, NULL, !same)) {
		return atomic_load(&up);
	}
	esp_bd_addr_t device;
	memcpy(device, address, sizeof(device));
	return esp_bt_gap_ssp_confirm_reply(device, same) == ESP_OK;
}

static void close_at(const uint8_t address[PAIRING_ADDRESS]) {
	xSemaphoreTake(lock, portMAX_DELAY);
	if (attempt_at(address) && confirming) {
		esp_bd_addr_t device;
		memcpy(device, address, sizeof(device));
		(void)esp_bt_gap_ssp_confirm_reply(device, false);
	}
	if (attempt_at(address)) {
		attempting = false;
		confirming = false;
	}
	const Open* slot = open_at(address);
	if (slot != NULL) {
		(void)esp_hidh_dev_close(slot->dev);
	}
	xSemaphoreGive(lock);
}

void link_cancel(const uint8_t address[PAIRING_ADDRESS]) {
	if (atomic_load(&up)) {
		close_at(address);
	}
}

void link_forget(const uint8_t address[PAIRING_ADDRESS]) {
	if (!atomic_load(&up)) {
		return;
	}
	close_at(address);
	esp_bd_addr_t device;
	memcpy(device, address, sizeof(device));
	(void)esp_bt_gap_remove_bond_device(device);
}

void link_leds(const uint8_t address[PAIRING_ADDRESS], uint8_t report) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const Open* slot = open_at(address);
	if (slot != NULL && slot->leds) {
		uint8_t value = report;
		(void)esp_hidh_dev_output_set(slot->dev, slot->led_map,
									  slot->led_report, &value, 1);
	}
	xSemaphoreGive(lock);
}

bool link_bonded(const uint8_t address[PAIRING_ADDRESS]) {
	esp_bd_addr_t bonds[BONDS];
	int count = BONDS;
	if (!atomic_load(&up) ||
		esp_bt_gap_get_bond_device_list(&count, bonds) != ESP_OK) {
		return false;
	}
	for (int index = 0; index < count; index++) {
		if (memcmp(bonds[index], address, PAIRING_ADDRESS) == 0) {
			return true;
		}
	}
	return false;
}

size_t link_load(char* text, size_t capacity) {
	nvs_handle_t handle = 0;
	size_t length = capacity;
	text[0] = '\0';
	if (nvs_open(STORE, NVS_READONLY, &handle) != ESP_OK) {
		return 0;
	}
	if (nvs_get_str(handle, PAIRED, text, &length) != ESP_OK) {
		text[0] = '\0';
	}
	nvs_close(handle);
	return strlen(text);
}

void link_save(const char* text) {
	nvs_handle_t handle = 0;
	if (nvs_open(STORE, NVS_READWRITE, &handle) != ESP_OK) {
		return;
	}
	if (nvs_set_str(handle, PAIRED, text) == ESP_OK) {
		(void)nvs_commit(handle);
	}
	nvs_close(handle);
}
