#pragma once

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <utime.h>

#include "storage.h"

FILE* storage_fopen(const char* path, const char* mode);
int storage_fclose(FILE* stream);
FILE* storage_freopen(const char* path, const char* mode, FILE* stream);
size_t storage_fread(void* data, size_t size, size_t count, FILE* file);
size_t storage_fwrite(const void* data, size_t size, size_t count, FILE* file);
int storage_fseek(FILE* file, long offset, int whence);
int storage_fseeko(FILE* file, off_t offset, int whence);
long storage_ftell(FILE* file);
off_t storage_ftello(FILE* file);
int storage_fflush(FILE* file);
int storage_open(const char* path, int flags, mode_t mode);
int storage_open_existing(const char* path, int flags);
int storage_close(int descriptor);
ssize_t storage_read(int descriptor, void* data, size_t size);
ssize_t storage_write(int descriptor, const void* data, size_t size);
off_t storage_lseek(int descriptor, off_t offset, int whence);
int storage_fstat(int descriptor, struct stat* details);
int storage_ftruncate(int descriptor, off_t length);
int storage_fsync(int descriptor);
int storage_stat(const char* path, struct stat* details);
int storage_unlink(const char* path);
int storage_remove(const char* path);
int storage_rename(const char* from, const char* to);
int storage_mkdir(const char* path, mode_t mode);
int storage_rmdir(const char* path);
int storage_utime(const char* path, const struct utimbuf* times);
DIR* storage_opendir(const char* path);
struct dirent* storage_readdir(DIR* folder);
int storage_closedir(DIR* folder);

#ifndef STORAGE_IO_IMPLEMENTATION
#define fopen storage_fopen
#define fclose storage_fclose
#define freopen storage_freopen
#define fread storage_fread
#define fwrite storage_fwrite
#define fseek storage_fseek
#define fseeko storage_fseeko
#define ftell storage_ftell
#define ftello storage_ftello
#define fflush storage_fflush
#define STORAGE_OPEN_SELECT(_1, _2, _3, NAME, ...) NAME
#define open(...)                                                         \
	STORAGE_OPEN_SELECT(__VA_ARGS__, storage_open, storage_open_existing, \
						unused)(__VA_ARGS__)
#define close storage_close
#define read storage_read
#define write storage_write
#define lseek storage_lseek
#define fstat storage_fstat
#define ftruncate storage_ftruncate
#define fsync storage_fsync
#define stat(path, details) storage_stat(path, details)
#define unlink storage_unlink
#define remove storage_remove
#define rename storage_rename
#define mkdir storage_mkdir
#define rmdir storage_rmdir
#define utime storage_utime
#define opendir storage_opendir
#define readdir storage_readdir
#define closedir storage_closedir
#endif
