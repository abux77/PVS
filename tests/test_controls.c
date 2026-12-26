/* Behavioral integration tests for the production pvs.c state machine.
 * Each named scenario runs in a fresh process, as a fresh firmware boot. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pvs.h"
#include "oled.h"
#include "pvs_config.h"
#include "matrix.h"
#include "pots.h"
#include "storage.h"
#include "sam_pvs.h"
#include "ws2812.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
typedef struct {
    char text[128];
    bool phonetic;
    sam_voice_t voice;
    uint32_t rate_after_service;
    uint8_t bits_after_service;
} spoken_word_t;
static spoken_word_t spoken[128];
static unsigned spoken_count, speech_calls, phrase_loads, preset_writes, lock_writes, startup_writes;
static unsigned matrix_services, storage_services, storage_initializations;
static uint16_t raw1 = 32768, raw2 = 32768;
static matrix_state_t matrix_event;
static uint32_t now_ms = 100;
static uint8_t leds[PVS_LED_COUNT][3];
static sam_voice_t rendered_voice;
static bool audio_busy;
static void (*word_callback)(void *), (*service_callback)(void *);
static void *word_context, *service_context;
static void (*during_word)(unsigned word_index);
static unsigned within_speech_word;
static pvs_preset_t disk_presets[PVS_PHRASE_KEYS];
static uint16_t disk_preset_mask;
static phrase_lock_t disk_locks[PVS_PHRASE_KEYS][PVS_PHRASE_KEYS];
static unsigned disk_bank = 1, disk_preset;
static bool disk_bank_available[PVS_PHRASE_KEYS];
static bool edit_request, edit_active, reload_ready;
static bool format_request;
static unsigned formats;
static unsigned edit_entries;
static void (*status_callback)(void);
static unsigned mock_phrase_count=PVS_PHRASE_KEYS;
static char bank_one_text[PVS_MAX_PHRASE] = "hello world";

static sam_voice_t voice_values(uint8_t speed, uint8_t pitch, uint8_t mouth,
                                uint8_t throat, uint32_t rate, uint8_t bits) {
    return (sam_voice_t){speed, pitch, mouth, throat, rate, bits};
}
static pvs_preset_t preset_values(uint8_t speed, uint8_t pitch, uint8_t mouth,
                                  uint8_t throat, uint32_t rate, uint8_t bits,
                                  uint16_t delay_ms, uint8_t delay_fb,
                                  uint8_t delay_mix, uint8_t delay_bits) {
    return (pvs_preset_t){
        .voice = voice_values(speed, pitch, mouth, throat, rate, bits),
        .delay_ms = delay_ms, .delay_feedback = delay_fb,
        .delay_mix = delay_mix, .delay_bits = delay_bits
    };
}

void matrix_init(void) {}
void matrix_task(void) { ++matrix_services; }
void matrix_print_status(void) {}
matrix_state_t matrix_scan(void) {
    matrix_state_t result = matrix_event;
    result.time_ms = now_ms;
    matrix_event.pressed = matrix_event.released = 0;
    return result;
}
void pots_init(void) {}
void pots_read(uint16_t *p1, uint16_t *p2) { *p1 = raw1; *p2 = raw2; }
void pots_print_status(void) {}
void ws2812_init(void) {}
void ws2812_set(unsigned i, uint8_t r, uint8_t g, uint8_t b) {
    assert(i < PVS_LED_COUNT);
    leds[i][0] = r; leds[i][1] = g; leds[i][2] = b;
}
void ws2812_clear(void) { memset(leds, 0, sizeof leds); }
void ws2812_show(void) {}
void ws2812_task(void) {}
static uint16_t rendered_delay_ms;
static uint8_t rendered_delay_fb;
static uint8_t rendered_delay_mix = 50;
static uint8_t rendered_delay_bits = 8;
static unsigned delay_clears;
void sam_pvs_init(void) {}
void sam_pvs_set_voice(const sam_voice_t *voice) { rendered_voice = *voice; }
void sam_pvs_set_live_rate(uint32_t rate) { rendered_voice.sample_rate = rate; }
void sam_pvs_set_delay(uint16_t time_ms, uint8_t feedback_pct) {
    rendered_delay_ms = time_ms;
    rendered_delay_fb = feedback_pct;
}
void sam_pvs_set_delay_fx(uint8_t mix_pct, uint8_t bit_depth) {
    rendered_delay_mix = mix_pct;
    rendered_delay_bits = bit_depth;
}
void sam_pvs_clear_delay(void) { ++delay_clears; }
void sam_pvs_set_service_callback(void (*callback)(void *), void *context) {
    service_callback = callback; service_context = context;
}
void sam_pvs_set_word_callback(void (*callback)(void *), void *context) {
    word_callback = callback; word_context = context;
}
bool sam_pvs_is_busy(void) { return audio_busy; }
bool sam_pvs_in_tail(void) { return false; }
void sam_pvs_stop(void) { audio_busy = false; }
void sam_pvs_print_status(void) {}
static bool mock_speech(const char *text, bool phonetic) {
    assert(!audio_busy);
    audio_busy = true;
    ++speech_calls;
    within_speech_word = 0;
    while (*text && audio_busy) {
        while (*text == ' ') ++text;
        if (!*text) break;
        const char *start = text;
        while (*text && *text != ' ') ++text;
        assert(spoken_count < ARRAY_SIZE(spoken));
        spoken_word_t *word = &spoken[spoken_count++];
        size_t size = (size_t)(text - start);
        assert(size < sizeof word->text);
        memcpy(word->text, start, size);
        word->text[size] = 0;
        word->phonetic = phonetic;
        assert(word_callback && service_callback);
        word_callback(word_context);
        word->voice = rendered_voice;
        if (during_word) during_word(within_speech_word);
        service_callback(service_context);
        word->rate_after_service = rendered_voice.sample_rate;
        word->bits_after_service = rendered_voice.bit_depth;
        ++within_speech_word;
    }
    audio_busy = false;
    return true;
}
bool sam_pvs_say(const char *text) { return mock_speech(text, false); }
bool sam_pvs_say_phonetic(const char *text) { return mock_speech(text, true); }

bool storage_init(void) { ++storage_initializations; return true; }
void storage_set_status_callback(void (*callback)(void)) { status_callback = callback; }
bool storage_is_ready(void) { return !edit_active; }
bool storage_load_bank(unsigned bank, phrase_bank_t *out) {
    assert(!audio_busy && !edit_active);
    if (bank < 1 || bank > PVS_PHRASE_KEYS || !disk_bank_available[bank - 1]) return false;
    ++phrase_loads;
    memset(out, 0, sizeof *out);
    out->count = mock_phrase_count;
    for (unsigned i = 0; i < PVS_PHRASE_KEYS; ++i) {
        out->item[i].kind = PHRASE_SAY;
        snprintf(out->item[i].text, sizeof out->item[i].text, "bank%u phrase%u", bank, i + 1);
    }
    if (bank == 1) snprintf(out->item[0].text, sizeof out->item[0].text, "%s", bank_one_text);
    out->item[1].kind = PHRASE_PHONETIC;
    snprintf(out->item[1].text, sizeof out->item[1].text, "/HEH4LOW WER4LD");
    return true;
}
bool storage_load_presets(pvs_preset_t out[PVS_PHRASE_KEYS], uint16_t *mask) {
    assert(!audio_busy && !edit_active);
    memcpy(out, disk_presets, sizeof disk_presets); *mask = disk_preset_mask; return true;
}
bool storage_save_presets(const pvs_preset_t in[PVS_PHRASE_KEYS], uint16_t mask) {
    assert(!audio_busy && !edit_active);
    memcpy(disk_presets, in, sizeof disk_presets); disk_preset_mask = mask; ++preset_writes; return true;
}
bool storage_load_locks(unsigned bank, phrase_lock_t out[PVS_PHRASE_KEYS]) {
    assert(!audio_busy && !edit_active && bank >= 1 && bank <= PVS_PHRASE_KEYS);
    memcpy(out, disk_locks[bank - 1], sizeof disk_locks[0]); return true;
}
bool storage_save_locks(unsigned bank, const phrase_lock_t in[PVS_PHRASE_KEYS]) {
    assert(!audio_busy && !edit_active && bank >= 1 && bank <= PVS_PHRASE_KEYS);
    memcpy(disk_locks[bank - 1], in, sizeof disk_locks[0]); ++lock_writes; return true;
}
bool storage_load_startup(unsigned *bank, unsigned *preset) {
    assert(!audio_busy && !edit_active); *bank = disk_bank; *preset = disk_preset; return true;
}
bool storage_save_startup(unsigned bank, unsigned preset) {
    assert(!audio_busy && !edit_active); disk_bank = bank; disk_preset = preset; ++startup_writes; return true;
}
void storage_console_service(void) { ++storage_services; }
bool storage_edit_requested(void) { bool result = edit_request; edit_request = false; return result; }
bool storage_format_requested(void) { bool result = format_request; format_request = false; return result; }
bool storage_format_factory(void) {
    assert(!audio_busy);
    if (edit_active) return false;
    ++formats; reload_ready = true; return true;
}
bool storage_begin_edit(void) { assert(!audio_busy); ++edit_entries; edit_active = true; return true; }
bool storage_edit_active(void) { return edit_active; }
bool storage_reload_pending(void) { bool result = reload_ready; reload_ready = false; return result; }

static void boot(void) {
    for (unsigned i = 0; i < PVS_PHRASE_KEYS; ++i) disk_bank_available[i] = true;
    pvs_init();
    assert(storage_initializations == 1 && status_callback);
}
uint64_t test_time_us;
static char screen[3][32];
static bool screen_locked;
static bool bank_screen_active;
static unsigned bank_screen_bank, bank_screen_count, bank_screen_row, bank_screen_col;
static char bank_screen_first[64];
static void tick(uint32_t elapsed) { now_ms += elapsed; test_time_us=(uint64_t)now_ms*1000u; pvs_task(); }
static void event(uint16_t pressed, uint16_t released, uint32_t elapsed) {
    now_ms += elapsed;
    test_time_us=(uint64_t)now_ms*1000u;
    matrix_event.down = (uint16_t)((matrix_event.down | pressed) & ~released);
    matrix_event.pressed = pressed; matrix_event.released = released;
    pvs_task();
}
static void press(unsigned button) { assert(button >= 1 && button <= 16); event((uint16_t)(1u << (button - 1u)), 0, 20); }
static void release(unsigned button) { event(0, (uint16_t)(1u << (button - 1u)), 20); }
static void tap(unsigned button) { press(button); release(button); }
static void clear_spoken(void) { spoken_count = speech_calls = 0; }
static void pair(unsigned first, uint8_t r, uint8_t g, uint8_t b) {
    for (unsigned i = first; i < first + 2; ++i) {
        assert(leds[i][0] == r && leds[i][1] == g && leds[i][2] == b);
    }
}
static void select_bank(unsigned bank) { tap(16); tap(bank); tap(16); }
static void recall_preset_chord(unsigned slot) { press(16); tap(slot); release(16); }
static void lock_short(unsigned modifier, unsigned phrase) { press(modifier); tap(phrase); release(modifier); }

static void test_startup(void) {
    disk_bank = 2; disk_preset = 3; disk_preset_mask = 1u << 2;
    disk_presets[2] = preset_values(80, 90, 100, 110, 16000, 5, 320, 75, 60, 4);
    boot();
    assert(rendered_voice.speed == 80 && rendered_voice.pitch == 90);
    assert(rendered_voice.mouth == 100 && rendered_voice.throat == 110);
    assert(rendered_voice.sample_rate == 16000 && rendered_voice.bit_depth == 5);
    assert(rendered_delay_ms == 320 && rendered_delay_fb == 75 &&
           rendered_delay_mix == 60 && rendered_delay_bits == 4);
    assert(startup_writes == 0 && speech_calls == 0);
    tap(1);
    assert(spoken_count == 2 && !strcmp(spoken[0].text, "bank2"));
    assert(spoken[0].voice.speed == 80 && spoken[0].voice.pitch == 90);
    assert(spoken[0].voice.sample_rate == 16000 && spoken[0].voice.bit_depth == 5);
}

static void test_modes_pickup(void) {
    boot();
    tap(1);
    assert(spoken[0].voice.speed == 72 && spoken[0].voice.pitch == 96);
    clear_spoken();
    raw1 += 799; raw2 -= 799; tap(1);
    assert(spoken[0].voice.speed == 72 && spoken[0].voice.pitch == 96);
    clear_spoken();
    raw1 = 65535; raw2 = 0; tap(1);
    assert(spoken[0].voice.speed == 1 && spoken[0].voice.pitch == 10);
    tap(13);
    pair(6, 255, 255, 255);
    clear_spoken(); tap(1);
    assert(spoken[0].voice.mouth == 128 && spoken[0].voice.throat == 128);
    raw1 = 0; raw2 = 65535;
    clear_spoken(); tap(1);
    assert(spoken[0].voice.mouth == 255 && spoken[0].voice.throat == 1);
    tap(14); /* Sample replaces Voice. */
    pair(0, 0, 0, 255); pair(6, 0, 0, 0);
    raw1 = 65535; raw2 = 0;
    clear_spoken(); tap(1);
    assert(spoken[0].voice.sample_rate == 8000 && spoken[0].voice.bit_depth == 1);
    assert(spoken[0].voice.mouth == 255 && spoken[0].voice.throat == 1);
    tap(15); /* Pitch replaces Sample; retained rate does not follow pot1. */
    pair(0, 0, 0, 0); pair(4, 255, 0, 0); pair(6, 0, 0, 0);
    raw1 = 0; raw2 = 65535;
    clear_spoken(); tap(1);
    assert(spoken[0].voice.sample_rate == 8000 && spoken[0].voice.bit_depth == 1);
    assert(spoken[0].voice.pitch == 255 && spoken[0].voice.mouth == 255);
    tap(14); pair(0, 0, 0, 255); pair(4, 0, 0, 0); /* Pitch -> Sample */
    tap(11); pair(0, 180, 0, 255); /* Sample -> Delay (*) */
    tap(12); pair(0, 0, 220, 255); /* Delay -> Delay FX (#) */
    tap(12); pair(0, 180, 0, 255); /* Delay FX -> last mode (Delay) */
    tap(11); pair(0, 0, 0, 0); /* Delay -> Voice (Speed/Pitch) */
    clear_spoken(); tap(1);
    assert(spoken[0].voice.sample_rate == 8000 && spoken[0].voice.bit_depth == 1);
}

