#include "nvs-keys.h"

#include <CommonCrypto/CommonHMAC.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	const char* secret;
	const char* salt;
	const char* info;
	const char* output;
} Vector;

static const Vector VECTORS[] = {
	{"0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b",
	 "000102030405060708090a0b0c", "f0f1f2f3f4f5f6f7f8f9",
	 "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d"
	 "5"
	 "b887185865"},
	{"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f202122232"
	 "4"
	 "25262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f404142434445464748"
	 "494a4b4c4d4e4f",
	 "606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f808182838"
	 "4"
	 "85868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9fa0a1a2a3a4a5a6a7a8"
	 "a9aaabacadaeaf",
	 "b0b1b2b3b4b5b6b7b8b9babbbcbdbebfc0c1c2c3c4c5c6c7c8c9cacbcccdcecfd0d1d2d3d"
	 "4"
	 "d5d6d7d8d9dadbdcdddedfe0e1e2e3e4e5e6e7e8e9eaebecedeeeff0f1f2f3f4f5f6f7f8"
	 "f9fafbfcfdfeff",
	 "b11e398dc80327a1c8e7f78c596a49344f012eda2d4efad8a050cc4c19afa97c59045a99c"
	 "a"
	 "c7827271cb41c65e590e09da3275600c2f09b8367793a9aca3db71cc30c58179ec3e87c1"
	 "4c01d5c1f3434f1d87"},
	{"0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b", "", "",
	 "8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395f"
	 "a"
	 "a4b61a96c8"},
};

static bool hmac(const uint8_t* key, size_t key_length, const uint8_t* data,
				 size_t data_length, uint8_t digest[NVS_KEYS_HASH]) {
	CCHmac(kCCHmacAlgSHA256, key, key_length, data, data_length, digest);
	return true;
}

static size_t bytes(const char* text, uint8_t* out) {
	const size_t length = strlen(text) / 2;
	for (size_t index = 0; index < length; index++) {
		unsigned value = 0;
		(void)sscanf(text + index * 2, "%2x", &value);
		out[index] = (uint8_t)value;
	}
	return length;
}

int main(int count, char** arguments) {
	uint8_t secret[128];
	uint8_t salt[128];
	uint8_t info[128];
	uint8_t expected[128];
	uint8_t output[128];
	if (count == 3) {
		if (bytes(arguments[1], secret) != NVS_KEYS_SEED ||
			bytes(arguments[2], salt) != NVS_KEYS_MAC ||
			!nvs_keys_derive(hmac, secret, salt, output)) {
			return 2;
		}
		for (size_t index = 0; index < NVS_KEYS_LENGTH; index++) {
			printf("%02x", output[index]);
		}
		printf("\n");
		return 0;
	}
	for (size_t index = 0; index < sizeof(VECTORS) / sizeof(VECTORS[0]);
		 index++) {
		const Vector* vector = &VECTORS[index];
		const size_t secret_length = bytes(vector->secret, secret);
		const size_t salt_length = bytes(vector->salt, salt);
		const size_t info_length = bytes(vector->info, info);
		const size_t length = bytes(vector->output, expected);
		if (!hkdf(hmac, salt, salt_length, secret, secret_length, info,
				  info_length, output, length) ||
			memcmp(output, expected, length) != 0) {
			printf("RFC 5869 test case %zu differs\n", index + 1);
			return 1;
		}
	}
	printf("RFC 5869 test cases 1 to 3 match\n");
	return 0;
}
