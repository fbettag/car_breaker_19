#include "car_breaker_analysis.h"
#include "car_breaker_audit.h"
#include "flipper_format.h"
#include "storage/storage.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int tests_run = 0;
static int tests_passed = 0;

#define RUN_TEST(fn)                     \
    do {                                 \
        tests_run++;                     \
        fn();                            \
        tests_passed++;                  \
        printf("  PASS: %s\n", #fn);     \
    } while(0)

static void build_hitag2_pulses(
    uint32_t uid,
    uint8_t button,
    uint16_t counter_low,
    uint32_t keystream,
    bool corrupt_checksum,
    CarBreakerPulse* pulses_out,
    uint16_t* pulse_count_out) {
    uint8_t bits[104] = {0};
    // Sync 0x5555 (16 bits MSB)
    uint16_t sync = 0x5555u;
    for(int i = 0; i < 16; i++) {
        bits[i] = (sync >> (15 - i)) & 1u;
    }
    // Payload (88 bits)
    uint8_t* p = bits + 16;
    for(int i = 0; i < 32; i++) p[i] = (uid >> (31 - i)) & 1u;
    for(int i = 0; i < 4; i++) p[32 + i] = (button >> (3 - i)) & 1u;
    for(int i = 0; i < 10; i++) p[36 + i] = (counter_low >> (9 - i)) & 1u;
    for(int i = 0; i < 32; i++) p[46 + i] = (keystream >> i) & 1u; // LSB first
    p[78] = 1;
    p[79] = 0; // pad_bits = 0b10

    uint8_t payload_bytes[10] = {0};
    for(int i = 0; i < 80; i++) {
        payload_bytes[i / 8] = (uint8_t)((payload_bytes[i / 8] << 1) | p[i]);
    }
    uint8_t checksum = 0;
    for(int i = 0; i < 10; i++) checksum ^= payload_bytes[i];
    if(corrupt_checksum) checksum ^= 0xFFu;
    for(int i = 0; i < 8; i++) p[80 + i] = (checksum >> (7 - i)) & 1u;

    // Manchester encode: 1 -> (HIGH, LOW), 0 -> (LOW, HIGH)
    for(int i = 0; i < 104; i++) {
        if(bits[i]) {
            pulses_out[i * 2] = (CarBreakerPulse){.duration = 250, .level = 1};
            pulses_out[i * 2 + 1] = (CarBreakerPulse){.duration = 250, .level = 0};
        } else {
            pulses_out[i * 2] = (CarBreakerPulse){.duration = 250, .level = 0};
            pulses_out[i * 2 + 1] = (CarBreakerPulse){.duration = 250, .level = 1};
        }
    }
    *pulse_count_out = 208;
}

static void test_hash_jitter_tolerance(void) {
    CarBreakerPulse base[64];
    CarBreakerPulse jittered[64];
    CarBreakerPulse different[64];

    for(size_t i = 0; i < 64; i++) {
        uint32_t d = (i % 3 == 0) ? 130 : 65;
        uint8_t lvl = (uint8_t)(i & 1u);
        base[i] = (CarBreakerPulse){.duration = d, .level = lvl};
        // +/- 8% jitter
        int32_t delta = (i % 2 == 0) ? 5 : -5;
        jittered[i] = (CarBreakerPulse){.duration = (uint32_t)((int32_t)d + delta), .level = lvl};
        different[i] = (CarBreakerPulse){.duration = (i % 4 == 0) ? 130 : 65, .level = lvl};
    }

    uint32_t h_base = car_breaker_hash_pulses(base, 64);
    uint32_t h_jitter = car_breaker_hash_pulses(jittered, 64);
    uint32_t h_diff = car_breaker_hash_pulses(different, 64);

    assert(h_base != 0);
    assert(h_base == h_jitter);
    assert(h_base != h_diff);
}

static void test_appendf_never_underflows_or_overruns(void) {
    char guard_buf[24];
    memset(guard_buf, 0xAA, sizeof(guard_buf));

    // Only allow writing into first 16 bytes; bytes 16..23 are redzone canary
    char* ptr = guard_buf;
    size_t rem = 16;
    car_breaker_appendf(&ptr, &rem, "Hello ");
    car_breaker_appendf(&ptr, &rem, "very_long_string_that_exceeds_buffer");
    car_breaker_appendf(&ptr, &rem, "more_data_after_full");

    assert(rem == 1);
    assert(guard_buf[15] == '\0');
    for(size_t i = 16; i < sizeof(guard_buf); i++) {
        assert((uint8_t)guard_buf[i] == 0xAA);
    }
}

static void test_audit_ring_wraparound_and_plan_isolation(void) {
    car_breaker_audit_reset_ring();
    CarBreakerAuditState* audit = car_breaker_audit_alloc();
    CarBreakerPulse p[4] = {{100, 1}, {100, 0}, {200, 1}, {100, 0}};

    // Fill the ring completely (12 passive frames) BEFORE any audit starts.
    for(uint32_t i = 0; i < 12; i++) {
        car_breaker_audit_retain(audit, p, 4, 1000 + i * 100, 0x1000 + i, 1);
    }
    assert(car_breaker_audit_retained_total(audit) == CAR_BREAKER_AUDIT_MAX_FRAMES);

    // Begin RollBack audit after ring is already full!
    car_breaker_audit_begin(audit, CarBreakerAuditTestRollBack);
    car_breaker_audit_set_active(audit, true);
    assert(car_breaker_audit_capture_count(audit) == 0);

    // Capture 5 frames for the RollBack audit
    for(uint32_t i = 0; i < 5; i++) {
        car_breaker_audit_retain(audit, p, 4, 5000 + i * 200, 0xA000 + i, 2);
    }
    assert(car_breaker_audit_capture_count(audit) == 5);

    car_breaker_audit_set_active(audit, false);
    car_breaker_audit_build_plan(audit);

    // RollBack replays oldest 3 frames of THIS audit (0xA000, 0xA001, 0xA002),
    // never stale pre-audit frames (0x1002..0x100B).
    assert(audit->replay_count == 3);
    assert(car_breaker_audit_plan_frame(audit, 0)->hash == 0xA000);
    assert(car_breaker_audit_plan_frame(audit, 1)->hash == 0xA001);
    assert(car_breaker_audit_plan_frame(audit, 2)->hash == 0xA002);

    // Verify trailing low gap is appended if input ends HIGH
    CarBreakerPulse ends_high[3] = {{100, 1}, {100, 0}, {150, 1}};
    car_breaker_audit_begin(audit, CarBreakerAuditTestStaticCode);
    car_breaker_audit_set_active(audit, true);
    car_breaker_audit_retain(audit, ends_high, 3, 9000, 0xBEEF, 0);
    car_breaker_audit_set_active(audit, false);
    car_breaker_audit_build_plan(audit);
    assert(audit->replay_count == 1);
    const CarBreakerAuditFrame* sf = car_breaker_audit_plan_frame(audit, 0);
    assert(sf != NULL);
    assert(sf->hash == 0xBEEF);
    assert(sf->count == 4);
    assert(sf->durations[3] == -CAR_BREAKER_AUDIT_TRAILING_GAP_US);

    car_breaker_audit_free(audit);
}

static void test_sub_export_format_and_error_handling(void) {
    car_breaker_audit_reset_ring();
    mock_ff_reset();

    CarBreakerAuditState* audit = car_breaker_audit_alloc();
    CarBreakerPulse p[4] = {{120, 1}, {80, 0}, {240, 1}, {160, 0}};
    car_breaker_audit_retain(audit, p, 4, 1000, 0x42, 0);
    const CarBreakerAuditFrame* f = car_breaker_audit_retained_frame(0);
    assert(f != NULL);

    uint8_t regs[4] = {0x02, 0x0D, 0x00, 0x00};
    bool ok = car_breaker_audit_export_sub(f, 433920000, regs, sizeof(regs), "/ext/test.sub");
    assert(ok);

    const char* out = mock_ff_last_output();
    assert(strstr(out, "Filetype: Flipper SubGhz RAW File\n") != NULL);
    assert(strstr(out, "Version: 1\n") != NULL);
    assert(strstr(out, "Protocol: RAW\n") != NULL);
    assert(strstr(out, "RAW_Data: 120 -80 240 -160\n") != NULL);
    assert(strstr(out, ",") == NULL);

    // Simulate failure on RAW_Data write (call #7): must return false cleanly with no double-free
    mock_ff_reset();
    mock_ff_fail_on_write_call(7);
    ok = car_breaker_audit_export_sub(f, 433920000, regs, sizeof(regs), "/ext/test_fail.sub");
    assert(!ok);

    // Test audit log export closes file cleanly
    mock_storage_reset();
    car_breaker_audit_log(audit, "VERDICT: %s", car_breaker_audit_verdict_name(CarBreakerAuditVerdictVulnerable));
    assert(car_breaker_audit_export_log(audit, 123456));
    assert(mock_storage_last_closed());
    assert(strstr(mock_storage_last_content(), "VERDICT: VULNERABLE") != NULL);

    car_breaker_audit_free(audit);
}

static void test_hitag2_decode_and_analysis(void) {
    CarBreakerSession session;
    memset(&session, 0, sizeof(session));
    CarBreakerAnalysisScratch scratch;
    CarBreakerAnalysis analysis;

    CarBreakerPulse pulses[256];
    uint16_t pulse_count = 0;

    // 4 valid Hitag2 frames from same UID with counter regression & low entropy
    uint32_t ks_vals[4] = {0x11111111u, 0x11111111u, 0x22222222u, 0x33333333u};
    uint16_t ctrs[4] = {10, 11, 10, 12};
    for(int i = 0; i < 4; i++) {
        build_hitag2_pulses(0xDEADBEEFu, 0x2, ctrs[i], ks_vals[i], false, pulses, &pulse_count);
        CarBreakerFrame* f = &session.frames[session.count++];
        memset(f, 0, sizeof(*f));
        f->timestamp_ms = (uint32_t)(1000 + i * 500);
        assert(car_breaker_try_decode_hitag2(f, pulses, pulse_count, &scratch));
        assert(f->hitag2_decoded);
        assert(f->hitag2_checksum_valid);
        assert(f->hitag2_uid == 0xDEADBEEFu);
        assert(f->hitag2_counter_low == ctrs[i]);
        assert(f->hitag2_keystream == ks_vals[i]);
    }

    // Corrupt checksum frame is decoded with checksum_valid == false
    build_hitag2_pulses(0xDEADBEEFu, 0x2, 13, 0x44444444u, true, pulses, &pulse_count);
    CarBreakerFrame bad = {0};
    assert(car_breaker_try_decode_hitag2(&bad, pulses, pulse_count, &scratch));
    assert(!bad.hitag2_checksum_valid);

    car_breaker_recompute_analysis(&session, &analysis, &scratch);
    assert(analysis.hitag2_activity);
    assert(analysis.hitag2_uid == 0xDEADBEEFu);
    assert(analysis.hitag2_key_exposure_risk);
    assert(analysis.hitag2_keystream_repeat);
    assert(analysis.hitag2_counter_regression);
    assert(analysis.hitag2_entropy_critical);
}

static void test_rke_detections(void) {
    CarBreakerSession session;
    memset(&session, 0, sizeof(session));
    CarBreakerAnalysisScratch scratch;
    CarBreakerAnalysis analysis;

    // 5 unique valid frames within 1200ms -> Rolling-Pwn
    for(int i = 0; i < 5; i++) {
        CarBreakerFrame* f = &session.frames[session.count++];
        memset(f, 0, sizeof(*f));
        f->timestamp_ms = (uint32_t)(1000 + i * 300);
        f->hash = (uint32_t)(0xABCD0000u + i);
        f->duration_us = 6500;
        f->approx_bits = 100;
        f->preset_index = 1;
    }
    // Repeat oldest hash after 9s -> Static + RollBack
    CarBreakerFrame* rep = &session.frames[session.count++];
    memset(rep, 0, sizeof(*rep));
    rep->timestamp_ms = 10000;
    rep->hash = 0xABCD0000u;
    rep->duration_us = 6600;
    rep->approx_bits = 101;
    rep->preset_index = 1;

    car_breaker_recompute_analysis(&session, &analysis, &scratch);
    assert(analysis.rolling_pwn_detected);
    assert(analysis.static_code_detected);
    assert(analysis.rollback_detected);
    assert(analysis.rollback_gap_ms == 9000);
}

int main(void) {
    printf("Car Breaker 19 Unit Tests\n");
    RUN_TEST(test_hash_jitter_tolerance);
    RUN_TEST(test_appendf_never_underflows_or_overruns);
    RUN_TEST(test_audit_ring_wraparound_and_plan_isolation);
    RUN_TEST(test_sub_export_format_and_error_handling);
    RUN_TEST(test_hitag2_decode_and_analysis);
    RUN_TEST(test_rke_detections);
    printf("Passed %d/%d tests.\n", tests_passed, tests_run);
    return 0;
}