static void test_pickup_threshold(void) {
    boot();
    raw1 = 32768 + 799; raw2 = 32768 - 799;
    tap(1); assert(spoken[0].voice.speed == 72 && spoken[0].voice.pitch == 96);
    clear_spoken();
    raw1 = 32768 + 800; raw2 = 32768 - 800;
    tap(1); assert(spoken[0].voice.speed == 124 && spoken[0].voice.pitch == 129);
    /* Once picked up, returning to the old position continues control. */
    clear_spoken(); raw1 = raw2 = 32768; tap(1);
    assert(spoken[0].voice.speed == 127 && spoken[0].voice.pitch == 132);
}

static void change_sample_during_first_word(unsigned word) {
    if (word == 0) { raw1 = 65535; raw2 = 0; }
}
static void test_live_modulation(void) {
    boot(); tap(14);
    during_word = change_sample_during_first_word;
    tap(1);
    assert(spoken_count == 2);
    assert(spoken[0].voice.sample_rate == 22050 && spoken[0].voice.bit_depth == 8);
    assert(spoken[0].rate_after_service == 8000 && spoken[0].bits_after_service == 8);
    assert(spoken[1].voice.sample_rate == 8000 && spoken[1].voice.bit_depth == 1);
    assert(matrix_services >= 2 && storage_services >= 2);
    during_word = NULL;
    tap(14);
    clear_spoken(); tap(1);
    assert(spoken[0].voice.sample_rate == 8000 && spoken[0].voice.bit_depth == 1);
}

static void change_voice_during_first_word(unsigned word) {
    if (word == 0) { raw1 = 65535; raw2 = 0; }
}
static void test_word_modulation(void) {
    boot(); during_word = change_voice_during_first_word; tap(1);
    assert(spoken[0].voice.speed == 72 && spoken[0].voice.pitch == 96);
    assert(spoken[1].voice.speed == 1 && spoken[1].voice.pitch == 10);
}

static void test_chromatic_last(void) {
    boot(); tap(15); tap(10); assert(spoken_count == 0); tap(15);
    tap(2); assert(spoken[0].phonetic && !strcmp(spoken[0].text, "/HEH4LOW"));
    select_bank(2);
    tap(15);
    clear_spoken(); tap(10);
    assert(spoken[0].phonetic && !strcmp(spoken[0].text, "/HEH4LOW"));
    assert(spoken[0].voice.pitch == 57); /* round(96 * 2^(-9/12)) for key 0 (A) */
    assert(rendered_voice.pitch == 96);
    clear_spoken(); tap(10); assert(spoken[0].voice.pitch == 57);
    clear_spoken(); tap(1); assert(spoken[0].voice.pitch == 96);
    /* * and # switch to Delay / Delay FX even from Chromatic and toggle back to Chromatic. */
    pvs_controls_t ctrl;
    tap(11); pvs_controls_read(&ctrl); assert(ctrl.mode == 7);
    tap(11); pvs_controls_read(&ctrl); assert(ctrl.mode == 3);
    tap(12); pvs_controls_read(&ctrl); assert(ctrl.mode == 8);
    tap(12); pvs_controls_read(&ctrl); assert(ctrl.mode == 3);
    assert(disk_bank == 2 && startup_writes == 1);
}

