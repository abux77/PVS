#include "audio_delay.h"
#include "pvs_config.h"
#include "sam_engine.h"
#include <string.h>

/* 1-pole low-pass inside feedback path: alpha = 112/256 (~0.4375), giving
 * fc ≈ 2.0 kHz at 22050 Hz so each echo warms and darkens naturally. */
#define DELAY_LP_ALPHA 112
/* 1-pole DC blocker inside feedback path: alpha = 4/256 (~55 Hz at 22050 Hz)
 * prevents DC latching during >100% self-oscillation. */
#define DELAY_DC_ALPHA 4
/* Fractional read-pointer slew (Q8 samples per sample): ~0.375 samples/sample
 * gives click-free tape-style pitch sweeps when turning Delay Time live. */
#define DELAY_SLEW_Q8 96u
/* Threshold in Q8.8 (~0.75 LSB of 8-bit DAC) for detecting silent delay tail. */
#define DELAY_SILENCE_Q8 192

static int16_t ring[AUDIO_DELAY_MAX_SAMPLES];
static uint32_t write_pos;
static uint32_t current_delay_q8;
static uint32_t target_delay_q8;
static uint32_t silent_written = AUDIO_DELAY_MAX_SAMPLES + 1u;
static int32_t lp_state;
static int32_t dc_state;
static uint16_t configured_ms;
static uint8_t configured_feedback = AUDIO_DELAY_DEFAULT_FEEDBACK;
static uint8_t configured_mix = AUDIO_DELAY_DEFAULT_MIX;
static uint8_t configured_bits = AUDIO_DELAY_DEFAULT_BITS;
static uint8_t delay_lut_bits;
static uint8_t delay_quant_lut[256];
static uint16_t feedback_q8 = (AUDIO_DELAY_DEFAULT_FEEDBACK * 256u + 50u) / 100u;
static uint16_t dry_gain_q8 = 256u;
static uint16_t wet_gain_q8 = 128u;

static inline int32_t soft_clip_q8(int32_t x) {
    if (x > 24576) {
        int32_t over = x - 24576;
        x = 24576 + (over >> 1) - (over >> 3);
        if (x > 32512) x = 32512;
    } else if (x < -24576) {
        int32_t over = -24576 - x;
        x = -24576 - (over >> 1) + (over >> 3);
        if (x < -32768) x = -32768;
    }
    return x;
}

static inline int32_t mul_q8_signed(int32_t x, int32_t gain_q8) {
    if (x >= 0) return (int32_t)(((uint32_t)x * (uint32_t)gain_q8 + 128u) >> 8);
    return -(int32_t)(((uint32_t)(-x) * (uint32_t)gain_q8 + 128u) >> 8);
}

static uint32_t samples_from_ms(uint16_t ms) {
    if (!ms) return 0u;
    uint32_t samples = ((uint32_t)ms * PVS_DEFAULT_RATE + 500u) / 1000u;
    if (samples < 1u) samples = 1u;
    if (samples >= AUDIO_DELAY_MAX_SAMPLES) samples = AUDIO_DELAY_MAX_SAMPLES - 1u;
    return samples;
}

void audio_delay_clear(void) {
    memset(ring, 0, sizeof ring);
    write_pos = 0;
    lp_state = 0;
    dc_state = 0;
    silent_written = AUDIO_DELAY_MAX_SAMPLES + 1u;
    current_delay_q8 = target_delay_q8;
}

void audio_delay_set(uint16_t time_ms, uint8_t feedback_pct) {
    if (time_ms > AUDIO_DELAY_MAX_MS) time_ms = AUDIO_DELAY_MAX_MS;
    if (feedback_pct > AUDIO_DELAY_MAX_FEEDBACK) feedback_pct = AUDIO_DELAY_MAX_FEEDBACK;
    bool was_active = configured_ms > 0;
    configured_ms = time_ms;
    configured_feedback = feedback_pct;
    feedback_q8 = (uint16_t)(((uint32_t)feedback_pct * 256u + 50u) / 100u);
    target_delay_q8 = samples_from_ms(time_ms) << 8;
    if (!time_ms) {
        if (was_active) audio_delay_clear();
        else current_delay_q8 = 0;
    } else if (!was_active) {
        /* Engaging from bypass snaps cleanly to target time without a 0->target sweep. */
        audio_delay_clear();
    }
}

void audio_delay_set_fx(uint8_t mix_pct, uint8_t bit_depth) {
    if (mix_pct > 100u) mix_pct = 100u;
    if (bit_depth < 1u) bit_depth = 1u;
    if (bit_depth > 8u) bit_depth = 8u;
    configured_mix = mix_pct;
    configured_bits = bit_depth;
    wet_gain_q8 = (uint16_t)(((uint32_t)mix_pct * 256u + 50u) / 100u);
    dry_gain_q8 = mix_pct <= 50u ? 256u :
        (uint16_t)(((uint32_t)(100u - mix_pct) * 256u + 25u) / 50u);
    if (bit_depth < 8u && bit_depth != delay_lut_bits) {
        for (unsigned i = 0; i < 256u; ++i)
            delay_quant_lut[i] = sam_quantize((uint8_t)i, bit_depth);
        delay_lut_bits = bit_depth;
    }
}

