#include "nvs-seed.h"

#include <string.h>

#include "bootloader_random.h"
#include "esp_mac.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "nvs-keys.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "psa/crypto.h"

enum { SCHEME = 0x386 };

static const char* const PARTITION = "seed";
static const char* const NAMESPACE = "seed";
static const char* const KEY = "seed";

_Static_assert(sizeof(nvs_sec_cfg_t) == NVS_KEYS_LENGTH, "eky and tky");

static bool hmac(const uint8_t* key, size_t key_length, const uint8_t* data,
				 size_t data_length, uint8_t digest[NVS_KEYS_HASH]) {
	psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
	psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
	psa_set_key_algorithm(&attributes, PSA_ALG_HMAC(PSA_ALG_SHA_256));
	psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
	psa_key_id_t id = 0;
	if (psa_import_key(&attributes, key, key_length, &id) != PSA_SUCCESS) {
		return false;
	}
	size_t length = 0;
	const psa_status_t status =
		psa_mac_compute(id, PSA_ALG_HMAC(PSA_ALG_SHA_256), data, data_length,
						digest, NVS_KEYS_HASH, &length);
	(void)psa_destroy_key(id);
	return status == PSA_SUCCESS && length == NVS_KEYS_HASH;
}

static esp_err_t wipe_encrypted_partition(void) {
	const esp_partition_t* partition = esp_partition_find_first(
		ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS,
		NVS_DEFAULT_PART_NAME);
	return partition == NULL
			   ? ESP_ERR_NOT_FOUND
			   : esp_partition_erase_range(partition, 0, partition->size);
}

static esp_err_t open_seed(nvs_handle_t* handle) {
	const esp_err_t result = nvs_flash_init_partition(PARTITION);
	return result != ESP_OK ? result
							: nvs_open_from_partition(PARTITION, NAMESPACE,
													  NVS_READWRITE, handle);
}

static esp_err_t read_seed(uint8_t seed[NVS_KEYS_SEED]) {
	nvs_handle_t handle = 0;
	esp_err_t result = open_seed(&handle);
	if (result != ESP_OK) {
		return result;
	}
	size_t length = NVS_KEYS_SEED;
	result = nvs_get_blob(handle, KEY, seed, &length);
	nvs_close(handle);
	return result == ESP_OK && length != NVS_KEYS_SEED
			   ? ESP_ERR_NVS_INVALID_LENGTH
			   : result;
}

static esp_err_t create_seed(uint8_t seed[NVS_KEYS_SEED]) {
	nvs_handle_t handle = 0;
	esp_err_t result = open_seed(&handle);
	if (result != ESP_OK) {
		return result;
	}
	bootloader_random_enable();
	esp_fill_random(seed, NVS_KEYS_SEED);
	bootloader_random_disable();
	result = nvs_set_blob(handle, KEY, seed, NVS_KEYS_SEED);
	if (result == ESP_OK) {
		result = nvs_commit(handle);
	}
	nvs_close(handle);
	return result;
}

static esp_err_t derive(esp_err_t result, uint8_t seed[NVS_KEYS_SEED],
						nvs_sec_cfg_t* keys) {
	uint8_t mac[NVS_KEYS_MAC];
	if (result == ESP_OK) {
		result = esp_efuse_mac_get_default(mac);
	}
	if (result == ESP_OK && !nvs_keys_derive(hmac, seed, mac, (uint8_t*)keys)) {
		result = ESP_FAIL;
	}
	memset(seed, 0, NVS_KEYS_SEED);
	return result;
}

static esp_err_t read_keys(const void* unused, nvs_sec_cfg_t* keys) {
	(void)unused;
	uint8_t seed[NVS_KEYS_SEED];
	return derive(read_seed(seed), seed, keys);
}

static esp_err_t create_keys(const void* unused, nvs_sec_cfg_t* keys) {
	(void)unused;
	uint8_t seed[NVS_KEYS_SEED];
	esp_err_t result = read_seed(seed);
	if (result == ESP_ERR_NVS_NOT_FOUND) {
		result = wipe_encrypted_partition();
		if (result == ESP_OK) {
			result = create_seed(seed);
		}
	}
	return derive(result, seed, keys);
}

esp_err_t nvs_seed_register(void) {
	nvs_sec_scheme_t scheme = {.scheme_id = SCHEME,
							   .nvs_flash_key_gen = create_keys,
							   .nvs_flash_read_cfg = read_keys};
	return nvs_flash_register_security_scheme(&scheme);
}
