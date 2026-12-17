#include <stdio.h>

#include "debug-console.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "linenoise/linenoise.h"
#include "priority.h"
#include "task-stacks.h"

static ssize_t read_console(int fd, void* data, size_t size) {
	(void)fd;
	if (size == 0) {
		return 0;
	}
	int count = 0;
	do {
		service_poll();
		count = usb_serial_jtag_read_bytes(data, 1, pdMS_TO_TICKS(10));
	} while (count == 0);
	if (count == 1 && *(char*)data == '\r') {
		*(char*)data = '\n';
	}
	return count;
}

static void run(void* context) {
	(void)context;
	linenoiseSetReadFunction(read_console);
	linenoiseSetDumbMode(1);
	(void)linenoiseHistorySetMaxLen(16);
	(void)linenoiseSetMaxLineLen(256);
	for (;;) {
		char* line = linenoise("esp386dx> ");
		if (line == NULL) {
			clearerr(stdin);
			clearerr(stdout);
			vTaskDelay(pdMS_TO_TICKS(20));
			continue;
		}
		(void)linenoiseHistoryAdd(line);
		console_execute(line);
		linenoiseFree(line);
	}
}

esp_err_t console_usb_start(void) {
	usb_serial_jtag_driver_config_t config = {.tx_buffer_size = 1024,
											  .rx_buffer_size = 1024};
	const esp_err_t result = usb_serial_jtag_driver_install(&config);
	if (result != ESP_OK) {
		return result;
	}
	usb_serial_jtag_vfs_set_tx_line_endings(ESP_LINE_ENDINGS_LF);
	usb_serial_jtag_vfs_use_driver();
	(void)setvbuf(stdin, NULL, _IONBF, 0);
	return xTaskCreatePinnedToCore(run, "debug console", STACK_DEBUG_CONSOLE,
								   NULL, PRIORITY_DEBUG_CONSOLE, NULL,
								   CORE_DEVICES) == pdPASS
			   ? ESP_OK
			   : ESP_ERR_NO_MEM;
}
