#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

FILE* storage_test_fopen(const char* path, const char* mode);
char* storage_test_realpath(const char* path, char* resolved);
int storage_test_stat(const char* path, struct stat* details);

#define fopen storage_test_fopen
#define realpath storage_test_realpath
#define stat(path, details) storage_test_stat(path, details)
