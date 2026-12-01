#include "furi.h"
#include "storage/storage.h"
#include "flipper_format.h"
#include "toolbox/crc32_calc.h"

#include <stdarg.h>

struct Storage {
    int dummy;
};

struct File {
    bool open;
};

struct FlipperFormat {
    int dummy;
};

static struct Storage mock_storage_singleton;
static char last_file_path[128];
static char last_file_content[4096];
static bool last_file_closed = false;

static char last_ff_output[8192];
static size_t last_ff_len = 0;
static int ff_write_call_count = 0;
static int ff_fail_at_call = -1;

static void ff_appendf(const char* fmt, ...) {
    if(last_ff_len >= sizeof(last_ff_output) - 1) return;
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(last_ff_output + last_ff_len, sizeof(last_ff_output) - last_ff_len, fmt, args);
    va_end(args);
    if(n > 0) {
        size_t avail = sizeof(last_ff_output) - 1 - last_ff_len;
        last_ff_len += ((size_t)n < avail) ? (size_t)n : avail;
    }
}

FuriString* furi_string_alloc(void) {
    FuriString* s = calloc(1, sizeof(FuriString));
    assert(s != NULL);
    s->cap = 64;
    s->data = calloc(1, s->cap);
    assert(s->data != NULL);
    return s;
}

void furi_string_free(FuriString* str) {
    if(!str) return;
    free(str->data);
    free(str);
}

void furi_string_reset(FuriString* str) {
    if(!str) return;
    str->len = 0;
    str->data[0] = '\0';
}

void furi_string_cat_str(FuriString* str, const char* cstr) {
    if(!str || !cstr) return;
    size_t add = strlen(cstr);
    if(str->len + add + 1 > str->cap) {
        size_t new_cap = (str->len + add + 1) * 2;
        char* p = realloc(str->data, new_cap);
        assert(p != NULL);
        str->data = p;
        str->cap = new_cap;
    }
    memcpy(str->data + str->len, cstr, add + 1);
    str->len += add;
}

const char* furi_string_get_cstr(const FuriString* str) {
    return str ? str->data : "";
}

void* furi_record_open(const char* name) {
    UNUSED(name);
    return &mock_storage_singleton;
}

void furi_record_close(const char* name) {
    UNUSED(name);
}

bool storage_common_mkdir(Storage* storage, const char* path) {
    UNUSED(storage);
    UNUSED(path);
    return true;
}

File* storage_file_alloc(Storage* storage) {
    UNUSED(storage);
    return calloc(1, sizeof(File));
}

void storage_file_free(File* file) {
    free(file);
}

bool storage_file_open(File* file, const char* path, int access_mode, int open_mode) {
    UNUSED(access_mode);
    UNUSED(open_mode);
    if(!file || !path) return false;
    snprintf(last_file_path, sizeof(last_file_path), "%s", path);
    last_file_content[0] = '\0';
    last_file_closed = false;
    file->open = true;
    return true;
}

bool storage_file_close(File* file) {
    if(!file) return false;
    file->open = false;
    last_file_closed = true;
    return true;
}

size_t storage_file_write(File* file, const void* buff, size_t bytes_to_write) {
    if(!file || !file->open || !buff) return 0;
    size_t copy = bytes_to_write;
    if(copy >= sizeof(last_file_content)) {
        copy = sizeof(last_file_content) - 1;
    }
    memcpy(last_file_content, buff, copy);
    last_file_content[copy] = '\0';
    return bytes_to_write;
}

const char* mock_storage_last_path(void) {
    return last_file_path;
}

const char* mock_storage_last_content(void) {
    return last_file_content;
}

bool mock_storage_last_closed(void) {
    return last_file_closed;
}

void mock_storage_reset(void) {
    last_file_path[0] = '\0';
    last_file_content[0] = '\0';
    last_file_closed = false;
}

FlipperFormat* flipper_format_file_alloc(Storage* storage) {
    UNUSED(storage);
    return calloc(1, sizeof(FlipperFormat));
}

void flipper_format_free(FlipperFormat* ff) {
    free(ff);
}

bool flipper_format_file_open_always(FlipperFormat* ff, const char* path) {
    UNUSED(ff);
    UNUSED(path);
    last_ff_output[0] = '\0';
    last_ff_len = 0;
    ff_write_call_count = 0;
    return true;
}

static bool ff_next_call_ok(void) {
    ff_write_call_count++;
    if(ff_fail_at_call > 0 && ff_write_call_count == ff_fail_at_call) {
        return false;
    }
    return true;
}

bool flipper_format_write_header_cstr(FlipperFormat* ff, const char* filetype, uint32_t version) {
    UNUSED(ff);
    if(!ff_next_call_ok()) return false;
    ff_appendf("Filetype: %s\nVersion: %lu\n", filetype, (unsigned long)version);
    return true;
}

bool flipper_format_write_uint32(
    FlipperFormat* ff,
    const char* key,
    const uint32_t* data,
    uint32_t data_size) {
    UNUSED(ff);
    if(!ff_next_call_ok()) return false;
    ff_appendf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) {
        ff_appendf(" %lu", (unsigned long)data[i]);
    }
    ff_appendf("\n");
    return true;
}

bool flipper_format_write_int32(
    FlipperFormat* ff,
    const char* key,
    const int32_t* data,
    uint32_t data_size) {
    UNUSED(ff);
    if(!ff_next_call_ok()) return false;
    ff_appendf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) {
        ff_appendf(" %ld", (long)data[i]);
    }
    ff_appendf("\n");
    return true;
}

bool flipper_format_write_string_cstr(FlipperFormat* ff, const char* key, const char* data) {
    UNUSED(ff);
    if(!ff_next_call_ok()) return false;
    ff_appendf("%s: %s\n", key, data);
    return true;
}

bool flipper_format_write_hex(
    FlipperFormat* ff,
    const char* key,
    const uint8_t* data,
    uint32_t data_size) {
    UNUSED(ff);
    if(!ff_next_call_ok()) return false;
    ff_appendf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) {
        ff_appendf(" %02X", data[i]);
    }
    ff_appendf("\n");
    return true;
}

const char* mock_ff_last_output(void) {
    return last_ff_output;
}

void mock_ff_fail_on_write_call(int call_number) {
    ff_fail_at_call = call_number;
}

void mock_ff_reset(void) {
    last_ff_output[0] = '\0';
    last_ff_len = 0;
    ff_write_call_count = 0;
    ff_fail_at_call = -1;
}

uint32_t crc32_calc_buffer(uint32_t crc, const void* buffer, size_t size) {
    const uint8_t* p = (const uint8_t*)buffer;
    crc = ~crc;
    for(size_t i = 0; i < size; i++) {
        crc ^= p[i];
        for(int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
        }
    }
    return ~crc;
}
