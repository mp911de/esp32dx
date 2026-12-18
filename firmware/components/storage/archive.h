#ifndef ESP386DX_ARCHIVE_H
#define ESP386DX_ARCHIVE_H

#include <stddef.h>

enum {
	ARCHIVE_WORK_BYTES = 640 * 1024,
	ARCHIVE_COPY_BYTES = 16384,
	ARCHIVE_BLOCK_HEADER = 16
};

#define ARCHIVE_PSRAM_BYTES(header) \
	((size_t)ARCHIVE_WORK_BYTES + ARCHIVE_COPY_BYTES + 2 * (size_t)(header))

int archive_zip(const char* folder_or_file, const char* zip_path, char* error,
				size_t error_size);
int archive_unzip(const char* zip_path, const char* target_folder, char* error,
				  size_t error_size);

#endif
