#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <storage/storage.h>

typedef struct FlipperFormat FlipperFormat;

FlipperFormat* flipper_format_file_alloc(Storage* storage);
void flipper_format_free(FlipperFormat* ff);
bool flipper_format_file_open_always(FlipperFormat* ff, const char* path);
bool flipper_format_write_header_cstr(FlipperFormat* ff, const char* filetype, uint32_t version);
bool flipper_format_write_uint32(
    FlipperFormat* ff,
    const char* key,
    const uint32_t* data,
    uint32_t data_size);
bool flipper_format_write_int32(
    FlipperFormat* ff,
    const char* key,
    const int32_t* data,
    uint32_t data_size);
bool flipper_format_write_string_cstr(FlipperFormat* ff, const char* key, const char* data);
bool flipper_format_write_hex(
    FlipperFormat* ff,
    const char* key,
    const uint8_t* data,
    uint32_t data_size);

// Test inspection helpers
const char* mock_ff_last_output(void);
void mock_ff_fail_on_write_call(int call_number);
void mock_ff_reset(void);