static void test_presets(void) {
    disk_preset_mask = 1u << 1;
    disk_presets[1] = preset_values(77, 88, 99, 111, 12350, 4, 280, 85, 65, 3);
    boot();
    /* Hold D + tap key recalls preset (voice + delay) without entering bank mode. */
    recall_preset_chord(2); pair(2, 0, 0, 0);
    assert(disk_preset == 2 && startup_writes == 1);
    assert(spoken_count == 2 && !strcmp(spoken[0].text, "Preset") && !strcmp(spoken[1].text, "loaded"));
    assert(spoken[0].voice.speed == 77 && spoken[0].voice.bit_depth == 4);
    assert(rendered_delay_ms == 280 && rendered_delay_fb == 85 &&
           rendered_delay_mix == 65 && rendered_delay_bits == 3);
    clear_spoken(); tap(1);
    assert(spoken[0].voice.pitch == 88); /* Recall re-arms both pots. */
    /* Adjust delay params via MIDI CC, then hold D + hold key >= 2s to store full preset. */
    pvs_midi_cc(26, 64); pvs_midi_cc(27, 127); pvs_midi_cc(28, 127); pvs_midi_cc(29, 0);
    press(16); press(3); tick(1999); assert(preset_writes == 0);
    tick(1); assert(preset_writes == 1 && (disk_preset_mask & (1u << 2)));
    assert(disk_presets[2].voice.speed == 77 && disk_presets[2].voice.sample_rate == 12350);
    assert(disk_presets[2].delay_ms >= 500 && disk_presets[2].delay_feedback == 120 &&
           disk_presets[2].delay_mix == 100 && disk_presets[2].delay_bits == 1);
    assert(!strcmp(spoken[spoken_count - 1].text, "stored"));
    unsigned calls_after_store = speech_calls;
    release(3); release(16); pair(2, 0, 0, 0);
    assert(speech_calls == calls_after_store);
    /* Recalling preset 2 restores its delay settings cleanly. */
    recall_preset_chord(2);
    assert(rendered_delay_ms == 280 && rendered_delay_fb == 85 &&
           rendered_delay_mix == 65 && rendered_delay_bits == 3);
    /* Empty preset chord does not speak or enter bank mode. */
    unsigned calls = speech_calls; recall_preset_chord(10);
    assert(speech_calls == calls); pair(2, 0, 0, 0);
    /* Bare tap D enters bank mode and tapping D again cancels it. */
    tap(16); pair(2, 0, 255, 0);
    tap(16); pair(2, 0, 0, 0);
}

static void test_bank_browser(void) {
    snprintf(bank_one_text, sizeof bank_one_text, "a very long phrase for horizontal panning test");
    disk_preset_mask = 1u << 0;
    disk_presets[0] = preset_values(60, 80, 100, 120, 16000, 6, 0, 50, 50, 8);
    boot(); tick(3100);
    assert(!bank_screen_active);
    /* Tap D enters persistent Bank Mode and displays bank 1 phrases starting at 0,0. */
    tap(16); tick(60);
    pair(2, 0, 255, 0);
    pvs_controls_t ctrl; pvs_controls_read(&ctrl);
    assert(ctrl.mode == 4 && ctrl.hardware_mask == 0);
    assert(bank_screen_active && bank_screen_bank == 1 && bank_screen_count == 10);
    assert(bank_screen_row == 0 && bank_screen_col == 0);
    assert(!strcmp(bank_screen_first, bank_one_text));
    /* Pot 2 scrolls rows (0..4) and Pot 1 pans horizontally after pickup, without touching voice. */
    raw2 = 32768 + 799; tick(60);
    assert(bank_screen_row == 0);
    raw2 = 65535; tick(60);
    assert(bank_screen_row == 4);
    raw2 = 0; tick(60);
    assert(bank_screen_row == 0);
    raw1 = 65535; tick(60);
    assert(bank_screen_col == strlen(bank_one_text) - OLED_BANK_VISIBLE_COLS);
    pvs_controls_read(&ctrl);
    assert(ctrl.voice.speed == 72 && ctrl.voice.pitch == 96 && ctrl.hardware_mask == 0);
    /* Pressing another bank key loads it, stays in Bank Mode, and resets scroll to 0,0. */
    tap(2); tick(60);
    pair(2, 0, 255, 0);
    assert(disk_bank == 2 && startup_writes == 1 && speech_calls == 0);
    assert(bank_screen_active && bank_screen_bank == 2 && bank_screen_row == 0 && bank_screen_col == 0);
    /* * and # switch to Delay / Delay FX from Bank Mode and toggle back to Bank Mode. */
    tap(11); tick(60); pvs_controls_read(&ctrl); assert(ctrl.mode == 7 && !bank_screen_active);
    tap(11); tick(60); pvs_controls_read(&ctrl); assert(ctrl.mode == 4 && bank_screen_active && bank_screen_bank == 2);
    tap(12); tick(60); pvs_controls_read(&ctrl); assert(ctrl.mode == 8 && !bank_screen_active);
    tap(12); tick(60); pvs_controls_read(&ctrl); assert(ctrl.mode == 4 && bank_screen_active && bank_screen_bank == 2);
    /* Hold D + tap key inside Bank Mode recalls preset without leaving Bank Mode. */
    recall_preset_chord(1);
    pair(2, 0, 255, 0);
    assert(disk_preset == 1 && !strcmp(spoken[spoken_count - 1].text, "loaded"));
    tick(1600);
    assert(bank_screen_active && bank_screen_bank == 2);
    /* Tap D exits Bank Mode back to Voice (Speed/Pitch) and re-arms pot pickup. */
    tap(16); tick(60);
    pair(2, 0, 0, 0);
    assert(!bank_screen_active && !strcmp(screen[0], "VOICE"));
    clear_spoken(); tap(1);
    assert(!strcmp(spoken[0].text, "bank2") && spoken[0].voice.speed == 60 && spoken[0].voice.pitch == 80);
}

static uint16_t seen_delay_ms;
static uint8_t seen_delay_fb, seen_delay_mix, seen_delay_bits;
static void capture_delay_during_word(unsigned word) {
    if (word == 0) {
        seen_delay_ms = rendered_delay_ms;
        seen_delay_fb = rendered_delay_fb;
        seen_delay_mix = rendered_delay_mix;
        seen_delay_bits = rendered_delay_bits;
    }
}

