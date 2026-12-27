#ifndef ESP386DX_EXCHANGE_DISC_H
#define ESP386DX_EXCHANGE_DISC_H

#include <stddef.h>
#include <stdint.h>

enum {
	EXCHANGE_MAX_ENTRIES = 2048,
	EXCHANGE_MAX_FOLDERS = 64,
	EXCHANGE_NAME_BYTES = 32768,
	EXCHANGE_ENTRY_BYTES = 64,
	EXCHANGE_SECTOR = 2048,
	EXCHANGE_AHEAD_BYTES = 16384,
	EXCHANGE_AHEAD_ALIGN = 64,
	EXCHANGE_RECORD_BYTES = 48,
	EXCHANGE_DOTS_BYTES = 68,
	EXCHANGE_PATH_RECORD_BYTES = 17
};

#define EXCHANGE_METADATA_BYTES                                        \
	((size_t)(2 +                                                      \
			  2 * (EXCHANGE_MAX_FOLDERS * EXCHANGE_PATH_RECORD_BYTES / \
					   EXCHANGE_SECTOR +                               \
				   1) +                                                \
			  EXCHANGE_MAX_FOLDERS +                                   \
			  (EXCHANGE_MAX_FOLDERS * EXCHANGE_DOTS_BYTES +            \
			   EXCHANGE_MAX_ENTRIES * EXCHANGE_RECORD_BYTES +          \
			   EXCHANGE_SECTOR - EXCHANGE_RECORD_BYTES) /              \
				  (EXCHANGE_SECTOR - EXCHANGE_RECORD_BYTES + 1)) *     \
	 EXCHANGE_SECTOR)
#define EXCHANGE_PSRAM_BYTES(header)                                        \
	((size_t)EXCHANGE_MAX_ENTRIES * 3 / 2 * EXCHANGE_ENTRY_BYTES +          \
	 EXCHANGE_NAME_BYTES + EXCHANGE_METADATA_BYTES + EXCHANGE_AHEAD_BYTES + \
	 EXCHANGE_AHEAD_ALIGN + ((size_t)EXCHANGE_MAX_ENTRIES + 4) * (header))

typedef struct ExchangeDisc ExchangeDisc;

ExchangeDisc* exchange_disc_open(const char* folder, char* error,
								 size_t error_size);
uint32_t exchange_disc_sectors(const ExchangeDisc* disc);
int exchange_disc_read(ExchangeDisc* disc, uint32_t sector, uint8_t* data,
					   uint32_t count);
void exchange_disc_close(ExchangeDisc* disc);

int exchange_iso_build(const char* folder, const char* iso_path, char* error,
					   size_t error_size);

#endif
