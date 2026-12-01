#pragma once

#include <stddef.h>
#include <stdint.h>

uint32_t crc32_calc_buffer(uint32_t crc, const void* buffer, size_t size);
