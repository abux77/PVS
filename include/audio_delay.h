#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AUDIO_DELAY_MAX_MS 1000u
#define AUDIO_DELAY_MAX_FEEDBACK 120u
#define AUDIO_DELAY_DEFAULT_FEEDBACK 50u
#define AUDIO_DELAY_DEFAULT_MIX 50u
#define AUDIO_DELAY_DEFAULT_BITS 8u
#define AUDIO_DELAY_MAX_SAMPLES 22050u
#define AUDIO_DELAY_MAX_TAIL_MS 8000u

/* Configure mono delay time (0 = bypass, 1..1000 ms at 22050 Hz nominal) and
 * feedback percentage (0..120%, self-oscillating above 100%). Mix (0..100%)
 * and delay bit depth (1..8 bits) are configured independently. A 1-pole
 * low-pass filter, DC blocker, and soft saturation sit in the feedback path. */
void audio_delay_set(uint16_t time_ms, uint8_t feedback_pct);
void audio_delay_set_fx(uint8_t mix_pct, uint8_t bit_depth);
void audio_delay_get(uint16_t *time_ms, uint8_t *feedback_pct);
void audio_delay_get_fx(uint8_t *mix_pct, uint8_t *bit_depth);
void audio_delay_clear(void);
bool audio_delay_active(void);
bool audio_delay_has_tail(void);
bool audio_delay_is_self_oscillating(void);

/* Process one 8-bit unsigned PCM sample (centered at 128). */
uint8_t audio_delay_process_sample(uint8_t sample);