static void test_locks(void) {
    boot();
    lock_short(15, 1); assert(disk_locks[0][0].flags == LOCK_PITCH);
    lock_short(13, 1); assert(disk_locks[0][0].flags == (LOCK_PITCH | LOCK_VOICE));
    lock_short(14, 1); assert(disk_locks[0][0].flags == 7 && lock_writes == 3);
    assert(speech_calls == 0); pair(0, 0, 0, 0); pair(4, 0, 0, 0); pair(6, 0, 0, 0);
    raw1 = 65535; raw2 = 0; tap(1);
    assert(spoken[0].voice.speed == 72 && spoken[0].voice.pitch == 96);
    assert(rendered_voice.speed == 1 && rendered_voice.pitch == 10); /* Base preflight survives lock. */
    tap(15); clear_spoken(); tap(10);
    assert(spoken[0].voice.pitch == 57); /* Chromatic offset uses locked base. */
    tap(15);
    press(15); press(1); tick(1999); assert(disk_locks[0][0].flags == 7);
    tick(1); assert(disk_locks[0][0].flags == (LOCK_VOICE | LOCK_SAMPLE));
    release(1); release(15); assert(lock_writes == 4); /* No store on long-hold release. */
    /* Verify * and # switch on button up (release), not on press, so they can be held for locks. */
    pvs_controls_t ctrl;
    press(11); pvs_controls_read(&ctrl); assert(ctrl.mode == 0);
    release(11); pvs_controls_read(&ctrl); assert(ctrl.mode == 7);
    tap(11); pvs_controls_read(&ctrl); assert(ctrl.mode == 0);
    press(12); pvs_controls_read(&ctrl); assert(ctrl.mode == 0);
    release(12); pvs_controls_read(&ctrl); assert(ctrl.mode == 8);
    tap(12); pvs_controls_read(&ctrl); assert(ctrl.mode == 0);
    /* Store Delay (*) and Delay FX (#) locks without switching mode. */
    pvs_midi_cc(26, 64); pvs_midi_cc(27, 100); pvs_midi_cc(28, 80); pvs_midi_cc(29, 32);
    uint16_t locked_ms = rendered_delay_ms;
    uint8_t locked_fb = rendered_delay_fb, locked_mix = rendered_delay_mix, locked_bits = rendered_delay_bits;
    lock_short(11, 1);
    pvs_controls_read(&ctrl); assert(ctrl.mode == 0);
    assert(disk_locks[0][0].flags == (LOCK_VOICE | LOCK_SAMPLE | LOCK_DELAY));
    assert(disk_locks[0][0].delay_ms == locked_ms && disk_locks[0][0].delay_feedback == locked_fb);
    lock_short(12, 1);
    pvs_controls_read(&ctrl); assert(ctrl.mode == 0);
    assert(disk_locks[0][0].flags == (LOCK_VOICE | LOCK_SAMPLE | LOCK_DELAY | LOCK_DELAY_FX));
    assert(disk_locks[0][0].delay_mix == locked_mix && disk_locks[0][0].delay_bits == locked_bits);
    /* Change global delay to different values; locked phrase 1 overrides during playback, then restores global. */
    pvs_midi_cc(26, 0); pvs_midi_cc(27, 10); pvs_midi_cc(28, 20); pvs_midi_cc(29, 127);
    assert(rendered_delay_ms == 0 && rendered_delay_bits == 8);
    seen_delay_ms = 0; seen_delay_fb = seen_delay_mix = seen_delay_bits = 0;
    during_word = capture_delay_during_word;
    tap(1);
    during_word = NULL;
    assert(seen_delay_ms == locked_ms && seen_delay_fb == locked_fb &&
           seen_delay_mix == locked_mix && seen_delay_bits == locked_bits);
    assert(rendered_delay_ms == 0 && rendered_delay_bits == 8); /* Restored after phrase ends. */
    /* Long-hold * + phrase clears Delay lock; long-hold # + phrase clears Delay FX lock. */
    press(11); press(1); tick(2000); release(1); release(11);
    assert(disk_locks[0][0].flags == (LOCK_VOICE | LOCK_SAMPLE | LOCK_DELAY_FX));
    pvs_controls_read(&ctrl); assert(ctrl.mode == 0);
    press(12); press(1); tick(2000); release(1); release(12);
    assert(disk_locks[0][0].flags == (LOCK_VOICE | LOCK_SAMPLE));
    pvs_controls_read(&ctrl); assert(ctrl.mode == 0);
    lock_short(11, 2); lock_short(12, 2);
    assert(disk_locks[0][1].flags == (LOCK_DELAY | LOCK_DELAY_FX));
    /* Hold A + phrase locks all four Voice parameters (Speed/Pitch + Mouth/Throat). */
    pvs_midi_cc(20, 40); pvs_midi_cc(21, 90); pvs_midi_cc(22, 100); pvs_midi_cc(23, 25);
    pvs_controls_t vstate; pvs_controls_read(&vstate);
    lock_short(13, 3);
    assert(disk_locks[0][2].flags == (LOCK_PITCH | LOCK_VOICE));
    assert(disk_locks[0][2].voice.speed == vstate.voice.speed &&
           disk_locks[0][2].voice.pitch == vstate.voice.pitch &&
           disk_locks[0][2].voice.mouth == vstate.voice.mouth &&
           disk_locks[0][2].voice.throat == vstate.voice.throat);
    pvs_midi_cc(20, 10); pvs_midi_cc(21, 10); pvs_midi_cc(22, 10); pvs_midi_cc(23, 10);
    clear_spoken(); tap(3);
    assert(spoken[0].voice.speed == vstate.voice.speed &&
           spoken[0].voice.pitch == vstate.voice.pitch &&
           spoken[0].voice.mouth == vstate.voice.mouth &&
           spoken[0].voice.throat == vstate.voice.throat);
    /* Long-hold A + phrase clears both Speed/Pitch and Mouth/Throat locks. */
    press(13); press(3); tick(2000); release(3); release(13);
    assert(disk_locks[0][2].flags == 0);
    press(16); press(14); assert(disk_locks[0][0].flags == 0 && disk_locks[0][1].flags == 0);
    release(14); release(16);
    pair(0, 0, 0, 0); pair(2, 0, 0, 0);
    assert(lock_writes == 13);
}

static void test_locked_sample(void) {
    disk_locks[0][0] = (phrase_lock_t){.flags = LOCK_SAMPLE, .voice = {72, 96, 128, 128, 16000, 3}};
    boot(); tap(14);
    during_word = change_sample_during_first_word; tap(1);
    assert(spoken[0].voice.sample_rate == 16000 && spoken[0].voice.bit_depth == 3);
    assert(spoken[0].rate_after_service == 16000 && spoken[1].voice.bit_depth == 3);
    assert(rendered_voice.sample_rate == 8000 && rendered_voice.bit_depth == 1); /* Idle pots resume after the locked phrase. */
    during_word = NULL;
    clear_spoken(); tap(2); /* Unlocked phrase picks up newly moved pots. */
    assert(spoken[0].voice.sample_rate == 8000 && spoken[0].voice.bit_depth == 1);
}

static void request_edit_during_word(unsigned word) { if (word == 0) edit_request = true; }
static void request_format_during_word(unsigned word) { if (word == 0) format_request = true; }
static void test_format(void) {
    boot(); during_word = request_format_during_word;
    press(1);
    assert(formats == 0 && format_request);
    during_word = NULL;
    tick(1); assert(formats == 1 && phrase_loads == 2 && !format_request);
    edit_active = true; format_request = true;
    tick(1); assert(formats == 1);
}
static void test_edit(void) {
    boot(); during_word = request_edit_during_word;
    press(1);
    assert(!edit_active && edit_entries == 0); /* Request only, throughout speech. */
    during_word = NULL;
    tick(1); assert(edit_active && edit_entries == 1);
    unsigned calls = speech_calls;
    release(1); tap(2); tap(14); assert(speech_calls == calls);
    snprintf(bank_one_text, sizeof bank_one_text, "edited phrase");
    edit_active = false; reload_ready = true;
    tick(1); assert(phrase_loads == 2);
    clear_spoken(); tap(1);
    assert(!strcmp(spoken[0].text, "edited"));
    pair(0, 0, 0, 0);
}

static void test_bank_priority(void) {
    disk_preset_mask = 1u << 1;
    disk_presets[1] = preset_values(70, 90, 128, 128, 22050, 8, 0, 50, 50, 8);
    boot(); press(16); press(14); tap(2); release(14); release(16);
    assert(disk_preset == 2 && lock_writes == 1); /* Clear all, then D preset priority over B lock. */
    assert(disk_locks[0][1].flags == 0);
    pair(0, 0, 0, 0); pair(2, 0, 0, 0);
    select_bank(2); assert(disk_bank == 2);
    disk_bank_available[2] = false;
    select_bank(3); assert(disk_bank == 2);
    clear_spoken(); tap(1); assert(!strcmp(spoken[0].text, "bank2"));
}


static void retrigger_once(unsigned word) {
    if (word == 0) {
        during_word = NULL;
        /* Debounced release/repress has already occurred in scan history. */
        matrix_event.down = matrix_event.pressed = 1;
    }
}
static void switch_once(unsigned word) {
    if (word == 0) {
        during_word = NULL;
        matrix_event.down = matrix_event.pressed = 2;
    }
}
static void test_retrigger(void) {
    boot(); during_word = retrigger_once;
    press(1);
    assert(speech_calls == 2 && spoken_count == 3);
    assert(!strcmp(spoken[0].text, "hello"));
    assert(!strcmp(spoken[1].text, "hello") && !strcmp(spoken[2].text, "world"));
    release(1); tick(1);
    assert(speech_calls == 2); /* Retrigger press was consumed, not queued. */
    clear_spoken();
    unsigned previous_calls = speech_calls;
    during_word = switch_once;
    press(1);
    assert(speech_calls == previous_calls + 2 && spoken_count == 3);
    assert(!strcmp(spoken[0].text,"hello"));
    assert(!strcmp(spoken[1].text,"/HEH4LOW") && spoken[1].phonetic);
    assert(!strcmp(spoken[2].text,"WER4LD"));
    release(2); tick(1);
    assert(speech_calls == previous_calls + 2); /* New key was consumed too. */
}
static void chord_during_word(unsigned word) {
    if (word == 0) {
        during_word = NULL;
        matrix_event.down |= (1u << 12) | (1u << 15);
        matrix_event.pressed = (1u << 12) | (1u << 15);
    }
}
static void test_edit_chord(void) {
    boot(); press(13); press(16); tick(1);
    assert(edit_active && edit_entries == 1);
    release(13); release(16);
    edit_active = false; reload_ready = true; tick(1);
    pair(0, 0, 0, 0); pair(6, 0, 0, 0);
    during_word = chord_during_word;
    press(1);
    assert(spoken_count == 1 && !audio_busy);
    tick(1); assert(edit_active && edit_entries == 2);
    release(1); release(13); release(16);
    edit_active = false; reload_ready = true; tick(1);
    /* Reverse press order also suppresses both mode toggles. */
    press(16); press(13); tick(1);
    assert(edit_active && edit_entries == 3);
}

