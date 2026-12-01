#pragma once

#include "car_breaker_audit.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CAR_BREAKER_MAX_PULSES 512
#define CAR_BREAKER_MAX_FRAMES 512
#define CAR_BREAKER_MIN_PULSES 32
#define CAR_BREAKER_PACKET_GAP_US 4000
#define CAR_BREAKER_MAX_PULSE_US 30000
#define CAR_BREAKER_ROLLING_WINDOW_MS 2500
#define CAR_BREAKER_ROLLBACK_GAP_MS 8000
#define CAR_BREAKER_ROLLING_SEQUENCE_LEN 5
#define CAR_BREAKER_MIN_FRAME_BITS 40
#define CAR_BREAKER_MAX_FRAME_BITS 160
#define CAR_BREAKER_MIN_FRAME_DURATION_US 3000
#define CAR_BREAKER_MAX_FRAME_DURATION_US 14000
#define CAR_BREAKER_CONSISTENCY_TOLERANCE_PERCENT 18
#define CAR_BREAKER_MAX_BIT_COUNT (CAR_BREAKER_MAX_PULSES / 2)
#define CAR_BREAKER_HITAG2_MIN_BITS 100
#define CAR_BREAKER_HITAG2_MAX_BITS 128
#define CAR_BREAKER_HITAG2_WINDOW 16
#define CAR_BREAKER_HITAG2_MIN_SAMPLES 4
#define CAR_BREAKER_HITAG2_ENTROPY_WARN 7.0f
#define CAR_BREAKER_HITAG2_ENTROPY_CRIT 4.0f

typedef struct {
    uint32_t uid;
    uint16_t counter_low;
    uint8_t button;
    uint32_t keystream;
    uint8_t pad_bits;
    uint8_t checksum;
    bool checksum_valid;
} CarBreakerHitag2Decoded;

typedef struct {
    uint32_t keystream;
    uint16_t counter_low;
} CarBreakerHitag2Sample;

typedef struct {
    uint32_t timestamp_ms;
    uint32_t hash;
    uint16_t pulse_count;
    uint16_t approx_bits;
    uint32_t duration_us;
    uint8_t preset_index;
    bool hitag2_decoded;
    bool hitag2_checksum_valid;
    uint32_t hitag2_uid;
    uint16_t hitag2_counter_low;
    uint8_t hitag2_button;
    uint32_t hitag2_keystream;
} CarBreakerFrame;

typedef struct {
    CarBreakerFrame frames[CAR_BREAKER_MAX_FRAMES];
    size_t count;
} CarBreakerSession;

typedef struct {
    bool static_code_detected;
    uint32_t static_hash;
    uint32_t static_first_ms;
    uint32_t static_second_ms;
    bool rollback_detected;
    uint32_t rollback_hash;
    uint32_t rollback_gap_ms;
    bool rolling_pwn_detected;
    uint32_t rolling_window_ms;
    bool hitag2_activity;
    bool hitag2_entropy_low;
    bool hitag2_entropy_critical;
    bool hitag2_keystream_repeat;
    bool hitag2_counter_regression;
    bool hitag2_key_exposure_risk;
    uint8_t hitag2_window_size;
    uint16_t hitag2_uid_frame_count;
    uint32_t hitag2_uid;
    uint16_t hitag2_last_counter;
    uint32_t hitag2_last_keystream;
    float hitag2_entropy_bits_per_byte;
} CarBreakerAnalysis;

/** Heap-resident scratch buffers so SubGhzWorker never allocates large arrays on stack. */
typedef struct {
    uint8_t hitag2_bits[CAR_BREAKER_MAX_BIT_COUNT];
    uint16_t hitag2_hist[256];
    CarBreakerHitag2Sample hitag2_samples[CAR_BREAKER_HITAG2_WINDOW];
    CarBreakerAnalysis analysis_tmp;
} CarBreakerAnalysisScratch;

/** Jitter-tolerant CRC32 pulse hash (quantized relative to mean pulse duration). */
uint32_t car_breaker_hash_pulses(const CarBreakerPulse* pulses, size_t count);

bool car_breaker_frame_is_valid(const CarBreakerFrame* frame);

bool car_breaker_frames_consistent(
    const CarBreakerFrame* reference,
    const CarBreakerFrame* candidate);

bool car_breaker_try_decode_hitag2(
    CarBreakerFrame* frame,
    const CarBreakerPulse* pulses,
    uint16_t pulse_count,
    CarBreakerAnalysisScratch* scratch);

float car_breaker_compute_entropy_bits_per_byte(const uint16_t* hist, uint16_t total_bytes);

void car_breaker_recompute_analysis(
    const CarBreakerSession* session,
    CarBreakerAnalysis* out,
    CarBreakerAnalysisScratch* scratch);

/** Safe bounded snprintf appender; never underflows *remaining or writes past end. */
void car_breaker_appendf(char** ptr, size_t* remaining, const char* fmt, ...);
