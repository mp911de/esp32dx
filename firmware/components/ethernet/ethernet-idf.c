#include "ethernet-idf.h"

#include <stdio.h>
#include <stdlib.h>

#include "esp_eth.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "priority.h"
#include "sdkconfig.h"

#ifndef CONFIG_ETH_TRANSMIT_MUTEX
#error "Shared Ethernet transmit requires CONFIG_ETH_TRANSMIT_MUTEX"
#endif

#ifdef CONFIG_LWIP_TCPIP_CORE_LOCKING_INPUT
#error "Ethernet receive requires nonblocking TCP/IP mailbox input"
#endif

enum {
	MDC_GPIO = 31,
	MDIO_GPIO = 52,
	CLOCK_GPIO = 50,
	RESET_GPIO = 51,
	PHY_ADDRESS = 1,
	TRANSMIT_STACK = 4096
};

static Ethernet network;
static esp_eth_handle_t driver;
static esp_netif_t* netif;
static esp_eth_mac_t* mac;
static esp_eth_phy_t* phy;
static esp_eth_netif_glue_handle_t glue;
static esp_event_handler_instance_t link_handler;
static esp_event_handler_instance_t got_ip_handler;
static esp_event_handler_instance_t lost_ip_handler;
static atomic_uint device_failed;
static bool start_attempted;
static portMUX_TYPE status_lock = portMUX_INITIALIZER_UNLOCKED;
static bool linked;
static esp_ip4_addr_t address;

size_t ethernet_device_status(char* json, size_t capacity) {
	portENTER_CRITICAL(&status_lock);
	const bool link = linked;
	const esp_ip4_addr_t ip = address;
	portEXIT_CRITICAL(&status_lock);
	const int length = snprintf(
		json, capacity,
		"{\"link\":%s,\"address\":\"" IPSTR
		"\",\"rx_dropped\":%u,"
		"\"tx_dropped\":%u,\"rx_failed\":%u,\"tx_failed\":%u,"
		"\"invalid\":%u,\"filtered\":%u,\"device_failed\":%u}",
		link ? "true" : "false", IP2STR(&ip),
		atomic_load(&network.receive.dropped),
		atomic_load(&network.transmit.dropped),
		atomic_load(&network.receive.failed),
		atomic_load(&network.transmit.failed), atomic_load(&network.invalid),
		atomic_load(&network.filtered), atomic_load(&device_failed));
	return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
}

static void report(void) {
	char status[256];
	(void)ethernet_device_status(status, sizeof(status));
	ESP_LOGI("ethernet", "%s", status);
}

static void link_event(void* context, esp_event_base_t base, int32_t event,
					   void* data) {
	(void)context;
	(void)base;
	if (*(esp_eth_handle_t*)data != driver ||
		(event != ETHERNET_EVENT_CONNECTED &&
		 event != ETHERNET_EVENT_DISCONNECTED &&
		 event != ETHERNET_EVENT_STOP)) {
		return;
	}
	portENTER_CRITICAL(&status_lock);
	linked = event == ETHERNET_EVENT_CONNECTED;
	address.addr = 0;
	portEXIT_CRITICAL(&status_lock);
	report();
}

static void ip_event(void* context, esp_event_base_t base, int32_t event,
					 void* data) {
	(void)context;
	(void)base;
	const ip_event_got_ip_t* got = data;
	if (got->esp_netif != netif) {
		return;
	}
	portENTER_CRITICAL(&status_lock);
	address.addr = event == IP_EVENT_ETH_GOT_IP ? got->ip_info.ip.addr : 0;
	portEXIT_CRITICAL(&status_lock);
	report();
}

static esp_err_t receive_frame(esp_eth_handle_t handle, uint8_t* frame,
							   uint32_t size, void* context) {
	(void)handle;
	(void)context;
	const unsigned destinations = ethernet_wire_receive(
		&network, frame, size, (uint64_t)esp_timer_get_time());
	if ((destinations & ETHERNET_DEVICE) != 0U) {
		const esp_err_t result = esp_netif_receive(netif, frame, size, NULL);
		if (result != ESP_OK) {
			atomic_fetch_add(&device_failed, 1);
		}
		return result;
	}
	free(frame);
	return ESP_OK;
}

static int send_frame(void* context, const uint8_t* frame, size_t size,
					  uint64_t time_us) {
	(void)context;
	(void)time_us;
	return esp_eth_transmit(driver, (void*)frame, size) == ESP_OK ? 0 : -1;
}

static void transmit(void* context) {
	(void)context;
	for (;;) {
		(void)ethernet_wire_step(&network, send_frame, NULL);
		vTaskDelay(1);
	}
}

