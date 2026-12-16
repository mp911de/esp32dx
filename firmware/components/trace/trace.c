#include "trace.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "hal/uart_ll.h"

enum {
	PIN = 15,
	BAUD = 5000000,
	MESSAGE = 5,
	FIRST_BYTE = 0x80,
	SEVEN_BITS = 0x7f,
};

static const uart_port_t port = UART_NUM_1;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static bool started;
static uint8_t sequence;

void trace_start(void) {
	const uart_config_t config = {.baud_rate = BAUD,
								  .data_bits = UART_DATA_8_BITS,
								  .parity = UART_PARITY_DISABLE,
								  .stop_bits = UART_STOP_BITS_1,
								  .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
								  .source_clk = UART_SCLK_XTAL};
	ESP_ERROR_CHECK(uart_param_config(port, &config));
	ESP_ERROR_CHECK(uart_set_pin(port, PIN, UART_PIN_NO_CHANGE,
								 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
	started = true;
	trace_send(TRACE_START, 0);
}

void trace_send(TraceEvent event, unsigned value) {
	if (!started) {
		return;
	}
	uart_dev_t* const uart = UART_LL_GET_HW(port);
	portENTER_CRITICAL(&lock);
	const uint8_t message[MESSAGE] = {(uint8_t)(FIRST_BYTE | event), sequence,
									  (uint8_t)(value >> 14 & SEVEN_BITS),
									  (uint8_t)(value >> 7 & SEVEN_BITS),
									  (uint8_t)(value & SEVEN_BITS)};
	sequence = (sequence + 1) & SEVEN_BITS;
	if (uart_ll_get_txfifo_len(uart) >= MESSAGE) {
		uart_ll_write_txfifo(uart, message, MESSAGE);
	}
	portEXIT_CRITICAL(&lock);
}
