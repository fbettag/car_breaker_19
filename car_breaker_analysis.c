#include "car_breaker_analysis.h"

#include <toolbox/crc32_calc.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static uint32_t car_breaker_percent_delta(uint32_t baseline, uint32_t value) {
    if(baseline == 0) return UINT32_MAX;
    uint32_t diff = (baseline > value) ? (baseline - value) : (value - baseline);
    return (diff * 100u) / baseline;
}

static float car_breaker_log2_approx(float value) {
    if(value <= 0.0f) {
        return 0.0f;
    }
    return logf(value) / 0.6931471805599453f;
}

static uint64_t car_breaker_bits_to_value_msb(const uint8_t* bits, size_t count) {
    uint64_t value = 0;
    for(size_t i = 0; i < count; i++) {
        value = (value << 1) | (bits[i] ? 1u : 0u);
    }
    return value;
}

static uint64_t car_breaker_bits_to_value_lsb(const uint8_t* bits, size_t count) {
    uint64_t value = 0;
    for(size_t i = 0; i < count; i++) {
        if(bits[i]) {
            value |= (1ULL << i);
        }
    }
    return value;
}

uint32_t car_breaker_hash_pulses(const CarBreakerPulse* pulses, size_t count) {
    if(!pulses || count == 0) return 0;

    uint64_t total_us = 0;
    for(size_t i = 0; i < count; i++) {
        total_us += pulses[i].duration;
    }
    uint64_t avg_us = total_us / count;
    if(avg_us == 0) avg_us = 1;

    // Quantize each pulse relative to the frame's mean pulse width in quarter-mean
    // steps (tolerates ~12.5% per-pulse RF timing jitter while keeping distinct
    // short/long Manchester/PWM bit sequences distinct).
    uint32_t crc = 0;
    for(size_t i = 0; i < count; i++) {
        uint64_t scaled = ((uint64_t)pulses[i].duration * 4u + (avg_us / 2u)) / avg_us;
        uint8_t bucket = (scaled > 255u) ? 255u : (uint8_t)scaled;
        uint8_t sym[2] = {pulses[i].level ? 1u : 0u, bucket};
        crc = crc32_calc_buffer(crc, sym, sizeof(sym));
    }
    return crc;
}

bool car_breaker_frame_is_valid(const CarBreakerFrame* frame) {
    if(!frame) return false;
    if(frame->approx_bits < CAR_BREAKER_MIN_FRAME_BITS ||
       frame->approx_bits > CAR_BREAKER_MAX_FRAME_BITS) {
        return false;
    }
    if(frame->duration_us < CAR_BREAKER_MIN_FRAME_DURATION_US ||
       frame->duration_us > CAR_BREAKER_MAX_FRAME_DURATION_US) {
        return false;
    }
    return true;
}

bool car_breaker_frames_consistent(
    const CarBreakerFrame* reference,
    const CarBreakerFrame* candidate) {
    if(!reference || !candidate) return false;
    if(!car_breaker_frame_is_valid(reference) || !car_breaker_frame_is_valid(candidate)) {
        return false;
    }
    if(reference->preset_index != candidate->preset_index) {
        return false;
    }

    uint32_t duration_delta =
        car_breaker_percent_delta(reference->duration_us, candidate->duration_us);
    uint32_t bit_delta = car_breaker_percent_delta(reference->approx_bits, candidate->approx_bits);

    if(duration_delta > CAR_BREAKER_CONSISTENCY_TOLERANCE_PERCENT) return false;
    if(bit_delta > CAR_BREAKER_CONSISTENCY_TOLERANCE_PERCENT) return false;
    return true;
}