static void test_exclusive_modes(void) {
    boot();
    /* Test all 6 mode keys: B (Sample), * (Delay), # (Delay FX), D (Bank), C (Pitch), A (Voice). */
    const unsigned keys[6] = {14, 11, 12, 16, 15, 13};
    const uint8_t expected_modes[6] = {2, 7, 8, 4, 3, 1};
    const unsigned led_start[6] = {0, 0, 0, 2, 4, 6};
    const uint8_t colors[6][3] = {
        {0, 0, 255}, {180, 0, 255}, {0, 220, 255},
        {0, 255, 0}, {255, 0, 0}, {255, 255, 255}
    };
    pvs_controls_t ctrl;
    for (unsigned from = 0; from < 6; ++from) {
        for (unsigned to = 0; to < 6; ++to) {
            /* Start cleanly in Voice (Speed/Pitch). */
            pvs_controls_read(&ctrl);
            if (ctrl.mode != 0) tap(13);
            pvs_controls_read(&ctrl);
            assert(ctrl.mode == 0);

            tap(keys[from]);
            pvs_controls_read(&ctrl);
            assert(ctrl.mode == expected_modes[from]);
            pair(led_start[from], colors[from][0], colors[from][1], colors[from][2]);

            tap(keys[to]);
            pvs_controls_read(&ctrl);
            if (to == 5) {
                /* Tapping A from any other mode (or from Voice Mouth/Throat) lands on Voice Speed/Pitch. */
                assert(ctrl.mode == 0);
                for (unsigned i = 0; i < 4; ++i) pair(i * 2, 0, 0, 0);
                continue;
            }
            if (from == to) {
                /* Tapping active B, *, #, D, or C toggles back to last mode (Voice Speed/Pitch here). */
                assert(ctrl.mode == 0);
                for (unsigned i = 0; i < 4; ++i) pair(i * 2, 0, 0, 0);
            } else {
                assert(ctrl.mode == expected_modes[to]);
                pair(led_start[to], colors[to][0], colors[to][1], colors[to][2]);
                /* Tapping active B, *, #, D, or C again toggles back to the last mode selected (from). */
                tap(keys[to]);
                pvs_controls_read(&ctrl);
                assert(ctrl.mode == expected_modes[from]);
                pair(led_start[from], colors[from][0], colors[from][1], colors[from][2]);
            }
        }
    }
}

static void change_delay_during_word(unsigned word) {
    if (word == 0) { raw1 = 32768; raw2 = 0; }
}
static void test_delay_mode(void) {
    boot(); tick(3100);
    pvs_controls_t ctrl;
    /* B selects Sample; * selects Delay (purple); # selects Delay FX (cyan). */
    tap(14); pvs_controls_read(&ctrl); assert(ctrl.mode == 2);
    pair(0, 0, 0, 255);
    tap(11); tick(60); pvs_controls_read(&ctrl); assert(ctrl.mode == 7);
    pair(0, 180, 0, 255);
    assert(!strcmp(screen[0], "DELAY") && !strcmp(screen[1], "0000 MS") && !strcmp(screen[2], "FDBK 050%"));
    /* Pickup threshold protects delay params until pot moves >= 800 counts. */
    raw1 += 799; raw2 -= 799; tick(60);
    assert(rendered_delay_ms == 0 && rendered_delay_fb == 50);
    /* Sweep Pot 1 (CCW 65535 -> 0 ms, CW 0 -> 1000 ms) and Pot 2 (CCW 65535 -> 0%, CW 0 -> 120%). */
    raw1 = 0; raw2 = 0; tick(60);
    assert(rendered_delay_ms == 1000 && rendered_delay_fb == 120);
    assert(!strcmp(screen[1], "1000 MS") && !strcmp(screen[2], "FDBK 120%"));
    raw1 = 65535; raw2 = 65535; tick(60);
    assert(rendered_delay_ms == 0 && rendered_delay_fb == 0);
    assert(!strcmp(screen[1], "0000 MS") && !strcmp(screen[2], "FDBK 000%"));
    /* Live delay modulation during speech. */
    during_word = change_delay_during_word;
    tap(1);
    during_word = NULL;
    assert(rendered_delay_ms >= 490 && rendered_delay_ms <= 505 && rendered_delay_fb == 120);
    /* # enters Delay FX (cyan) for Delay Mix & Delay Bit Depth. */
    tap(12); tick(60); pvs_controls_read(&ctrl); assert(ctrl.mode == 8);
    pair(0, 0, 220, 255);
    assert(!strcmp(screen[0], "DELAY FX") && !strcmp(screen[1], "MIX 050%") && !strcmp(screen[2], "DLY 8 BIT"));
    /* Pickup threshold protects Delay FX params until pot moves >= 800 counts. */
    raw1 += 799; raw2 += 799; tick(60);
    assert(rendered_delay_mix == 50 && rendered_delay_bits == 8);
    /* Sweep Pot 1 (CCW 65535 -> 0%, CW 0 -> 100%) and Pot 2 (CCW 65535 -> 1 bit, CW 0 -> 8 bit). */
    raw1 = 0; raw2 = 0; tick(60);
    assert(rendered_delay_mix == 100 && rendered_delay_bits == 8);
    assert(!strcmp(screen[1], "MIX 100%") && !strcmp(screen[2], "DLY 8 BIT"));
    raw1 = 65535; raw2 = 65535; tick(60);
    assert(rendered_delay_mix == 0 && rendered_delay_bits == 1);
    assert(!strcmp(screen[1], "MIX 000%") && !strcmp(screen[2], "DLY 1 BIT"));
    /* Live Delay FX modulation during speech. */
    during_word = change_delay_during_word;
    tap(1);
    during_word = NULL;
    assert(rendered_delay_mix >= 49 && rendered_delay_mix <= 51 && rendered_delay_bits == 8);
    /* Tapping # again toggles back to last mode (Delay) and retains all delay settings. */
    tap(12); tick(60); pvs_controls_read(&ctrl); assert(ctrl.mode == 7);
    pair(0, 180, 0, 255);
    assert(rendered_delay_ms >= 490 && rendered_delay_fb == 120);
    assert(rendered_delay_mix >= 49 && rendered_delay_mix <= 51 && rendered_delay_bits == 8);
    /* Sample -> * (Delay) -> * toggles back to Sample. */
    tap(14); pvs_controls_read(&ctrl); assert(ctrl.mode == 2);
    tap(11); pvs_controls_read(&ctrl); assert(ctrl.mode == 7);
    tap(11); pvs_controls_read(&ctrl); assert(ctrl.mode == 2);
    /* USB MIDI CC 26 (delay time), CC 27 (feedback), CC 28 (mix), CC 29 (delay bits). */
    pvs_midi_cc(26, 64); pvs_midi_cc(27, 64);
    assert(rendered_delay_ms >= 500 && rendered_delay_ms <= 508);
    assert(rendered_delay_fb >= 60 && rendered_delay_fb <= 61);
    pvs_midi_cc(26, 0);
    assert(rendered_delay_ms == 0);
    pvs_midi_cc(28, 127); assert(rendered_delay_mix == 100);
    pvs_midi_cc(28, 0); assert(rendered_delay_mix == 0);
    pvs_midi_cc(28, 64); assert(rendered_delay_mix == 50);
    pvs_midi_cc(29, 0); assert(rendered_delay_bits == 1);
    pvs_midi_cc(29, 64); assert(rendered_delay_bits == 5);
    pvs_midi_cc(29, 127); assert(rendered_delay_bits == 8);
    /* Other mode buttons exit Sample/Delay/Delay FX cleanly; A enters Voice Speed/Pitch then Mouth/Throat. */
    tap(11); pvs_controls_read(&ctrl); assert(ctrl.mode == 7);
    tap(12); pvs_controls_read(&ctrl); assert(ctrl.mode == 8);
    tap(13); tick(60); pvs_controls_read(&ctrl); assert(ctrl.mode == 0);
    pair(0, 0, 0, 0); pair(6, 0, 0, 0);
    assert(!strcmp(screen[0], "VOICE") && !strcmp(screen[1], "SPEED 072") && !strcmp(screen[2], "PITCH 096"));
    tap(13); tick(60); pvs_controls_read(&ctrl); assert(ctrl.mode == 1);
    pair(0, 0, 0, 0); pair(6, 255, 255, 255);
    assert(!strcmp(screen[0], "VOICE") && !strcmp(screen[1], "MOUTH 128") && !strcmp(screen[2], "THROAT 128"));
}

