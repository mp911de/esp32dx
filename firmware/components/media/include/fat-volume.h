#ifndef ESP386DX_FAT_VOLUME_H
#define ESP386DX_FAT_VOLUME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

enum {
	DISKVIEW_NAME = 37,
	DISKVIEW_READ_ONLY = 0x01,
	DISKVIEW_HIDDEN = 0x02,
	DISKVIEW_SYSTEM = 0x04,
	DISKVIEW_FOLDER = 0x10,
	DISKVIEW_ARCHIVE = 0x20,
};

typedef int (*diskview_read_at)(void* context, uint64_t offset, void* buffer,
								size_t length);
typedef int (*diskview_write_at)(void* context, uint64_t offset,
								 const void* buffer, size_t length);

typedef struct {
	char name[DISKVIEW_NAME];
	uint32_t size;
	uint8_t attributes;
	uint16_t year;
	uint8_t month;
	uint8_t day;
	uint8_t hour;
	uint8_t minute;
	uint8_t second;
} diskview_entry;

typedef int (*diskview_each)(void* context, const diskview_entry* entry);
typedef int (*diskview_sink)(void* context, const void* data, size_t length);
typedef int (*diskview_source)(void* context, void* buffer, size_t capacity,
							   size_t* got);

typedef struct diskview diskview;

diskview* diskview_open(diskview_read_at read_at, diskview_write_at write_at,
						void* context, uint64_t size, char* error,
						size_t error_size);
void diskview_close(diskview* view);

int diskview_list(diskview* view, const char* folder, diskview_each each,
				  void* context, char* error, size_t error_size);
int diskview_read(diskview* view, const char* file, uint64_t offset,
				  diskview_sink sink, void* context, char* error,
				  size_t error_size);
int diskview_write(diskview* view, const char* file, time_t modified,
				   bool replace, diskview_source source, void* context,
				   char* stored, char* error, size_t error_size);
int diskview_make_folder(diskview* view, const char* folder, time_t modified,
						 char* stored, char* error, size_t error_size);
int diskview_delete(diskview* view, const char* path, char* error,
					size_t error_size);
int diskview_rename(diskview* view, const char* path, const char* name,
					char* stored, char* error, size_t error_size);

#endif