static bool car_breaker_extract_hitag2_bits(
    const CarBreakerPulse* pulses,
    uint16_t pulse_count,
    uint8_t* bit_buffer,
    size_t* bit_count_out) {
    if(pulse_count < CAR_BREAKER_HITAG2_MIN_BITS * 2 || (pulse_count % 2) != 0 ||
       pulse_count > CAR_BREAKER_MAX_BIT_COUNT * 2) {
        return false;
    }

    uint64_t duration_total = 0;
    for(uint16_t i = 0; i < pulse_count; i++) {
        duration_total += pulses[i].duration;
    }
    if(duration_total == 0) {
        return false;
    }

    uint32_t avg_half = (uint32_t)(duration_total / pulse_count);
    if(avg_half < 80 || avg_half > 3000) {
        return false;
    }
    uint32_t min_allowed = (avg_half > 40) ? (avg_half - avg_half / 2) : 0;
    uint32_t max_allowed = avg_half + avg_half / 2 + 150;

    size_t bits_written = 0;
    for(uint16_t i = 0; i + 1 < pulse_count; i += 2) {
        const CarBreakerPulse* first = &pulses[i];
        const CarBreakerPulse* second = &pulses[i + 1];

        if(first->level == second->level) {
            return false;
        }

        if(first->duration < min_allowed || first->duration > max_allowed ||
           second->duration < min_allowed || second->duration > max_allowed) {
            return false;
        }

        if(bits_written >= CAR_BREAKER_MAX_BIT_COUNT) {
            return false;
        }

        if(first->level == 1 && second->level == 0) {
            bit_buffer[bits_written++] = 1;
        } else if(first->level == 0 && second->level == 1) {
            bit_buffer[bits_written++] = 0;
        } else {
            return false;
        }
    }

    if(bits_written < CAR_BREAKER_HITAG2_MIN_BITS || bits_written > CAR_BREAKER_HITAG2_MAX_BITS) {
        return false;
    }

    *bit_count_out = bits_written;
    return true;
}

static bool car_breaker_parse_hitag2_from_offset(
    const uint8_t* bits,
    size_t available_bits,
    CarBreakerHitag2Decoded* decoded) {
    if(available_bits < 104) {
        return false;
    }

    uint16_t sync = (uint16_t)car_breaker_bits_to_value_msb(bits, 16);
    if(!(sync == 0x0001u || sync == 0x5555u || sync == 0xAAAAu)) {
        return false;
    }

    const uint8_t* payload = bits + 16;
    const size_t payload_bits = 88;

    uint32_t uid = (uint32_t)car_breaker_bits_to_value_msb(payload, 32);
    uint8_t button = (uint8_t)car_breaker_bits_to_value_msb(payload + 32, 4);
    uint16_t counter_low = (uint16_t)car_breaker_bits_to_value_msb(payload + 36, 10);
    uint32_t keystream = (uint32_t)car_breaker_bits_to_value_lsb(payload + 46, 32);
    uint8_t pad_bits = (uint8_t)car_breaker_bits_to_value_msb(payload + 78, 2);
    uint8_t checksum = (uint8_t)car_breaker_bits_to_value_msb(payload + 80, 8);

    uint8_t payload_bytes[11] = {0};
    for(size_t i = 0; i < payload_bits; i++) {
        size_t byte_idx = i / 8;
        payload_bytes[byte_idx] = (payload_bytes[byte_idx] << 1) | (payload[i] ? 1u : 0u);
    }

    uint8_t calculated = 0;
    for(size_t i = 0; i < 10; i++) {
        calculated ^= payload_bytes[i];
    }

    decoded->uid = uid;
    decoded->button = button;
    decoded->counter_low = counter_low;
    decoded->keystream = keystream;
    decoded->pad_bits = pad_bits;
    decoded->checksum = checksum;
    decoded->checksum_valid = (pad_bits == 0b10u) && (calculated == checksum);

    return true;
}