static unsigned mid_speech_modes[4];
static void tap_modes_during_speech(unsigned word) {
    if (word == 0) {
        /* Press then release B during word 0 -> Sample immediately. */
        matrix_event.down = matrix_event.pressed = (1u << 13);
        matrix_event.released = 0;
        service_callback(service_context);
        matrix_event.down = matrix_event.pressed = 0;
        matrix_event.released = (1u << 13);
        service_callback(service_context);
        pvs_controls_t c; pvs_controls_read(&c); mid_speech_modes[0] = c.mode;
        assert(audio_busy && c.mode == 2);
        pair(0, 0, 0, 255);
        /* Press * -> Delay immediately without interrupting speech. */
        matrix_event.down = matrix_event.pressed = (1u << 10);
        matrix_event.released = 0;
        service_callback(service_context);
        matrix_event.down = matrix_event.pressed = 0;
        matrix_event.released = (1u << 10);
        service_callback(service_context);
        pvs_controls_read(&c); mid_speech_modes[1] = c.mode;
        assert(audio_busy && c.mode == 7);
        pair(0, 180, 0, 255);
    } else if (word == 1) {
        /* Press # -> Delay FX immediately without interrupting speech. */
        matrix_event.down = matrix_event.pressed = (1u << 11);
        matrix_event.released = 0;
        service_callback(service_context);
        matrix_event.down = matrix_event.pressed = 0;
        matrix_event.released = (1u << 11);
        service_callback(service_context);
        pvs_controls_t c; pvs_controls_read(&c); mid_speech_modes[2] = c.mode;
        assert(audio_busy && c.mode == 8);
        pair(0, 0, 220, 255);
        /* Press # again -> toggles back to Delay immediately. */
        matrix_event.down = matrix_event.pressed = (1u << 11);
        matrix_event.released = 0;
        service_callback(service_context);
        matrix_event.down = matrix_event.pressed = 0;
        matrix_event.released = (1u << 11);
        service_callback(service_context);
        pvs_controls_read(&c); mid_speech_modes[3] = c.mode;
        assert(audio_busy && c.mode == 7);
        pair(0, 180, 0, 255);
    }
}
static void test_mode_switch_during_speech(void) {
    boot();
    during_word = tap_modes_during_speech;
    tap(1);
    during_word = NULL;
    assert(spoken_count == 2);
    assert(mid_speech_modes[0] == 2 && mid_speech_modes[1] == 7 &&
           mid_speech_modes[2] == 8 && mid_speech_modes[3] == 7);
}

static void test_idle_display(void) {
    boot(); tick(3100);
    assert(!strcmp(screen[0],"VOICE") && !strcmp(screen[1],"SPEED 072") && !strcmp(screen[2],"PITCH 096"));
    raw1 += 799; raw2 -= 799; tick(60);
    assert(rendered_voice.speed == 72 && rendered_voice.pitch == 96);
    raw1 = 65535; raw2 = 0; tick(60);
    assert(!speech_calls && rendered_voice.speed == 1 && rendered_voice.pitch == 10);
    assert(!strcmp(screen[0],"VOICE") && !strcmp(screen[1],"SPEED 001") && !strcmp(screen[2],"PITCH 010"));
    tap(14); tick(60);
    assert(!strcmp(screen[0],"SAMPLE") && !strcmp(screen[1],"22050 HZ"));
    raw1=0; raw2=65535; tick(60);
    assert(!strcmp(screen[1],"88200 HZ") && !strcmp(screen[2],"8 BIT"));
    raw1=65535; raw2=0; tick(60);
    assert(!strcmp(screen[1],"08000 HZ") && !strcmp(screen[2],"1 BIT"));
    tap(15); tick(60);
    assert(!strcmp(screen[0],"CHROMATIC") && !strcmp(screen[2],"PITCH 010"));
    raw2=65535; tick(60);
    assert(!strcmp(screen[2],"PITCH 255") && !speech_calls);
    /* From Chromatic, first A tap returns to Voice Speed/Pitch; second A tap cycles to Voice Mouth/Throat. */
    tap(13); tick(60);
    assert(!strcmp(screen[0],"VOICE") && !strcmp(screen[1],"SPEED 001") && !strcmp(screen[2],"PITCH 255"));
    tap(13); tick(60); raw1=0; raw2=0; tick(60);
    assert(!strcmp(screen[0],"VOICE") && !strcmp(screen[1],"MOUTH 255") && !strcmp(screen[2],"THROAT 255"));
    /* Redraws even when Speed/Pitch values equal Mouth/Throat values. */
    tap(13); tick(60); raw1=65535; raw2=65535; tick(60); raw1=0; tick(60);
    assert(!strcmp(screen[0],"VOICE") && !strcmp(screen[1],"SPEED 255") && !strcmp(screen[2],"PITCH 255"));
    tap(13); tick(60);
    assert(!strcmp(screen[0],"VOICE") && !strcmp(screen[1],"MOUTH 255") && !strcmp(screen[2],"THROAT 255"));
}

static void test_display_notices(void) {
    boot(); tick(60);
    assert(!strcmp(screen[0],"BANK 1") && !strcmp(screen[1],"LOADED"));
    tick(1500); assert(!strcmp(screen[0],"VOICE"));
    tap(16); tap(2); tick(60);
    assert(bank_screen_active && bank_screen_bank == 2);
    tap(16); tick(60); assert(!bank_screen_active && !strcmp(screen[0],"VOICE"));
    lock_short(15,1); tick(60);
    assert(!strcmp(screen[0],"PARAMETER") && !strcmp(screen[1],"LOCKED"));
    press(16); press(1); tick(2000); release(1); release(16); tick(60);
    assert(!strcmp(screen[0],"PRESET") && !strcmp(screen[1],"STORED"));
    recall_preset_chord(1); tick(60);
    assert(!strcmp(screen[0],"PRESET") && !strcmp(screen[1],"LOADED"));
    tick(1500); assert(!strcmp(screen[0],"VOICE"));
    press(13); press(16); tick(60); tick(60);
    assert(!strcmp(screen[0],"USB EDIT") && !strcmp(screen[1],"SAVE FILES") && !strcmp(screen[2],"EJECT FILES"));
    tick(4000); assert(!strcmp(screen[0],"USB EDIT"));
}

static bool saw_locked_delay, saw_unlocked_fx, saw_locked_fx;
static void locked_display_during_word(unsigned word) {
    if (word == 0) {
        /* Started in DELAY mode with LOCK_DELAY: shows locked banner + locked values. */
        assert(screen_locked && !strcmp(screen[0], "DELAY"));
        assert(!strcmp(screen[1], "0320 MS") && !strcmp(screen[2], "FDBK 070%"));
        saw_locked_delay = true;
        /* Tap # mid-speech to switch into DELAY FX (unlocked) -> normal banner + global values. */
        matrix_event.down = 0;
        matrix_event.pressed = matrix_event.released = (1u << 11);
    } else if (word == 1) {
        assert(!screen_locked && !strcmp(screen[0], "DELAY FX"));
        assert(!strcmp(screen[1], "MIX 050%") && !strcmp(screen[2], "DLY 8 BIT"));
        saw_unlocked_fx = true;
    }
}
static void locked_display_release_during_word(unsigned word) {
    if (word == 0) {
        assert(screen_locked && !strcmp(screen[0], "DELAY FX"));
        assert(!strcmp(screen[1], "MIX 080%") && !strcmp(screen[2], "DLY 3 BIT"));
        saw_locked_fx = true;
    }
}
static void test_locked_display(void) {
    disk_locks[0][0] = (phrase_lock_t){
        .flags = LOCK_DELAY,
        .voice = voice_values(72, 96, 128, 128, 22050, 8),
        .delay_ms = 320, .delay_feedback = 70, .delay_mix = 50, .delay_bits = 8
    };
    disk_locks[0][1] = (phrase_lock_t){
        .flags = LOCK_DELAY_FX,
        .voice = voice_values(72, 96, 128, 128, 22050, 8),
        .delay_ms = 0, .delay_feedback = 50, .delay_mix = 80, .delay_bits = 3
    };
    boot(); tick(3100);
    /* Enter DELAY mode while idle -> unlocked with global values. */
    tap(11); tick(60);
    assert(!screen_locked && !strcmp(screen[0], "DELAY"));
    assert(!strcmp(screen[1], "0000 MS") && !strcmp(screen[2], "FDBK 050%"));
    /* Play phrase 1 (LOCK_DELAY): OLED locks immediately, then unlocks when switching to # mid-speech. */
    during_word = locked_display_during_word;
    tap(1);
    during_word = NULL;
    assert(saw_locked_delay && saw_unlocked_fx);
    /* Play phrase 2 while already in DELAY FX mode -> locked banner with locked Mix/Bits, then unlocks when done. */
    during_word = locked_display_release_during_word;
    tap(2);
    during_word = NULL;
    assert(saw_locked_fx);
    assert(!screen_locked && !strcmp(screen[0], "DELAY FX"));
    assert(!strcmp(screen[1], "MIX 050%") && !strcmp(screen[2], "DLY 8 BIT"));
}

