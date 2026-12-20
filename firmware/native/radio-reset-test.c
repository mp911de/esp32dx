#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define IRAM_ATTR
#define ESP_GPIO_SLAVE_RESET 5

enum { HIGH = 1, LOW = 0 };

static int64_t now_us;
static int level = HIGH;
static int restarts;

static int64_t esp_timer_get_time(void) {
	return now_us;
}

static int gpio_get_level(int pin) {
	(void)pin;
	return level;
}

static void esp_restart(void) {
	restarts++;
}

#include "radio-reset-handler.h"

static int failures;

static void check(const char* claim, int wanted) {
	printf("%s radio reset: %s\n", restarts == wanted ? "ok  " : "FAIL", claim);
	failures += restarts != wanted;
	restarts = 0;
}

static void interrupt(int64_t after_us, int seen) {
	now_us += after_us;
	level = seen;
	gpio_resetpin_isr_handler(NULL);
}

int main(void) {
	interrupt(60000000, HIGH);
	check("a glitch that is over before the interrupt runs does not restart", 0);

	interrupt(1000000, LOW);
	interrupt(500, HIGH);
	check("a pulse under 2 ms does not restart", 0);

	interrupt(1000000, HIGH);
	check("a glitch after a short pulse does not restart", 0);

	interrupt(1000000, LOW);
	interrupt(10000, HIGH);
	check("the 10 ms reset of the Device restarts once", 1);

	return failures != 0;
}