bool car_breaker_try_decode_hitag2(
    CarBreakerFrame* frame,
    const CarBreakerPulse* pulses,
    uint16_t pulse_count,
    CarBreakerAnalysisScratch* scratch) {
    if(!frame || !pulses || !scratch || pulse_count < CAR_BREAKER_HITAG2_MIN_BITS * 2) {
        return false;
    }

    memset(scratch->hitag2_bits, 0, sizeof(scratch->hitag2_bits));
    size_t bit_count = 0;
    if(!car_breaker_extract_hitag2_bits(pulses, pulse_count, scratch->hitag2_bits, &bit_count)) {
        return false;
    }

    for(size_t offset = 0; offset + 104 <= bit_count; offset++) {
        CarBreakerHitag2Decoded decoded = {0};
        if(car_breaker_parse_hitag2_from_offset(
               &scratch->hitag2_bits[offset], bit_count - offset, &decoded)) {
            frame->hitag2_decoded = true;
            frame->hitag2_checksum_valid = decoded.checksum_valid;
            frame->hitag2_uid = decoded.uid;
            frame->hitag2_counter_low = decoded.counter_low;
            frame->hitag2_button = decoded.button;
            frame->hitag2_keystream = decoded.keystream;
            return true;
        }
    }

    return false;
}

float car_breaker_compute_entropy_bits_per_byte(const uint16_t* hist, uint16_t total_bytes) {
    if(!hist || total_bytes == 0) {
        return 0.0f;
    }
    float entropy = 0.0f;
    for(uint16_t i = 0; i < 256; i++) {
        if(hist[i] == 0) continue;
        float probability = (float)hist[i] / (float)total_bytes;
        entropy -= probability * car_breaker_log2_approx(probability);
    }
    return entropy;
}

