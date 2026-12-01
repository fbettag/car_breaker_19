#pragma once

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UNUSED(x) ((void)(x))
#define COUNT_OF(x) (sizeof(x) / sizeof((x)[0]))
#define furi_assert(x) assert(x)
#define furi_check(x) assert(x)
#define FURI_LOG_E(tag, ...) ((void)(tag))
#define FURI_LOG_W(tag, ...) ((void)(tag))
#define FURI_LOG_I(tag, ...) ((void)(tag))
#define FURI_LOG_D(tag, ...) ((void)(tag))

#define RECORD_STORAGE "storage"

typedef struct {
    char* data;
    size_t len;
    size_t cap;
} FuriString;

FuriString* furi_string_alloc(void);
void furi_string_free(FuriString* str);
void furi_string_reset(FuriString* str);
void furi_string_cat_str(FuriString* str, const char* cstr);
const char* furi_string_get_cstr(const FuriString* str);

void* furi_record_open(const char* name);
void furi_record_close(const char* name);
