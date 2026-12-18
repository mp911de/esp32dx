#pragma once

#include <stdio.h>

int storage_test_fileno(FILE* stream);

#undef fileno
#define fileno storage_test_fileno