static esp_err_t failed(esp_err_t result) {
	if (start_attempted) {
		(void)esp_eth_stop(driver);
		start_attempted = false;
	}
	if (link_handler != NULL) {
		(void)esp_event_handler_instance_unregister(ETH_EVENT, ESP_EVENT_ANY_ID,
													link_handler);
		link_handler = NULL;
	}
	if (got_ip_handler != NULL) {
		(void)esp_event_handler_instance_unregister(
			IP_EVENT, IP_EVENT_ETH_GOT_IP, got_ip_handler);
		got_ip_handler = NULL;
	}
	if (lost_ip_handler != NULL) {
		(void)esp_event_handler_instance_unregister(
			IP_EVENT, IP_EVENT_ETH_LOST_IP, lost_ip_handler);
		lost_ip_handler = NULL;
	}
	if (glue != NULL) {
		(void)esp_eth_del_netif_glue(glue);
		glue = NULL;
	}
	if (driver != NULL) {
		(void)esp_eth_driver_uninstall(driver);
		driver = NULL;
	}
	if (mac != NULL) {
		(void)mac->del(mac);
		mac = NULL;
	}
	if (phy != NULL) {
		(void)phy->del(phy);
		phy = NULL;
	}
	if (netif != NULL) {
		esp_netif_destroy(netif);
		netif = NULL;
	}
	return result;
}

esp_err_t ethernet_device_start(Ethernet** output) {
	if (output == NULL) {
		return ESP_ERR_INVALID_ARG;
	}
	*output = NULL;
	if (driver != NULL) {
		return ESP_ERR_INVALID_STATE;
	}
	uint8_t base[6];
	esp_err_t result = esp_efuse_mac_get_default(base);
	if (result != ESP_OK) {
		return result;
	}
	ethernet_init(&network, base);
	result = esp_netif_init();
	if (result != ESP_OK) {
		return result;
	}
	result = esp_event_loop_create_default();
	if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) {
		return result;
	}
	const esp_netif_config_t netif_config = ESP_NETIF_DEFAULT_ETH();
	netif = esp_netif_new(&netif_config);
	if (netif == NULL) {
		return ESP_ERR_NO_MEM;
	}
	eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
	eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
	phy_config.phy_addr = PHY_ADDRESS;
	phy_config.reset_gpio_num = RESET_GPIO;
	eth_esp32_emac_config_t emac_config = ETH_ESP32_EMAC_DEFAULT_CONFIG();
	emac_config.smi_gpio.mdc_num = MDC_GPIO;
	emac_config.smi_gpio.mdio_num = MDIO_GPIO;
	emac_config.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN;
	emac_config.clock_config.rmii.clock_gpio = CLOCK_GPIO;
	mac = esp_eth_mac_new_esp32(&emac_config, &mac_config);
	phy = esp_eth_phy_new_generic(&phy_config);
	if (mac == NULL || phy == NULL) {
		return failed(ESP_ERR_NO_MEM);
	}
	const esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
	result = esp_eth_driver_install(&config, &driver);
	if (result != ESP_OK) {
		return failed(result);
	}
	result = esp_eth_ioctl(driver, ETH_CMD_S_MAC_ADDR, base);
	if (result != ESP_OK) {
		return failed(result);
	}
	result = esp_eth_ioctl(driver, ETH_CMD_ADD_MAC_FILTER, network.guest_mac);
	if (result != ESP_OK) {
		return failed(result);
	}
	bool all_multicast = true;
	result = esp_eth_ioctl(driver, ETH_CMD_S_ALL_MULTICAST, &all_multicast);
	if (result != ESP_OK) {
		return failed(result);
	}
	glue = esp_eth_new_netif_glue(driver);
	if (glue == NULL) {
		return failed(ESP_ERR_NO_MEM);
	}
	result = esp_netif_attach(netif, glue);
	if (result != ESP_OK) {
		return failed(result);
	}
	result = esp_eth_update_input_path(driver, receive_frame, NULL);
	if (result != ESP_OK) {
		return failed(result);
	}
	result = esp_event_handler_instance_register(
		ETH_EVENT, ESP_EVENT_ANY_ID, link_event, NULL, &link_handler);
	if (result != ESP_OK) {
		return failed(result);
	}
	result = esp_event_handler_instance_register(
		IP_EVENT, IP_EVENT_ETH_GOT_IP, ip_event, NULL, &got_ip_handler);
	if (result != ESP_OK) {
		return failed(result);
	}
	result = esp_event_handler_instance_register(
		IP_EVENT, IP_EVENT_ETH_LOST_IP, ip_event, NULL, &lost_ip_handler);
	if (result != ESP_OK) {
		return failed(result);
	}
	start_attempted = true;
	result = esp_eth_start(driver);
	if (result != ESP_OK) {
		return failed(result);
	}
	if (xTaskCreate(transmit, "ethernet-tx", TRANSMIT_STACK, NULL,
					PRIORITY_ETHERNET_TRANSMIT, NULL) != pdPASS) {
		return failed(ESP_ERR_NO_MEM);
	}
	*output = &network;
	report();
	return ESP_OK;
}