void car_breaker_recompute_analysis(
    const CarBreakerSession* session,
    CarBreakerAnalysis* out,
    CarBreakerAnalysisScratch* scratch) {
    if(!session || !out || !scratch) return;

    CarBreakerAnalysis* updated = &scratch->analysis_tmp;
    memset(updated, 0, sizeof(*updated));
    memset(scratch->hitag2_samples, 0, sizeof(scratch->hitag2_samples));
    size_t hitag2_sample_count = 0;
    bool hitag2_uid_set = false;
    uint32_t hitag2_uid = 0;
    uint16_t hitag2_uid_frame_count = 0;

    for(size_t idx = 0; idx < session->count; idx++) {
        const CarBreakerFrame* frame = &session->frames[idx];
        const bool frame_valid = car_breaker_frame_is_valid(frame);

        if(frame->hitag2_decoded && frame->hitag2_checksum_valid) {
            if(!hitag2_uid_set) {
                hitag2_uid = frame->hitag2_uid;
                hitag2_uid_set = true;
            }
            if(frame->hitag2_uid == hitag2_uid) {
                hitag2_uid_frame_count++;
                if(hitag2_sample_count == CAR_BREAKER_HITAG2_WINDOW) {
                    memmove(
                        &scratch->hitag2_samples[0],
                        &scratch->hitag2_samples[1],
                        (CAR_BREAKER_HITAG2_WINDOW - 1) * sizeof(CarBreakerHitag2Sample));
                    hitag2_sample_count--;
                }
                scratch->hitag2_samples[hitag2_sample_count].keystream = frame->hitag2_keystream;
                scratch->hitag2_samples[hitag2_sample_count].counter_low =
                    frame->hitag2_counter_low;
                hitag2_sample_count++;
            }
        }

        if(!updated->rolling_pwn_detected && (idx + 1u) >= CAR_BREAKER_ROLLING_SEQUENCE_LEN &&
           frame_valid) {
            size_t start_idx = idx + 1 - CAR_BREAKER_ROLLING_SEQUENCE_LEN;
            const CarBreakerFrame* start_frame = &session->frames[start_idx];
            if(car_breaker_frame_is_valid(start_frame)) {
                uint32_t window = frame->timestamp_ms - start_frame->timestamp_ms;
                if(window <= CAR_BREAKER_ROLLING_WINDOW_MS) {
                    bool consistent = true;
                    bool unique_hashes = true;

                    for(size_t i = start_idx; i <= idx && consistent; i++) {
                        const CarBreakerFrame* candidate = &session->frames[i];
                        if(!car_breaker_frames_consistent(start_frame, candidate)) {
                            consistent = false;
                        }
                    }

                    if(consistent) {
                        for(size_t i = start_idx; i < idx && unique_hashes; i++) {
                            for(size_t j = i + 1; j <= idx && unique_hashes; j++) {
                                if(session->frames[i].hash == session->frames[j].hash) {
                                    unique_hashes = false;
                                }
                            }
                        }
                    }

                    if(consistent && unique_hashes) {
                        updated->rolling_pwn_detected = true;
                        updated->rolling_window_ms = window;
                    }
                }
            }
        }

        if(!frame_valid) continue;

        for(size_t older_idx = 0; older_idx < idx; older_idx++) {
            const CarBreakerFrame* older = &session->frames[older_idx];
            if(older->hash != frame->hash) continue;
            if(!car_breaker_frames_consistent(frame, older)) continue;

            uint32_t gap = frame->timestamp_ms - older->timestamp_ms;
            if(!updated->static_code_detected) {
                updated->static_code_detected = true;
                updated->static_hash = frame->hash;
                updated->static_first_ms = older->timestamp_ms;
                updated->static_second_ms = frame->timestamp_ms;
            }
            if(!updated->rollback_detected && gap >= CAR_BREAKER_ROLLBACK_GAP_MS) {
                updated->rollback_detected = true;
                updated->rollback_hash = frame->hash;
                updated->rollback_gap_ms = gap;
            }
        }
    }

    if(hitag2_sample_count >= CAR_BREAKER_HITAG2_MIN_SAMPLES) {
        memset(scratch->hitag2_hist, 0, sizeof(scratch->hitag2_hist));
        bool keystream_repeat = false;
        bool counter_regression = false;

        for(size_t i = 0; i < hitag2_sample_count; i++) {
            uint32_t ks = scratch->hitag2_samples[i].keystream;
            for(uint8_t byte_idx = 0; byte_idx < 4; byte_idx++) {
                uint8_t byte = (uint8_t)((ks >> (byte_idx * 8)) & 0xFFu);
                scratch->hitag2_hist[byte]++;
            }

            if(i > 0 &&
               scratch->hitag2_samples[i].counter_low <=
                   scratch->hitag2_samples[i - 1].counter_low) {
                counter_regression = true;
            }

            for(size_t j = 0; j < i; j++) {
                if(scratch->hitag2_samples[j].keystream == ks &&
                   scratch->hitag2_samples[j].counter_low !=
                       scratch->hitag2_samples[i].counter_low) {
                    keystream_repeat = true;
                    break;
                }
            }
        }

        uint16_t total_bytes = (uint16_t)(hitag2_sample_count * 4u);
        float entropy =
            car_breaker_compute_entropy_bits_per_byte(scratch->hitag2_hist, total_bytes);
        updated->hitag2_activity = true;
        updated->hitag2_uid = hitag2_uid;
        updated->hitag2_window_size = (uint8_t)hitag2_sample_count;
        updated->hitag2_uid_frame_count = hitag2_uid_frame_count;
        updated->hitag2_key_exposure_risk = (hitag2_uid_frame_count >= 4);
        updated->hitag2_entropy_bits_per_byte = entropy;
        updated->hitag2_entropy_low =
            (entropy > 0.0f) && (entropy < CAR_BREAKER_HITAG2_ENTROPY_WARN);
        updated->hitag2_entropy_critical =
            (entropy > 0.0f) && (entropy < CAR_BREAKER_HITAG2_ENTROPY_CRIT);
        updated->hitag2_keystream_repeat = keystream_repeat;
        updated->hitag2_counter_regression = counter_regression;
        updated->hitag2_last_counter =
            scratch->hitag2_samples[hitag2_sample_count - 1].counter_low;
        updated->hitag2_last_keystream =
            scratch->hitag2_samples[hitag2_sample_count - 1].keystream;
    }

    *out = *updated;
}

void car_breaker_appendf(char** ptr, size_t* remaining, const char* fmt, ...) {
    if(!ptr || !*ptr || !remaining || *remaining <= 1 || !fmt) return;

    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(*ptr, *remaining, fmt, args);
    va_end(args);

    if(written < 0) {
        return;
    }
    if((size_t)written >= *remaining) {
        *ptr += (*remaining - 1);
        *remaining = 1;
    } else {
        *ptr += written;
        *remaining -= (size_t)written;
    }
}
