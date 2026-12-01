#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Storage Storage;
typedef struct File File;

#define FSAM_WRITE 1
#define FSOM_CREATE_ALWAYS 1

bool storage_common_mkdir(Storage* storage, const char* path);
File* storage_file_alloc(Storage* storage);
void storage_file_free(File* file);
bool storage_file_open(File* file, const char* path, int access_mode, int open_mode);
bool storage_file_close(File* file);
size_t storage_file_write(File* file, const void* buff, size_t bytes_to_write);

// Test inspection helpers
const char* mock_storage_last_path(void);
const char* mock_storage_last_content(void);
bool mock_storage_last_closed(void);
void mock_storage_reset(void);