void audio_delay_get(uint16_t *time_ms, uint8_t *feedback_pct) {
    if (time_ms) *time_ms = configured_ms;
    if (feedback_pct) *feedback_pct = configured_feedback;
}

void audio_delay_get_fx(uint8_t *mix_pct, uint8_t *bit_depth) {
    if (mix_pct) *mix_pct = configured_mix;
    if (bit_depth) *bit_depth = configured_bits;
}

bool audio_delay_active(void) {
    return configured_ms > 0;
}

bool audio_delay_has_tail(void) {
    if (!configured_ms || !configured_mix) return false;
    uint32_t active_samples = current_delay_q8 >> 8;
    uint32_t target_samples = target_delay_q8 >> 8;
    if (target_samples > active_samples) active_samples = target_samples;
    int32_t wet_q8 = lp_state - dc_state;
    if (wet_q8 >= DELAY_SILENCE_Q8 || wet_q8 <= -DELAY_SILENCE_Q8) return true;
    return silent_written <= active_samples + 128u;
}

bool audio_delay_is_self_oscillating(void) {
    return configured_ms > 0 && configured_mix > 0 && configured_feedback >= 100u;
}

uint8_t audio_delay_process_sample(uint8_t sample) {
    if (!configured_ms) return sample;

    if (current_delay_q8 < target_delay_q8) {
        uint32_t diff = target_delay_q8 - current_delay_q8;
        current_delay_q8 += diff > DELAY_SLEW_Q8 ? DELAY_SLEW_Q8 : diff;
    } else if (current_delay_q8 > target_delay_q8) {
        uint32_t diff = current_delay_q8 - target_delay_q8;
        current_delay_q8 -= diff > DELAY_SLEW_Q8 ? DELAY_SLEW_Q8 : diff;
    }

    uint32_t whole = current_delay_q8 >> 8;
    uint32_t frac = current_delay_q8 & 255u;
    if (whole < 1u) whole = 1u;
    if (whole >= AUDIO_DELAY_MAX_SAMPLES) whole = AUDIO_DELAY_MAX_SAMPLES - 1u;

    uint32_t r0 = write_pos >= whole ? write_pos - whole : write_pos + AUDIO_DELAY_MAX_SAMPLES - whole;
    uint32_t r1 = r0 ? r0 - 1u : AUDIO_DELAY_MAX_SAMPLES - 1u;
    int32_t s0 = ring[r0];
    int32_t s1 = ring[r1];
    int32_t delayed = s0 + mul_q8_signed(s1 - s0, (int32_t)frac);

    /* Optional independent bit-crushing of the delayed signal before the LPF. */
    if (configured_bits < 8u) {
        uint8_t s8 = (uint8_t)((soft_clip_q8(delayed) + 32896) >> 8);
        delayed = ((int32_t)delay_quant_lut[s8] - 128) * 256;
    }

    /* 1-pole low-pass filter inside the feedback path (symmetric decay to 0). */
    int32_t lp_diff = delayed - lp_state;
    int32_t lp_step = mul_q8_signed(lp_diff, DELAY_LP_ALPHA);
    if (!lp_step && lp_diff) lp_step = lp_diff > 0 ? 1 : -1;
    lp_state += lp_step;

    /* 1-pole DC blocker inside feedback path keeps >100% self-oscillation musical. */
    int32_t dc_diff = lp_state - dc_state;
    int32_t dc_step = mul_q8_signed(dc_diff, DELAY_DC_ALPHA);
    if (!dc_step && dc_diff) dc_step = dc_diff > 0 ? 1 : -1;
    dc_state += dc_step;
    int32_t wet_q8 = lp_state - dc_state;

    int32_t dry_q8 = ((int32_t)sample - 128) * 256;
    int32_t fb_q8 = soft_clip_q8(dry_q8 + mul_q8_signed(wet_q8, (int32_t)feedback_q8));
    ring[write_pos] = (int16_t)fb_q8;
    if (++write_pos >= AUDIO_DELAY_MAX_SAMPLES) write_pos = 0;

    if (fb_q8 >= DELAY_SILENCE_Q8 || fb_q8 <= -DELAY_SILENCE_Q8) {
        silent_written = 0;
    } else if (silent_written <= AUDIO_DELAY_MAX_SAMPLES) {
        ++silent_written;
    }

    if (!wet_gain_q8) return sample;
    /* Mix curve: full dry 0..50% while wet rises, smooth crossfade to 100% wet 50..100%. */
    int32_t dry_out = dry_gain_q8 == 256u ? dry_q8 : mul_q8_signed(dry_q8, (int32_t)dry_gain_q8);
    int32_t wet_out = mul_q8_signed(wet_q8, (int32_t)wet_gain_q8);
    int32_t out_q8 = soft_clip_q8(dry_out + wet_out);
    return (uint8_t)((out_q8 + 32896) >> 8);
}
