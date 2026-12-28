#include "nvs-keys.h"

#include <string.h>

static const char INFO[] = "esp386dx nvs xts v1";

bool hkdf(NvsKeysHmac hmac, const uint8_t* salt, size_t salt_length,
		  const uint8_t* secret, size_t secret_length, const uint8_t* info,
		  size_t info_length, uint8_t* output, size_t output_length) {
	uint8_t key[NVS_KEYS_HASH];
	uint8_t block[NVS_KEYS_HASH + NVS_KEYS_INFO_MAX + 1];
	if (info_length > NVS_KEYS_INFO_MAX ||
		output_length > 255 * (size_t)NVS_KEYS_HASH ||
		!hmac(salt, salt_length, secret, secret_length, key)) {
		return false;
	}
	size_t previous = 0;
	bool derived = true;
	for (uint8_t counter = 1; derived && output_length > 0; counter++) {
		memcpy(block + previous, info, info_length);
		block[previous + info_length] = counter;
		derived =
			hmac(key, sizeof(key), block, previous + info_length + 1, block);
		previous = NVS_KEYS_HASH;
		const size_t taken =
			output_length < NVS_KEYS_HASH ? output_length : NVS_KEYS_HASH;
		if (derived) {
			memcpy(output, block, taken);
		}
		output += taken;
		output_length -= taken;
	}
	memset(key, 0, sizeof(key));
	memset(block, 0, sizeof(block));
	return derived;
}

bool nvs_keys_derive(NvsKeysHmac hmac, const uint8_t seed[NVS_KEYS_SEED],
					 const uint8_t mac[NVS_KEYS_MAC],
					 uint8_t keys[NVS_KEYS_LENGTH]) {
	return hkdf(hmac, mac, NVS_KEYS_MAC, seed, NVS_KEYS_SEED,
				(const uint8_t*)INFO, sizeof(INFO) - 1, keys, NVS_KEYS_LENGTH);
}