static void boot_during_word(unsigned word) {
    if (!word) {
        during_word = NULL;
        matrix_event.down = matrix_event.pressed = (1u << 13) | (1u << 14);
    }
}
static void test_bootsel(void) {
    boot();
    during_word = boot_during_word;
    press(1);
    assert(spoken_count == 1 && !audio_busy);
    tick(1);
    assert(!pvs_bootsel_ready() && !edit_active);
    assert(!strcmp(screen[0],"FIRMWARE") && !strcmp(screen[1],"FLASH"));
    assert(!strcmp(screen[2],"BUILD 042"));
    tick(1499); assert(!pvs_bootsel_ready());
    tick(1); assert(pvs_bootsel_ready());
}
static void test_bootsel_eject(void) {
    boot();
    edit_active = true;
    pvs_request_bootsel();
    tick(1);
    assert(!pvs_bootsel_ready());
    edit_active = false;
    tick(1);
    assert(!pvs_bootsel_ready());
    tick(1500); assert(pvs_bootsel_ready());
}

static void test_companion_controls(void) {
    boot();
    pvs_controls_t state;
    pvs_controls_read(&state);
    assert(state.editable && !state.hardware_mask && !state.lock_mask && state.mode == 0);
    assert(!strcmp(pvs_controls_set("speed", 88), "ok"));
    assert(!strcmp(pvs_controls_set("pitch", 101), "ok"));
    assert(!strcmp(pvs_controls_set("mouth", 150), "ok"));
    assert(!strcmp(pvs_controls_set("throat", 151), "ok"));
    assert(!strcmp(pvs_controls_set("rate", 16000), "ok"));
    assert(!strcmp(pvs_controls_set("bits", 4), "ok"));
    tick(100);
    pvs_controls_read(&state);
    assert(state.voice.speed == 88 && state.voice.pitch == 101);
    assert(state.voice.mouth == 150 && state.voice.throat == 151);
    assert(state.voice.sample_rate == 16000 && state.voice.bit_depth == 4);
    assert(rendered_voice.speed == 88 && rendered_voice.sample_rate == 16000);
    assert(!strcmp(pvs_controls_set("speed", 0), "range"));
    assert(!strcmp(pvs_controls_set("mouth", 256), "range"));
    assert(!strcmp(pvs_controls_set("rate", 7999), "range"));
    assert(!strcmp(pvs_controls_set("rate", 88201), "range"));
    assert(!strcmp(pvs_controls_set("bits", 9), "range"));
    assert(!strcmp(pvs_controls_set("nope", 1), "parameter"));
    /* Movement wins even if no display/control tick has processed it yet. */
    raw1 += 800;
    assert(!strcmp(pvs_controls_set("speed", 99), "hardware"));
    tick(60); pvs_controls_read(&state);
    assert(state.hardware_mask == 1 && state.voice.speed != 99);
    assert(!strcmp(pvs_controls_set("pitch", 111), "ok"));
    tap(13); /* Voice frees speed/pitch and rearms mouth/throat. */
    assert(!strcmp(pvs_controls_set("speed", 99), "ok"));
    assert(!strcmp(pvs_controls_set("mouth", 160), "ok"));
    raw1 += 799; tick(60);
    pvs_controls_read(&state); assert(state.voice.mouth == 160);
    ++raw1;
    assert(!strcmp(pvs_controls_set("mouth", 161), "hardware"));
    tap(15); raw2 += 800;
    assert(!strcmp(pvs_controls_set("pitch", 112), "hardware"));
    assert(!preset_writes && !lock_writes);
    edit_active = true;
    assert(!strcmp(pvs_controls_set("bits", 5), "unavailable"));
    edit_active = false; pvs_request_bootsel();
    assert(!strcmp(pvs_controls_set("bits", 5), "unavailable"));
}

static void companion_during_word(unsigned word) {
    if (word) return;
    pvs_controls_t state; pvs_controls_read(&state);
    assert(state.busy && state.lock_mask == 12);
    assert(!strcmp(pvs_controls_set("mouth", 200), "locked"));
    assert(!strcmp(pvs_controls_set("speed", 91), "ok"));
    assert(!strcmp(pvs_controls_set("rate", 16000), "ok"));
    assert(rendered_voice.speed == 72); /* Preserve the in-flight word. */
}
static void test_companion_word(void) {
    disk_locks[0][0].flags = LOCK_VOICE;
    disk_locks[0][0].voice = voice_values(72, 96, 180, 181, 22050, 8);
    boot(); during_word = companion_during_word;
    tap(1);
    assert(spoken_count == 2);
    assert(spoken[0].voice.speed == 72 && spoken[0].voice.mouth == 180);
    assert(spoken[0].rate_after_service == 16000);
    assert(spoken[1].voice.speed == 91 && spoken[1].voice.sample_rate == 16000);
    pvs_controls_t state; pvs_controls_read(&state);
    assert(!state.lock_mask && state.voice.mouth == 128);
}

static void test_midi_controls(void) {
    boot();
    pvs_controls_t state;
    for (unsigned value=0;value<128;++value) {
        for(unsigned cc=20;cc<=25;++cc) pvs_midi_cc((uint8_t)cc,(uint8_t)value);
        pvs_controls_read(&state);
        assert(state.voice.speed==1+(value*254+63)/127);
        assert(state.voice.pitch==(value*255+63)/127);
        assert(state.voice.mouth==(value*255+63)/127);
        assert(state.voice.throat==(value*255+63)/127);
        assert(state.voice.sample_rate==8000+(value*80200+63)/127);
        assert(state.voice.bit_depth==1+(value*7+63)/127);
    }
    raw1=65535; tick(60); pvs_controls_read(&state); assert(state.hardware_mask&1);
    pvs_midi_cc(20,127); tick(60); pvs_controls_read(&state);
    assert(state.voice.speed==255 && !(state.hardware_mask&1));
    raw1-=799; tick(60); pvs_controls_read(&state); assert(state.voice.speed==255);
    --raw1; tick(60); pvs_controls_read(&state); assert(state.voice.speed!=255);
    pvs_midi_cc(19,0); pvs_midi_cc(26,0); pvs_midi_cc(21,255);
    pvs_controls_read(&state); assert(state.voice.pitch==255);
    edit_active=true; pvs_midi_cc(22,0); pvs_midi_note(36,127); tick(1);
    pvs_controls_read(&state); assert(state.voice.mouth==255 && !speech_calls);
    assert(!preset_writes&&!lock_writes);
}
static void test_midi_notes(void) {
    boot();
    pvs_midi_note(35,127);pvs_midi_note(46,127);pvs_midi_note(47,127);pvs_midi_note(36,0);tick(1);
    assert(!speech_calls);
    for(unsigned note=36;note<=45;++note){
        clear_spoken();pvs_midi_note((uint8_t)note,100);tick(1);
        assert(spoken_count==2);
        if(note==36)assert(!strcmp(spoken[0].text,"hello"));
        else if(note==37)assert(spoken[0].phonetic);
        else{char expected[16];snprintf(expected,sizeof expected,"phrase%u",note-35);assert(!strcmp(spoken[1].text,expected));}
    }
    tap(15);clear_spoken();pvs_midi_note(36,127);tick(1);
    assert(!strcmp(spoken[0].text,"hello")); /* Notes always address bank keys. */
    tap(16);clear_spoken();pvs_midi_note(45,127);tick(1);
    assert(!strcmp(spoken[1].text,"phrase10") && !preset_writes);
    clear_spoken();pvs_midi_note(36,127);pvs_midi_note(38,127);tick(1);
    assert(spoken_count==2&&!strcmp(spoken[1].text,"phrase3")); /* Latest note wins. */
}
static void midi_interrupt_word(unsigned word) {
    if(word)return;
    during_word=NULL;
    pvs_midi_cc(22,127);pvs_midi_note(37,100);
}
static void test_midi_retrigger(void) {
    boot();during_word=midi_interrupt_word;
    pvs_midi_note(36,127);tick(1);
    assert(spoken_count==3 && !strcmp(spoken[0].text,"hello"));
    assert(spoken[1].phonetic && spoken[1].voice.mouth==255);
}
static void midi_locked_word(unsigned word) {
    (void)word;pvs_midi_cc(22,127);pvs_midi_cc(24,127);
}
static void test_midi_locks(void) {
    disk_locks[0][0].flags=LOCK_VOICE|LOCK_SAMPLE;
    disk_locks[0][0].voice=voice_values(72,96,180,181,12350,3);
    boot();during_word=midi_locked_word;pvs_midi_note(36,127);tick(1);
    assert(spoken_count==2);
    for(unsigned i=0;i<2;++i){assert(spoken[i].voice.mouth==180);assert(spoken[i].rate_after_service==12350);}
    pvs_controls_t state;pvs_controls_read(&state);
    assert(state.voice.mouth==255&&state.voice.sample_rate==88200);
    assert(rendered_voice.mouth==255&&rendered_voice.sample_rate==88200);
}

