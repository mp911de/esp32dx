#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	NVS_KEYS_HASH = 32,
	NVS_KEYS_SEED = 32,
	NVS_KEYS_MAC = 6,
	NVS_KEYS_LENGTH = 64,
	NVS_KEYS_INFO_MAX = 80,
};

typedef bool (*NvsKeysHmac)(const uint8_t* key, size_t key_length,
							const uint8_t* data, size_t data_length,
							uint8_t digest[NVS_KEYS_HASH]);

bool hkdf(NvsKeysHmac hmac, const uint8_t* salt, size_t salt_length,
		  const uint8_t* secret, size_t secret_length, const uint8_t* info,
		  size_t info_length, uint8_t* output, size_t output_length);
bool nvs_keys_derive(NvsKeysHmac hmac, const uint8_t seed[NVS_KEYS_SEED],
					 const uint8_t mac[NVS_KEYS_MAC],
					 uint8_t keys[NVS_KEYS_LENGTH]);
