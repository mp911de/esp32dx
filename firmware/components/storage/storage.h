#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>

enum { STORAGE_IO_CHUNK = 16384 };

typedef struct {
	uint64_t operations;
	uint64_t bytes;
	uint32_t largest_io;
} StorageStats;

typedef struct {
	uint32_t retries;
	uint32_t saved_reads;
	uint32_t failures;
	uint32_t last_code;
	uint32_t last_sector;
	uint32_t last_uptime_ms;
} StorageErrors;

typedef int StorageAttempt(void* context);
typedef struct StorageHold StorageHold;
typedef struct StorageReader StorageReader;

typedef enum {
	STORAGE_CARD_READY,
	STORAGE_CARD_ABSENT,
	STORAGE_CARD_UNREADABLE
} StorageCard;

int storage_init(const char* path);
int storage_device_start(void);
const char* storage_root(void);
bool storage_public_path(const char* path);
bool storage_same_path(const char* a, const char* b);
bool storage_same_name(const char* a, const char* b);
bool storage_writing(const char* path);
const char* storage_status(void);
bool storage_available(void);
bool storage_last_read(const char* disk, uint32_t* lba);
StorageCard storage_card(uint64_t* total_bytes, uint64_t* free_bytes);
int storage_retry(void);
bool storage_active(char* name, size_t capacity);
int storage_choose(const char* name);
void storage_unavailable(const char* problem);
void storage_lock(void);
void storage_unlock(void);
StorageStats storage_stats(void);
StorageErrors storage_errors(void);
int storage_card_transfer(StorageAttempt* attempt, void* context,
						  uint32_t sector, bool writing);
bool storage_accessed(void);
StorageHold* storage_hold(const char* path);
StorageHold* storage_reserve(const char* path);
FILE* storage_open_reserved(StorageHold* owner, const char* mode);
int storage_publish(StorageHold* owner, const char* stage, const char* backup,
					bool* replaced);
int storage_restore(StorageHold* owner, const char* stage, const char* backup,
					bool replaced);
void storage_release(StorageHold* hold);
StorageReader* storage_reader_open(const char* path);
int storage_reader_stat(StorageReader* reader, struct stat* details);
ssize_t storage_reader_read(StorageReader* reader, off_t offset, void* data,
							size_t size);
void storage_reader_close(StorageReader* reader);

void* storage_startup_checkpoint(void);
void storage_startup_rollback(void* checkpoint);
