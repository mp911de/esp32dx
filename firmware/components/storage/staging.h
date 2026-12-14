#pragma once

#include <dirent.h>
#include <stdbool.h>
#include <sys/stat.h>

typedef enum {
	STAGE_COPIED,
	STAGE_INVALID_SOURCE,
	STAGE_OPEN_FAILED,
	STAGE_COPY_FAILED
} StageCopyResult;

bool storage_stat_source(const char* path, struct stat* info);
char* storage_child_path(const char* folder, const char* name);
const char* storage_next_entry_name(DIR* dir);
StageCopyResult storage_stage_file(const char* source, const char* stage);
bool storage_remove_stage(const char* path);