static void metadata_during_word(unsigned word) {
    (void)word;pvs_bank_state_t state;pvs_bank_read(&state);
    assert(state.playing==0);
}
static void test_phrase_metadata(void) {
    boot();pvs_bank_state_t before,after;pvs_bank_read(&before);
    assert(before.bank==1&&before.revision>0&&before.playing==-1);
    pvs_phrase_chunk_t phrase;
    for(unsigned key=0;key<PVS_PHRASE_KEYS;++key){
        assert(pvs_phrase_chunk(key,0,&phrase));
        assert(phrase.bank==1&&phrase.revision==before.revision&&phrase.length>0);
        assert(phrase.kind==(key==1?'P':'S')&&!phrase.locks);
    }
    lock_short(13,3);pvs_bank_read(&after);assert(after.revision>before.revision);
    assert(pvs_phrase_chunk(2,0,&phrase)&&phrase.locks==(LOCK_VOICE|LOCK_PITCH));
    before=after;press(13);press(3);tick(2000);release(3);release(13);
    pvs_bank_read(&after);assert(after.revision>before.revision);
    assert(pvs_phrase_chunk(2,0,&phrase)&&!phrase.locks);
    during_word=metadata_during_word;
    assert(!strcmp(pvs_trigger_key(0),"ok"));tick(1);during_word=NULL;
    pvs_bank_read(&after);assert(after.playing==-1);
    select_bank(2);pvs_bank_read(&after);assert(after.bank==2);
    assert(pvs_phrase_chunk(0,0,&phrase));assert(!memcmp(phrase.text,"bank2 phrase1",13));
    edit_active=true;assert(!strcmp(pvs_trigger_key(0),"unavailable"));
}
static void test_phrase_long(void) {
    for(unsigned i=0;i<sizeof bank_one_text-1;++i)bank_one_text[i]=(char)('A'+i%26);
    bank_one_text[sizeof bank_one_text-1]=0;
    boot();char collected[PVS_MAX_PHRASE]={0};pvs_phrase_chunk_t phrase;
    for(unsigned chunk=0;chunk<8;++chunk){
        assert(pvs_phrase_chunk(0,chunk,&phrase));
        assert(phrase.length==383&&phrase.count==(chunk==7?47:48));
        memcpy(collected+chunk*48,phrase.text,phrase.count);
    }
    assert(!strcmp(collected,bank_one_text));
    assert(!pvs_phrase_chunk(10,0,&phrase)&&!pvs_phrase_chunk(0,8,&phrase));
    assert(pvs_phrase_chunk(1,7,&phrase)&&phrase.count==0);
}
static void test_phrase_empty(void) {
    mock_phrase_count=3;boot();pvs_phrase_chunk_t phrase;
    assert(pvs_phrase_chunk(9,0,&phrase)&&phrase.kind=='E'&&!phrase.length&&!phrase.count&&!phrase.locks);
    assert(!strcmp(pvs_trigger_key(9),"range"));
}

static void test_raw_pots(void) {
    raw1 = 10000; raw2 = 20000;
    boot();
    pvs_pots_t pots;
    pvs_pots_read(&pots);
    assert(pots.raw[0] == 10000 && pots.raw[1] == 20000 && pots.active_mask == 0 && pots.mode == 0);

    /* Bank mode (D): direct ADC readings and pickup active bits still report cleanly. */
    tap(16);
    pvs_pots_read(&pots);
    assert(pots.mode == 4 && pots.active_mask == 0);
    raw1 = 50000;
    pvs_pots_read(&pots);
    assert(pots.raw[0] == 50000 && pots.raw[1] == 20000 && pots.active_mask == 1 && pots.mode == 4);

    /* Delay (*) and Delay FX (#) modes also report direct ADC readings and pickup bits. */
    tap(11);
    pvs_pots_read(&pots);
    assert(pots.mode == 7 && pots.active_mask == 0);
    raw2 = 60000;
    pvs_pots_read(&pots);
    assert(pots.raw[0] == 50000 && pots.raw[1] == 60000 && pots.active_mask == 2 && pots.mode == 7);

    tap(12);
    pvs_pots_read(&pots);
    assert(pots.mode == 8 && pots.active_mask == 0);
    raw1 = 500; raw2 = 65000;
    pvs_pots_read(&pots);
    assert(pots.raw[0] == 500 && pots.raw[1] == 65000 && pots.active_mask == 3 && pots.mode == 8);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    if (!strcmp(argv[1], "bootsel")) { test_bootsel(); return 0; }
    if (!strcmp(argv[1], "bootsel_eject")) { test_bootsel_eject(); return 0; }
    if (!strcmp(argv[1], "phrase_metadata")) test_phrase_metadata();
    else if (!strcmp(argv[1], "phrase_long")) test_phrase_long();
    else if (!strcmp(argv[1], "phrase_empty")) test_phrase_empty();
    else if (!strcmp(argv[1], "midi_controls")) test_midi_controls();
    else if (!strcmp(argv[1], "midi_notes")) test_midi_notes();
    else if (!strcmp(argv[1], "midi_retrigger")) test_midi_retrigger();
    else if (!strcmp(argv[1], "midi_locks")) test_midi_locks();
    else if (!strcmp(argv[1], "companion_controls")) test_companion_controls();
    else if (!strcmp(argv[1], "companion_word")) test_companion_word();
    else if (!strcmp(argv[1], "startup")) test_startup();
    else if (!strcmp(argv[1], "modes_pickup")) test_modes_pickup();
    else if (!strcmp(argv[1], "pickup_threshold")) test_pickup_threshold();
    else if (!strcmp(argv[1], "live_modulation")) test_live_modulation();
    else if (!strcmp(argv[1], "word_modulation")) test_word_modulation();
    else if (!strcmp(argv[1], "chromatic_last")) test_chromatic_last();
    else if (!strcmp(argv[1], "presets")) test_presets();
    else if (!strcmp(argv[1], "bank_browser")) test_bank_browser();
    else if (!strcmp(argv[1], "locks")) test_locks();
    else if (!strcmp(argv[1], "locked_sample")) test_locked_sample();
    else if (!strcmp(argv[1], "edit")) test_edit();
    else if (!strcmp(argv[1], "format")) test_format();
    else if (!strcmp(argv[1], "bank_priority")) test_bank_priority();
    else if (!strcmp(argv[1], "retrigger")) test_retrigger();
    else if (!strcmp(argv[1], "edit_chord")) test_edit_chord();
    else if (!strcmp(argv[1], "exclusive_modes")) test_exclusive_modes();
    else if (!strcmp(argv[1], "delay_mode")) test_delay_mode();
    else if (!strcmp(argv[1], "mode_switch_during_speech")) test_mode_switch_during_speech();
    else if (!strcmp(argv[1], "idle_display")) test_idle_display();
    else if (!strcmp(argv[1], "display_notices")) test_display_notices();
    else if (!strcmp(argv[1], "locked_display")) test_locked_display();
    else if (!strcmp(argv[1], "raw_pots")) test_raw_pots();
    else assert(!"unknown scenario");
    printf("PASS %s\n", argv[1]);
    return 0;
}

void pvs_memory_init(void) {}
void pvs_memory_print_status(void) {}

void pvs_build_print_status(void) {}

void oled_init(void) {}
bool oled_splash_active(void) { return false; }
uint32_t oled_display_revision(void) { return 1u; }
void oled_show(const char *mode, const char *p1, const char *p2) {
    bank_screen_active = false;
    screen_locked = false;
    snprintf(screen[0],32,"%s",mode);
    snprintf(screen[1],32,"%s",p1);
    snprintf(screen[2],32,"%s",p2);
}
void oled_show_locked(const char *mode, const char *p1, const char *p2) {
    bank_screen_active = false;
    screen_locked = true;
    snprintf(screen[0],32,"%s",mode);
    snprintf(screen[1],32,"%s",p1);
    snprintf(screen[2],32,"%s",p2);
}
void oled_task(void) {}
void oled_print_status(void) {}

void oled_message(const char *top, const char *middle, const char *bottom) {
    bank_screen_active = false;
    screen_locked = false;
    snprintf(screen[0],32,"%s",top);
    snprintf(screen[1],32,"%s",middle);
    snprintf(screen[2],32,"%s",bottom);
}

void oled_notice(const char *top, const char *middle) { oled_message(top,middle,""); }

void oled_bank_list(unsigned bank, const char *const lines[10], unsigned count,
                    unsigned scroll_row, unsigned scroll_col) {
    bank_screen_active = true;
    bank_screen_bank = bank;
    bank_screen_count = count;
    bank_screen_row = scroll_row;
    bank_screen_col = scroll_col;
    snprintf(bank_screen_first, sizeof bank_screen_first, "%s",
             (lines && count && lines[0]) ? lines[0] : "");
}

bool storage_prepare_bootsel(void) { assert(!audio_busy && !edit_active); return true; }

unsigned pvs_build_number(void) { return 42; }
void oled_flash_screen(unsigned build) {
    char label[24]; snprintf(label,sizeof label,"BUILD %03u",build);
    oled_message("FIRMWARE","FLASH",label);
}
