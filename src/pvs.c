#include "oled.h"
#include "keypad.h"
#include "pvs_memory.h"
#include "build_info.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pvs.h"
#include "pvs_config.h"
#include "matrix.h"
#include "pots.h"
#include "storage.h"
#include "sam_pvs.h"
#include "audio_delay.h"
#include "ws2812.h"

typedef enum {
    POT_SPEED, POT_PITCH, POT_MOUTH, POT_THROAT, POT_RATE, POT_BITS,
    POT_CHROMATIC, POT_BANK_PAN, POT_BANK_SCROLL,
    POT_DELAY_TIME, POT_DELAY_FEEDBACK, POT_DELAY_MIX, POT_DELAY_BITS,
    POT_UNASSIGNED
} pot_context_t;
typedef struct {
    pot_context_t context;
    uint16_t reference;
    bool active;
} pickup_t;

typedef enum {
    MODE_VOICE_SP = 0,
    MODE_VOICE_MT = 1,
    MODE_SAMPLE   = 2,
    MODE_PITCH    = 3,
    MODE_BANK     = 4,
    MODE_DELAY    = 7,
    MODE_DELAY_FX = 8
} ui_mode_t;
#define KEY_DELAY 10u
#define KEY_DELAY_FX 11u
#define MODE_KEY_FIRST 10u
#define MODE_KEY_COUNT 6u
#define PHRASE_KEY_MASK ((uint16_t)((1u << PVS_PHRASE_KEYS) - 1u))
#define MODE_KEY_MASK 0xfc00u
enum {
    MOD_DELAY    = 0, /* key 10: * */
    MOD_DELAY_FX = 1, /* key 11: # */
    MOD_VOICE    = 2, /* key 12: A */
    MOD_SAMPLE   = 3, /* key 13: B */
    MOD_PITCH    = 4, /* key 14: C */
    MOD_BANK     = 5  /* key 15: D */
};

/* User-selected modes are mutually exclusive; A cycles Voice
 * (Speed/Pitch <-> Mouth/Throat), while B (Sample), C (Chromatic), D (Bank),
 * * (Delay), and # (Delay FX) toggle their mode on release and return to the
 * last mode selected when tapped again. Modifier chords retain their separate
 * semantics (including hold * / # + phrase for Delay / Delay FX locks). */
static ui_mode_t current_mode = MODE_VOICE_SP;
static ui_mode_t previous_mode = MODE_VOICE_SP;
static bool modifier_down[MODE_KEY_COUNT], modifier_used[MODE_KEY_COUNT];
static phrase_bank_t phrases;
static unsigned bank = 1, last_preset;
static unsigned bank_scroll_row, bank_scroll_col;
static uint32_t phrase_revision;
static sam_voice_t voice = {
    PVS_DEFAULT_SPEED, PVS_DEFAULT_PITCH, PVS_DEFAULT_MOUTH,
    PVS_DEFAULT_THROAT, PVS_DEFAULT_RATE, 8
};
static uint16_t delay_ms;
static uint8_t delay_feedback = AUDIO_DELAY_DEFAULT_FEEDBACK;
static uint8_t delay_mix = AUDIO_DELAY_DEFAULT_MIX;
static uint8_t delay_bits = AUDIO_DELAY_DEFAULT_BITS;
static pvs_preset_t presets[PVS_PHRASE_KEYS];
static uint16_t preset_valid;
static phrase_lock_t locks[PVS_PHRASE_KEYS];
static pickup_t pickup[2] = {{POT_UNASSIGNED, 0, false}, {POT_UNASSIGNED, 0, false}};
static phrase_t last_phrase;
static phrase_lock_t last_lock, active_lock;
static bool have_last_phrase, phrase_active;
static int last_button = -1;
#define PITCH_RATIO_ONE (1u << 20)
static uint32_t active_ratio_q20 = PITCH_RATIO_ONE;
static int lock_button = -1, preset_button = -1;
static uint8_t lock_group;
static uint32_t lock_started, preset_started;
static bool lock_cleared, preset_stored;
static bool initialized;
static int playing_button = -1;
static int requested_button = -1;
static bool requested_midi;
static int midi_button = -1;
static bool button_edit;
#define DEFERRED_EVENTS 64u
static matrix_state_t deferred[DEFERRED_EVENTS];
static unsigned deferred_read, deferred_count;

static bool boot_request, boot_ready, boot_prepared;
static uint32_t boot_screen_started;
void pvs_request_bootsel(void) {
    if (!boot_request)
        printf("BOOTSEL requested; eject the PVS editing disk first if mounted.\n");
    boot_request = true;
    sam_pvs_clear_delay();
    if (sam_pvs_is_busy()) sam_pvs_stop();
}
bool pvs_bootsel_ready(void) { return boot_ready; }

static bool edit_chord(matrix_state_t state) {
    const uint16_t boot_chord = (1u << 13) | (1u << 14);
    if ((state.down & boot_chord) == boot_chord && (state.pressed & boot_chord)) {
        modifier_used[MOD_SAMPLE] = modifier_used[MOD_PITCH] = true;
        pvs_request_bootsel();
        return true;
    }
    const uint16_t chord = (1u << 12) | (1u << 15);
    if ((state.down & chord) != chord || !(state.pressed & chord)) return false;
    button_edit = true;
    modifier_used[MOD_VOICE] = modifier_used[MOD_BANK] = true;
    sam_pvs_clear_delay();
    if (sam_pvs_is_busy()) sam_pvs_stop();
    printf("A+D: USB edit requested\n");
    return true;
}

/* Q20 fixed-point semitone ratios matching 2^(-n/12) without soft-float math. */
static const uint32_t pitch_ratios_q20[PVS_PHRASE_KEYS] = {
    1048576u, 989724u, 934175u, 881743u, 832256u, 785545u,
    741455u, 699841u, 660562u, 623487u
};
static const char *const pitch_names[PVS_PHRASE_KEYS] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A"
};
static const char *const context_names[] = {
    "speed", "pitch", "mouth", "throat", "sample rate", "bit depth",
    "chromatic pitch", "bank pan", "bank scroll",
    "delay time", "delay feedback", "delay mix", "delay bits", "unassigned"
};

static int map_raw(uint16_t raw, int minimum, int maximum) {
    /* Compute before division so descending ranges match Python int(float),
     * which truncates the whole positive mapped value, not its negative delta. */
    return (int)(((int64_t)minimum * 65535 + (int64_t)raw * (maximum - minimum)) / 65535);
}

static uint32_t rate_from_raw(uint16_t raw) {
    raw = (uint16_t)(65535u - raw);
    uint32_t rate;
    if (raw <= 32767u)
        rate = PVS_MIN_RATE + (uint32_t)raw * (PVS_DEFAULT_RATE - PVS_MIN_RATE) / 32767u;
    else
        rate = PVS_DEFAULT_RATE + (uint32_t)(raw - 32768u) * (PVS_MAX_RATE - PVS_DEFAULT_RATE) / 32767u;
    return rate / 50u * 50u;
}

static uint8_t bits_from_raw(uint16_t raw) {
    static const uint16_t boundaries[] = {13107, 26214, 36044, 45875, 52428, 57671, 61603};
    for (unsigned i = 0; i < 7; ++i)
        if (raw < boundaries[i]) return (uint8_t)(i + 1u);
    return 8;
}

static uint16_t delay_ms_from_raw(uint16_t raw) {
    raw = (uint16_t)(65535u - raw);
    if (raw < 655u) return 0u;
    const uint32_t span = 65535u - 655u;
    uint32_t ms = ((uint32_t)(raw - 655u) * AUDIO_DELAY_MAX_MS + span / 2u) / span;
    ms = (ms + 2u) / 5u * 5u;
    return ms > AUDIO_DELAY_MAX_MS ? AUDIO_DELAY_MAX_MS : (uint16_t)ms;
}

static uint8_t delay_fb_from_raw(uint16_t raw) {
    return (uint8_t)map_raw((uint16_t)(65535u - raw), 0, AUDIO_DELAY_MAX_FEEDBACK);
}

static uint8_t delay_mix_from_raw(uint16_t raw) {
    return (uint8_t)map_raw((uint16_t)(65535u - raw), 0, 100);
}

static uint8_t delay_bits_from_raw(uint16_t raw) {
    return bits_from_raw((uint16_t)(65535u - raw));
}

#define DISPLAY_NOTICE_US 3000000u
static char notice_top[24], notice_middle[24];
static uint32_t notice_started, notice_duration, notice_id;
static bool notice_active;
typedef struct {
    bool valid;
    uint8_t kind; /* 0=params, 1=usb_edit, 2=notice, 3=bank */
    const char *mode;
    uint32_t param1;
    uint32_t param2;
    uint32_t revision;
} display_cache_t;
static display_cache_t display_cache;
static void display_notice(const char *top, const char *middle) {
    snprintf(notice_top,sizeof notice_top,"%s",top);
    snprintf(notice_middle,sizeof notice_middle,"%s",middle);
    notice_started = time_us_32();
    notice_duration = !strcmp(middle,"LOADED") ? DISPLAY_NOTICE_US / 2u : DISPLAY_NOTICE_US;
    notice_active = true;
    ++notice_id;
    oled_notice(notice_top,notice_middle);
    if (!oled_splash_active()) {
        display_cache = (display_cache_t){.valid = true, .kind = 2, .revision = notice_id};
    } else {
        display_cache.valid = false;
    }
}

static unsigned bank_max_pan(void) {
    unsigned max_pan = 0u;
    for (unsigned i = 0; i < phrases.count && i < PVS_PHRASE_KEYS; ++i) {
        unsigned len = 0u;
        while (len < PVS_MAX_PHRASE && phrases.item[i].text[len]) ++len;
        if (len > OLED_BANK_VISIBLE_COLS) {
            unsigned pan = len - OLED_BANK_VISIBLE_COLS;
            if (pan > max_pan) max_pan = pan;
        }
    }
    return max_pan;
}

static void update_pots(bool announce);
static void update_contexts(bool force);
static void update_leds(void);

static uint8_t mode_lock_flag(ui_mode_t mode) {
    switch (mode) {
        case MODE_VOICE_SP: case MODE_PITCH: return LOCK_PITCH;
        case MODE_VOICE_MT: return LOCK_VOICE;
        case MODE_SAMPLE: return LOCK_SAMPLE;
        case MODE_DELAY: return LOCK_DELAY;
        case MODE_DELAY_FX: return LOCK_DELAY_FX;
        default: return 0;
    }
}

static void display_task_run(bool force) {
    static uint32_t last_update;
    uint32_t now = time_us_32();
    if (force || (uint32_t)(now - last_update) >= 50000u) {
        last_update = now;
        if (((!sam_pvs_is_busy() && !phrase_active) || sam_pvs_in_tail()) && !storage_edit_active())
            update_pots(false);
        if (oled_splash_active()) {
            display_cache.valid = false;
        } else if (storage_edit_active()) {
            notice_active = false;
            if (!display_cache.valid || display_cache.kind != 1) {
                oled_message("USB EDIT","SAVE FILES","EJECT FILES");
                display_cache = (display_cache_t){.valid = true, .kind = 1};
            }
        } else if (notice_active && (uint32_t)(now-notice_started) < notice_duration) {
            if (!display_cache.valid || display_cache.kind != 2 || display_cache.revision != notice_id) {
                oled_notice(notice_top,notice_middle);
                display_cache = (display_cache_t){.valid = true, .kind = 2, .revision = notice_id};
            }
        } else if (current_mode == MODE_BANK) {
            notice_active = false;
            unsigned visible_count = phrases.count > PVS_PHRASE_KEYS ? PVS_PHRASE_KEYS : phrases.count;
            uint32_t rev = phrase_revision ^ (bank << 24u) ^ (visible_count << 16u);
            if (!display_cache.valid || display_cache.kind != 3 ||
                display_cache.param1 != bank_scroll_row ||
                display_cache.param2 != bank_scroll_col ||
                display_cache.revision != rev) {
                const char *lines[PVS_PHRASE_KEYS] = {0};
                for (unsigned i = 0; i < visible_count; ++i)
                    lines[i] = phrases.item[i].text;
                oled_bank_list(bank, lines, visible_count, bank_scroll_row, bank_scroll_col);
                display_cache = (display_cache_t){
                    .valid = true, .kind = 3,
                    .param1 = bank_scroll_row, .param2 = bank_scroll_col, .revision = rev
                };
            }
        } else {
            notice_active = false;
            bool locked = phrase_active && (active_lock.flags & mode_lock_flag(current_mode)) != 0;
            const char *mode = current_mode == MODE_DELAY_FX ? "DELAY FX" :
                current_mode == MODE_DELAY ? "DELAY" :
                current_mode == MODE_SAMPLE ? "SAMPLE" :
                current_mode == MODE_PITCH ? "CHROMATIC" : "VOICE";
            uint32_t page = (current_mode == MODE_VOICE_MT ? 1u : 0u) | (locked ? 2u : 0u);
            uint32_t p1 = current_mode == MODE_DELAY_FX ? (locked ? active_lock.delay_mix : delay_mix) :
                current_mode == MODE_DELAY ? (locked ? active_lock.delay_ms : delay_ms) :
                current_mode == MODE_SAMPLE ? (locked ? active_lock.voice.sample_rate : voice.sample_rate) :
                current_mode == MODE_VOICE_MT ? (locked ? active_lock.voice.mouth : voice.mouth) :
                (locked ? active_lock.voice.speed : voice.speed);
            uint32_t p2 = current_mode == MODE_DELAY_FX ? (locked ? active_lock.delay_bits : delay_bits) :
                current_mode == MODE_DELAY ? (locked ? active_lock.delay_feedback : delay_feedback) :
                current_mode == MODE_SAMPLE ? (locked ? active_lock.voice.bit_depth : voice.bit_depth) :
                current_mode == MODE_VOICE_MT ? (locked ? active_lock.voice.throat : voice.throat) :
                (locked ? active_lock.voice.pitch : voice.pitch);
            if (!display_cache.valid || display_cache.kind != 0 ||
                display_cache.mode != mode || display_cache.param1 != p1 ||
                display_cache.param2 != p2 || display_cache.revision != page) {
                char first[24], second[24];
                if (current_mode == MODE_DELAY_FX) {
                    snprintf(first,sizeof first,"MIX %03u%%",(unsigned)p1);
                    snprintf(second,sizeof second,"DLY %u BIT",(unsigned)p2);
                } else if (current_mode == MODE_DELAY) {
                    snprintf(first,sizeof first,"%04u MS",(unsigned)p1);
                    snprintf(second,sizeof second,"FDBK %03u%%",(unsigned)p2);
                } else if (current_mode == MODE_SAMPLE) {
                    snprintf(first,sizeof first,"%05lu HZ",(unsigned long)p1);
                    snprintf(second,sizeof second,"%u BIT",(unsigned)p2);
                } else if (current_mode == MODE_VOICE_MT) {
                    snprintf(first,sizeof first,"MOUTH %03u",(unsigned)p1);
                    snprintf(second,sizeof second,"THROAT %03u",(unsigned)p2);
                } else {
                    snprintf(first,sizeof first,"SPEED %03u",(unsigned)p1);
                    snprintf(second,sizeof second,"PITCH %03u",(unsigned)p2);
                }
                if (locked) oled_show_locked(mode,first,second);
                else oled_show(mode,first,second);
                display_cache = (display_cache_t){
                    .valid = true, .kind = 0, .mode = mode, .param1 = p1, .param2 = p2, .revision = page
                };
            }
        }
    }
    oled_task();
}

static void display_task(void) { display_task_run(false); }

static void print_voice(void) {
    printf("Speed:%u Pitch:%u Mouth:%u Throat:%u Rate:%luHz Bits:%u\n",
           voice.speed, voice.pitch, voice.mouth, voice.throat,
           (unsigned long)voice.sample_rate, voice.bit_depth);
}

static void update_leds(void) {
    ws2812_clear();
    for (unsigned i = 0; i < 2; ++i) {
        if (current_mode == MODE_SAMPLE) ws2812_set(i, 0, 0, 255);
        else if (current_mode == MODE_DELAY) ws2812_set(i, 180, 0, 255);
        else if (current_mode == MODE_DELAY_FX) ws2812_set(i, 0, 220, 255);
        if (current_mode == MODE_BANK) ws2812_set(i + 2, 0, 255, 0);
        if (current_mode == MODE_PITCH) ws2812_set(i + 4, 255, 0, 0);
        if (current_mode == MODE_VOICE_MT) ws2812_set(i + 6, 255, 255, 255);
    }
    ws2812_show();
}

static void update_contexts(bool force) {
    pot_context_t contexts[2] = {
        current_mode == MODE_BANK ? POT_BANK_PAN :
            current_mode == MODE_DELAY_FX ? POT_DELAY_MIX :
            current_mode == MODE_DELAY ? POT_DELAY_TIME :
            current_mode == MODE_SAMPLE ? POT_RATE :
            current_mode == MODE_VOICE_MT ? POT_MOUTH : POT_SPEED,
        current_mode == MODE_BANK ? POT_BANK_SCROLL :
            current_mode == MODE_DELAY_FX ? POT_DELAY_BITS :
            current_mode == MODE_DELAY ? POT_DELAY_FEEDBACK :
            current_mode == MODE_PITCH ? POT_CHROMATIC :
            current_mode == MODE_SAMPLE ? POT_BITS :
            current_mode == MODE_VOICE_MT ? POT_THROAT : POT_PITCH
    };
    uint16_t raw[2];
    pots_read(&raw[0], &raw[1]);
    for (unsigned i = 0; i < 2; ++i) {
        if (force || contexts[i] != pickup[i].context) {
            pickup[i] = (pickup_t){contexts[i], raw[i], false};
            printf("Pot%u -> %s (waiting for movement)\n", i + 1, context_names[contexts[i]]);
        }
    }
}

static bool pot_moved(unsigned pot, uint16_t raw) {
    if (!pickup[pot].active && abs((int)raw - (int)pickup[pot].reference) >= PVS_PICKUP_THRESHOLD) {
        pickup[pot].active = true;
        printf("Pot%u active\n", pot + 1);
    }
    return pickup[pot].active;
}

static bool context_locked(pot_context_t context, uint8_t flags) {
    switch (context) {
        case POT_SPEED: case POT_PITCH: case POT_CHROMATIC: return (flags & LOCK_PITCH) != 0;
        case POT_MOUTH: case POT_THROAT: return (flags & LOCK_VOICE) != 0;
        case POT_RATE: case POT_BITS: return (flags & LOCK_SAMPLE) != 0;
        case POT_DELAY_TIME: case POT_DELAY_FEEDBACK: return (flags & LOCK_DELAY) != 0;
        case POT_DELAY_MIX: case POT_DELAY_BITS: return (flags & LOCK_DELAY_FX) != 0;
        default: return false;
    }
}

static void effective_delay(void) {
    uint16_t eff_ms = delay_ms;
    uint8_t eff_fb = delay_feedback;
    uint8_t eff_mix = delay_mix;
    uint8_t eff_bits = delay_bits;
    if (phrase_active) {
        if (active_lock.flags & LOCK_DELAY) {
            eff_ms = active_lock.delay_ms;
            eff_fb = active_lock.delay_feedback;
        }
        if (active_lock.flags & LOCK_DELAY_FX) {
            eff_mix = active_lock.delay_mix;
            eff_bits = active_lock.delay_bits;
        }
    }
    sam_pvs_set_delay(eff_ms, eff_fb);
    sam_pvs_set_delay_fx(eff_mix, eff_bits);
}

static void effective_voice(void) {
    sam_voice_t effective = voice;
    if (phrase_active) {
        if (active_lock.flags & LOCK_PITCH) {
            effective.speed = active_lock.voice.speed;
            effective.pitch = active_lock.voice.pitch;
        }
        if (active_lock.flags & LOCK_VOICE) {
            effective.mouth = active_lock.voice.mouth;
            effective.throat = active_lock.voice.throat;
        }
        if (active_lock.flags & LOCK_SAMPLE) {
            effective.sample_rate = active_lock.voice.sample_rate;
            effective.bit_depth = active_lock.voice.bit_depth;
        }
    }
    unsigned pitch = active_ratio_q20 == PITCH_RATIO_ONE ? effective.pitch :
        (unsigned)(((uint32_t)effective.pitch * active_ratio_q20 + (PITCH_RATIO_ONE >> 1u)) >> 20u);
    if (pitch < 1u) pitch = 1u;
    if (pitch > 255u) pitch = 255u;
    effective.pitch = (uint8_t)pitch;
    sam_pvs_set_voice(&effective);
}

static void update_pots(bool announce) {
    uint16_t raw[2];
    sam_voice_t old = voice;
    uint16_t old_delay_ms = delay_ms;
    uint8_t old_delay_fb = delay_feedback;
    uint8_t old_delay_mix = delay_mix;
    uint8_t old_delay_bits = delay_bits;
    uint8_t flags = phrase_active ? active_lock.flags : 0;
    pots_read(&raw[0], &raw[1]);
    for (unsigned i = 0; i < 2; ++i) {
        pot_context_t context = pickup[i].context;
        if (context_locked(context, flags) || !pot_moved(i, raw[i])) continue;
        switch (context) {
            case POT_SPEED: voice.speed = (uint8_t)map_raw(raw[i], 255, 1); break;
            case POT_PITCH: case POT_CHROMATIC: voice.pitch = (uint8_t)map_raw(raw[i], 10, 255); break;
            case POT_MOUTH: voice.mouth = (uint8_t)map_raw(raw[i], 255, 1); break;
            case POT_THROAT: voice.throat = (uint8_t)map_raw(raw[i], 255, 1); break;
            case POT_RATE: voice.sample_rate = rate_from_raw(raw[i]); break;
            case POT_BITS: voice.bit_depth = bits_from_raw(raw[i]); break;
            case POT_DELAY_TIME: delay_ms = delay_ms_from_raw(raw[i]); break;
            case POT_DELAY_FEEDBACK: delay_feedback = delay_fb_from_raw(raw[i]); break;
            case POT_DELAY_MIX: delay_mix = delay_mix_from_raw(raw[i]); break;
            case POT_DELAY_BITS: delay_bits = delay_bits_from_raw(raw[i]); break;
            case POT_BANK_PAN: {
                unsigned max_pan = bank_max_pan();
                bank_scroll_col = max_pan ? (unsigned)(((uint32_t)raw[i] * (max_pan + 1u)) >> 16u) : 0u;
                if (bank_scroll_col > max_pan) bank_scroll_col = max_pan;
                break;
            }
            case POT_BANK_SCROLL: {
                const unsigned max_row = PVS_PHRASE_KEYS - OLED_BANK_VISIBLE_ROWS;
                bank_scroll_row = (unsigned)(((uint32_t)raw[i] * (max_row + 1u)) >> 16u);
                if (bank_scroll_row > max_row) bank_scroll_row = max_row;
                break;
            }
            default: break;
        }
    }
    effective_voice();
    if (old_delay_ms != delay_ms || old_delay_fb != delay_feedback ||
        old_delay_mix != delay_mix || old_delay_bits != delay_bits)
        effective_delay();
    if (announce && (old.speed != voice.speed || old.pitch != voice.pitch || old.mouth != voice.mouth ||
        old.throat != voice.throat || old.sample_rate != voice.sample_rate || old.bit_depth != voice.bit_depth))
        print_voice();
    if (announce && (old_delay_ms != delay_ms || old_delay_fb != delay_feedback ||
        old_delay_mix != delay_mix || old_delay_bits != delay_bits))
        printf("Delay:%ums Fdbk:%u%% Mix:%u%% Bits:%u LPF\n",
               (unsigned)delay_ms, (unsigned)delay_feedback,
               (unsigned)delay_mix, (unsigned)delay_bits);
}

static void before_word(void *unused) {
    (void)unused;
    update_pots(true);
}

static uint8_t control_bit(pot_context_t context) {
    if (context == POT_CHROMATIC) context = POT_PITCH;
    return context <= POT_BITS ? (uint8_t)(1u << context) : 0;
}

void pvs_controls_read(pvs_controls_t *state) {
    *state = (pvs_controls_t){.voice = voice,
        .busy = sam_pvs_is_busy(),
        .editable = initialized && !storage_edit_active() && !boot_request && !button_edit,
        .mode = storage_edit_active() ? 5 : boot_request ? 6 : (uint8_t)current_mode};
    uint16_t raw[2];
    pots_read(&raw[0], &raw[1]);
    for (unsigned i = 0; i < 2; ++i)
        if (pickup[i].active || abs((int)raw[i] - (int)pickup[i].reference) >= PVS_PICKUP_THRESHOLD)
            state->hardware_mask |= control_bit(pickup[i].context);
    if (phrase_active) {
        if (active_lock.flags & LOCK_PITCH) state->lock_mask |= 3;
        if (active_lock.flags & LOCK_VOICE) state->lock_mask |= 12;
        if (active_lock.flags & LOCK_SAMPLE) state->lock_mask |= 48;
    }
}

void pvs_pots_read(pvs_pots_t *state) {
    uint16_t raw[2];
    pots_read(&raw[0], &raw[1]);
    uint8_t active = 0;
    for (unsigned i = 0; i < 2; ++i)
        if (pickup[i].active || abs((int)raw[i] - (int)pickup[i].reference) >= PVS_PICKUP_THRESHOLD)
            active |= (uint8_t)(1u << i);
    *state = (pvs_pots_t){
        .raw = {raw[0], raw[1]},
        .active_mask = active,
        .mode = storage_edit_active() ? 5 : boot_request ? 6 : (uint8_t)current_mode
    };
}

static const char *controls_set(const char *parameter, uint32_t value, bool midi) {
    static const char *const names[] = {"speed", "pitch", "mouth", "throat", "rate", "bits"};
    unsigned index;
    for (index = 0; index < 6; ++index) if (!strcmp(parameter, names[index])) break;
    if (index == 6) return "parameter";
    uint32_t minimum = index == 4 ? PVS_MIN_RATE : index == 0 || index == 5 ? 1u : 0u;
    uint32_t maximum = index == 4 ? PVS_MAX_RATE : index == 5 ? 8u : 255u;
    if (value < minimum || value > maximum) return "range";
    pvs_controls_t state;
    pvs_controls_read(&state);
    if (!state.editable) return "unavailable";
    if (!midi && (state.lock_mask & (1u << index))) return "locked";
    if (!midi && (state.hardware_mask & (1u << index))) return "hardware";
    switch (index) {
        case 0: voice.speed = (uint8_t)value; break;
        case 1: voice.pitch = (uint8_t)value; break;
        case 2: voice.mouth = (uint8_t)value; break;
        case 3: voice.throat = (uint8_t)value; break;
        case 4: voice.sample_rate = value; break;
        case 5: voice.bit_depth = (uint8_t)value; break;
    }
    /* A waiting assigned knob stays at its current position until moved. */
    uint16_t raw[2];
    pots_read(&raw[0], &raw[1]);
    for (unsigned i = 0; i < 2; ++i)
        if (control_bit(pickup[i].context) == (1u << index))
            pickup[i] = (pickup_t){pickup[i].context, raw[i], false};
    /* Rate can change during a word; SAM timbre/depth take effect at the
     * next existing word boundary. Avoid altering an in-flight render. */
    if (!sam_pvs_is_busy()) effective_voice();
    return "ok";
}

const char *pvs_controls_set(const char *parameter, uint32_t value) {
    return controls_set(parameter, value, false);
}

void pvs_midi_cc(uint8_t controller, uint8_t value) {
    if (value > 127) return;
    if (controller >= 26 && controller <= 29) {
        if (!initialized || storage_edit_active() || boot_request || button_edit) return;
        uint16_t raw[2];
        pots_read(&raw[0], &raw[1]);
        if (controller == 26) {
            delay_ms = (uint16_t)(((uint32_t)value * AUDIO_DELAY_MAX_MS + 63u) / 127u);
            if (pickup[0].context == POT_DELAY_TIME) pickup[0] = (pickup_t){POT_DELAY_TIME, raw[0], false};
        } else if (controller == 27) {
            delay_feedback = (uint8_t)(((uint32_t)value * AUDIO_DELAY_MAX_FEEDBACK + 63u) / 127u);
            if (pickup[1].context == POT_DELAY_FEEDBACK) pickup[1] = (pickup_t){POT_DELAY_FEEDBACK, raw[1], false};
        } else if (controller == 28) {
            delay_mix = (uint8_t)(((uint32_t)value * 100u + 63u) / 127u);
            if (pickup[0].context == POT_DELAY_MIX) pickup[0] = (pickup_t){POT_DELAY_MIX, raw[0], false};
        } else {
            delay_bits = (uint8_t)(1u + ((uint32_t)value * 7u + 63u) / 127u);
            if (pickup[1].context == POT_DELAY_BITS) pickup[1] = (pickup_t){POT_DELAY_BITS, raw[1], false};
        }
        effective_delay();
        return;
    }
    if (controller < 20 || controller > 25) return;
    static const char *const names[] = {"speed", "pitch", "mouth", "throat", "rate", "bits"};
    unsigned index = controller - 20;
    uint32_t minimum = index == 4 ? PVS_MIN_RATE : index == 0 || index == 5 ? 1u : 0u;
    uint32_t maximum = index == 4 ? PVS_MAX_RATE : index == 5 ? 8u : 255u;
    uint32_t mapped = minimum + ((uint32_t)value * (maximum - minimum) + 63u) / 127u;
    (void)controls_set(names[index], mapped, true);
}

void pvs_midi_note(uint8_t note, uint8_t velocity) {
    if (!velocity || velocity > 127 || note < 36 || note >= 36 + PVS_PHRASE_KEYS) return;
    (void)pvs_trigger_key(note - 36);
}

const char *pvs_trigger_key(unsigned button) {
    if (!initialized || boot_request || button_edit || storage_edit_active()) return "unavailable";
    if (button >= PVS_PHRASE_KEYS || button >= phrases.count) return "range";
    if (sam_pvs_is_busy() && playing_button >= 0) {
        requested_button = (int)button;
        requested_midi = true;
    } else midi_button = (int)button;
    if (sam_pvs_is_busy()) sam_pvs_stop();
    return "ok";
}

void pvs_bank_read(pvs_bank_state_t *state) {
    *state = (pvs_bank_state_t){phrase_revision, bank, phrase_active ? last_button : -1};
}

bool pvs_phrase_chunk(unsigned key, unsigned chunk, pvs_phrase_chunk_t *out) {
    if (key >= PVS_PHRASE_KEYS || chunk >= 8) return false;
    *out = (pvs_phrase_chunk_t){.revision = phrase_revision, .bank = (uint8_t)bank, .kind = 'E'};
    if (key >= phrases.count) return chunk == 0;
    const phrase_t *phrase = &phrases.item[key];
    while (out->length < sizeof phrase->text && phrase->text[out->length]) ++out->length;
    if (out->length == sizeof phrase->text) return false;
    unsigned offset = chunk * sizeof out->text;
    out->kind = phrase->kind == PHRASE_PHONETIC ? 'P' : 'S';
    out->locks = locks[key].flags;
    if (offset >= out->length && chunk) return true;
    unsigned count = out->length - offset;
    if (count > sizeof out->text) count = sizeof out->text;
    out->count = (uint8_t)count;
    memcpy(out->text, phrase->text + offset, count);
    return true;
}

static void toggle_mode(ui_mode_t target, const char *name) {
    bool enable = (current_mode != target);
    if (enable) {
        previous_mode = current_mode;
        current_mode = target;
    } else {
        ui_mode_t back = previous_mode;
        previous_mode = MODE_VOICE_SP;
        current_mode = back;
    }
    if (current_mode == MODE_BANK) {
        bank_scroll_row = 0;
        bank_scroll_col = 0;
        notice_active = false;
    }
    printf("%s MODE %s\n", name, enable ? "ON" : "OFF");
}

static void apply_mode_key(unsigned key) {
    if (key == 12u) {
        if (current_mode == MODE_VOICE_SP) {
            previous_mode = MODE_VOICE_SP;
            current_mode = MODE_VOICE_MT;
            printf("VOICE MODE ON\n");
        } else {
            previous_mode = current_mode;
            current_mode = MODE_VOICE_SP;
            printf("VOICE MODE OFF\n");
        }
        return;
    }
    if (key == 13u) { toggle_mode(MODE_SAMPLE, "SAMPLE"); return; }
    if (key == 14u) { toggle_mode(MODE_PITCH, "PITCH"); return; }
    if (key == 15u) { toggle_mode(MODE_BANK, "BANK"); return; }
    if (key == KEY_DELAY) { toggle_mode(MODE_DELAY, "DELAY"); return; }
    if (key == KEY_DELAY_FX) { toggle_mode(MODE_DELAY_FX, "DELAY FX"); return; }
}

static void speech_service(void *unused) {
    (void)unused;
    /* Phrase-key and edit requests interrupt playback. Bare mode releases
     * (*, #, A, B, C, D) switch immediately in RAM so mode changes stay
     * responsive during delay tails. Chords requiring flash I/O are deferred
     * until audio stops. */
    bool changed_mode = false;
    matrix_task();
    if (deferred_count < DEFERRED_EVENTS) {
        matrix_state_t event = matrix_scan();
        if (!edit_chord(event)) {
            bool clear_locks_chord = modifier_down[MOD_BANK] && (event.pressed & (1u << 13));
            for (unsigned i = 0; i < MODE_KEY_COUNT; ++i) {
                uint16_t bit = (uint16_t)(1u << (MODE_KEY_FIRST + i));
                if (!(event.pressed & bit)) continue;
                if (clear_locks_chord && i == MOD_SAMPLE) {
                    modifier_used[MOD_SAMPLE] = modifier_used[MOD_BANK] = true;
                    sam_pvs_stop();
                    continue;
                }
                modifier_down[i] = true;
                modifier_used[i] = false;
                event.pressed &= (uint16_t)~bit;
            }
            bool any_mod_down = false;
            for (unsigned i = 0; i < MODE_KEY_COUNT; ++i) any_mod_down |= modifier_down[i];
            if (event.pressed & PHRASE_KEY_MASK) {
                if (any_mod_down || (event.down & MODE_KEY_MASK)) {
                    if (modifier_down[MOD_BANK]) modifier_used[MOD_BANK] = true;
                    else if (modifier_down[MOD_SAMPLE]) modifier_used[MOD_SAMPLE] = true;
                    else if (modifier_down[MOD_PITCH]) modifier_used[MOD_PITCH] = true;
                    else if (modifier_down[MOD_VOICE]) modifier_used[MOD_VOICE] = true;
                    else if (modifier_down[MOD_DELAY]) modifier_used[MOD_DELAY] = true;
                    else if (modifier_down[MOD_DELAY_FX]) modifier_used[MOD_DELAY_FX] = true;
                    if (sam_pvs_in_tail()) sam_pvs_stop();
                } else if (current_mode == MODE_BANK) {
                    sam_pvs_stop();
                } else if (playing_button >= 0) {
                    for (unsigned button = 0; button < PVS_PHRASE_KEYS; ++button) {
                        if (!(event.pressed & (1u << button))) continue;
                        if (current_mode != MODE_PITCH && button >= phrases.count) continue;
                        requested_button = (int)button;
                        requested_midi = false;
                        event.pressed &= (uint16_t)~(1u << button);
                        sam_pvs_stop();
                        break;
                    }
                }
            }
            for (unsigned i = 0; i < MODE_KEY_COUNT; ++i) {
                uint16_t bit = (uint16_t)(1u << (MODE_KEY_FIRST + i));
                if (!(event.released & bit)) continue;
                if (!modifier_used[i]) {
                    apply_mode_key(MODE_KEY_FIRST + i);
                    changed_mode = true;
                    modifier_down[i] = false;
                    event.released &= (uint16_t)~bit;
                } else if (!deferred_count && !event.pressed && !(event.released & PHRASE_KEY_MASK)) {
                    modifier_down[i] = false;
                    event.released &= (uint16_t)~bit;
                }
            }
            if (event.pressed || event.released) {
                deferred[(deferred_read + deferred_count) % DEFERRED_EVENTS] = event;
                ++deferred_count;
            }
        }
    }
    if (changed_mode) {
        update_contexts(true);
        update_leds();
    }
    ws2812_task();
    storage_console_service();
    uint32_t target = voice.sample_rate;
    if (phrase_active && (active_lock.flags & LOCK_SAMPLE)) {
        target = active_lock.voice.sample_rate;
    } else if (current_mode == MODE_SAMPLE) {
        uint16_t raw1, raw2;
        pots_read(&raw1, &raw2);
        if (pot_moved(0, raw1)) {
            voice.sample_rate = rate_from_raw(raw1);
            target = voice.sample_rate;
        }
    }
    sam_pvs_set_live_rate(target);
    if (current_mode == MODE_DELAY && !(phrase_active && (active_lock.flags & LOCK_DELAY))) {
        uint16_t raw1, raw2;
        pots_read(&raw1, &raw2);
        bool changed = false;
        if (pot_moved(0, raw1)) {
            uint16_t next_ms = delay_ms_from_raw(raw1);
            if (next_ms != delay_ms) { delay_ms = next_ms; changed = true; }
        }
        if (pot_moved(1, raw2)) {
            uint8_t next_fb = delay_fb_from_raw(raw2);
            if (next_fb != delay_feedback) { delay_feedback = next_fb; changed = true; }
        }
        if (changed) sam_pvs_set_delay(delay_ms, delay_feedback);
    } else if (current_mode == MODE_DELAY_FX && !(phrase_active && (active_lock.flags & LOCK_DELAY_FX))) {
        uint16_t raw1, raw2;
        pots_read(&raw1, &raw2);
        bool changed = false;
        if (pot_moved(0, raw1)) {
            uint8_t next_mix = delay_mix_from_raw(raw1);
            if (next_mix != delay_mix) { delay_mix = next_mix; changed = true; }
        }
        if (pot_moved(1, raw2)) {
            uint8_t next_bits = delay_bits_from_raw(raw2);
            if (next_bits != delay_bits) { delay_bits = next_bits; changed = true; }
        }
        if (changed) sam_pvs_set_delay_fx(delay_mix, delay_bits);
    }
    display_task_run(changed_mode);
}

static void reset_lock_combo(void) {
    lock_button = -1;
    lock_group = 0;
    lock_cleared = false;
}

static void save_startup(void) {
    if (!storage_save_startup(bank, last_preset)) printf("Unable to save startup state\n");
}

static bool load_bank(unsigned selected, bool save) {
    if (!storage_load_bank(selected, &phrases)) {
        printf("Phrase bank %u load failed\n", selected);
        return false;
    }
    bank = selected;
    bank_scroll_row = 0;
    bank_scroll_col = 0;
    memset(locks, 0, sizeof locks);
    if (!storage_load_locks(bank, locks)) printf("Bank %u lock file unavailable\n", bank);
    ++phrase_revision;
    if (save) save_startup();
    printf("Phrase bank %u loaded (%u phrases)\n", bank, phrases.count);
    if (current_mode == MODE_BANK) {
        notice_active = false;
        update_contexts(true);
    } else {
        char title[24];
        snprintf(title,sizeof title,"BANK %u",bank);
        display_notice(title,"LOADED");
    }
    return true;
}

static bool recall_preset(unsigned slot, bool announce, bool save) {
    if (slot < 1 || slot > PVS_PHRASE_KEYS || !(preset_valid & (1u << (slot - 1u)))) {
        if (announce) printf("PRESET %c IS EMPTY\n", keypad_label(slot - 1));
        return false;
    }
    const pvs_preset_t *p = &presets[slot - 1u];
    voice = p->voice;
    delay_ms = p->delay_ms;
    delay_feedback = p->delay_feedback;
    delay_mix = p->delay_mix;
    delay_bits = p->delay_bits;
    sam_pvs_set_voice(&voice);
    sam_pvs_set_delay(delay_ms, delay_feedback);
    sam_pvs_set_delay_fx(delay_mix, delay_bits);
    last_preset = slot;
    if (save) save_startup();
    if (announce) {
        update_contexts(true);
        printf("PRESET %c LOADED\n", keypad_label(slot - 1));
        display_notice("PRESET","LOADED");
        print_voice();
        printf("Delay:%ums Fdbk:%u%% Mix:%u%% Bits:%u LPF\n",
               (unsigned)delay_ms, (unsigned)delay_feedback,
               (unsigned)delay_mix, (unsigned)delay_bits);
        sam_pvs_say("Preset loaded");
    }
    return true;
}

static void store_preset(unsigned slot) {
    presets[slot - 1u] = (pvs_preset_t){
        .voice = voice,
        .delay_ms = delay_ms,
        .delay_feedback = delay_feedback,
        .delay_mix = delay_mix,
        .delay_bits = delay_bits
    };
    preset_valid |= (uint16_t)(1u << (slot - 1u));
    if (!storage_save_presets(presets, preset_valid)) {
        printf("Unable to save preset %c\n", keypad_label(slot - 1));
        return;
    }
    printf("PRESET %c STORED\n", keypad_label(slot - 1));
    display_notice("PRESET","STORED");
    print_voice();
    printf("Delay:%ums Fdbk:%u%% Mix:%u%% Bits:%u LPF\n",
           (unsigned)delay_ms, (unsigned)delay_feedback,
           (unsigned)delay_mix, (unsigned)delay_bits);
    sam_pvs_say("Preset stored");
}

static const char *group_name(uint8_t group) {
    return group == LOCK_PITCH ? "PITCH" :
           group == (LOCK_VOICE | LOCK_PITCH) || group == LOCK_VOICE ? "VOICE" :
           group == LOCK_SAMPLE ? "SAMPLE" :
           group == LOCK_DELAY ? "DELAY" : "DELAY FX";
}

static void store_lock(void) {
    before_word(NULL);
    phrase_lock_t *lock = &locks[lock_button];
    if (!lock->flags) {
        lock->voice = voice;
        lock->delay_ms = delay_ms;
        lock->delay_feedback = delay_feedback;
        lock->delay_mix = delay_mix;
        lock->delay_bits = delay_bits;
    }
    if (lock_group & LOCK_PITCH) {
        lock->voice.speed = voice.speed;
        lock->voice.pitch = voice.pitch;
    }
    if (lock_group & LOCK_VOICE) {
        lock->voice.mouth = voice.mouth;
        lock->voice.throat = voice.throat;
    }
    if (lock_group & LOCK_SAMPLE) {
        lock->voice.sample_rate = voice.sample_rate;
        lock->voice.bit_depth = voice.bit_depth;
    }
    if (lock_group & LOCK_DELAY) {
        lock->delay_ms = delay_ms;
        lock->delay_feedback = delay_feedback;
    }
    if (lock_group & LOCK_DELAY_FX) {
        lock->delay_mix = delay_mix;
        lock->delay_bits = delay_bits;
    }
    lock->flags |= lock_group;
    ++phrase_revision;
    if (!storage_save_locks(bank, locks)) printf("Unable to save phrase locks\n");
    else display_notice("PARAMETER","LOCKED");
    printf("%s LOCK STORED: bank%u key %c flags%u\n", group_name(lock_group), bank, keypad_label((unsigned)lock_button), lock->flags);
}

static void clear_lock(void) {
    locks[lock_button].flags &= (uint8_t)~lock_group;
    ++phrase_revision;
    if (!storage_save_locks(bank, locks)) printf("Unable to save phrase locks\n");
    printf("%s LOCK CLEARED: bank%u key %c\n", group_name(lock_group), bank, keypad_label((unsigned)lock_button));
    lock_cleared = true;
}

static void speak_phrase(unsigned button, bool from_midi) {
    /* Restart only after the renderer unwinds; never recurse into SAM. */
    for (;;) {
        requested_button = -1;
        if (current_mode == MODE_PITCH && !from_midi) {
            if (!have_last_phrase) {
                printf("No previous phrase\n");
                return;
            }
            active_ratio_q20 = pitch_ratios_q20[button];
            printf("Pitch mode %s: previous phrase %c\n", pitch_names[button], keypad_label((unsigned)last_button));
        } else {
            before_word(NULL);
            if (button >= phrases.count) {
                printf("No phrase assigned to key %c\n", keypad_label(button));
                return;
            }
            last_phrase = phrases.item[button];
            last_lock = locks[button];
            last_button = (int)button;
            have_last_phrase = true;
            active_ratio_q20 = PITCH_RATIO_ONE;
        }
        active_lock = last_lock;
        phrase_active = true;
        effective_delay();
        display_task_run(true);
        printf("%c: %s (locks:%u)\n", keypad_label((unsigned)last_button), last_phrase.text, active_lock.flags);
        bool ok;
        playing_button = (int)button;
        ok = last_phrase.kind == PHRASE_PHONETIC ? sam_pvs_say_phonetic(last_phrase.text) : sam_pvs_say(last_phrase.text);
        playing_button = -1;
        phrase_active = false;
        active_ratio_q20 = PITCH_RATIO_ONE;
        sam_pvs_set_voice(&voice);
        effective_delay();
        display_task_run(true);
        if (requested_button >= 0 && !button_edit && !boot_request) {
            button = (unsigned)requested_button;
            from_midi = requested_midi;
            continue;
        }
        if (!ok) printf("Speech rejected or interrupted\n");
        break;
    }
}

void pvs_reload_storage(void) {
    if (sam_pvs_is_busy() || storage_edit_active()) return;
    preset_valid = 0;
    memset(presets, 0, sizeof presets);
    storage_load_presets(presets, &preset_valid);
    unsigned selected = 1, preset = 0;
    storage_load_startup(&selected, &preset);
    if (!load_bank(selected, false) && !load_bank(1, false)) {
        memset(&phrases, 0, sizeof phrases);
        memset(locks, 0, sizeof locks);
        bank = 1;
        ++phrase_revision;
        printf("No readable phrase bank\n");
    }
    last_preset = 0;
    if (preset) recall_preset(preset, false, false);
    update_contexts(true);
    sam_pvs_set_voice(&voice);
}

void pvs_print_status(void) {
    if (!initialized) return;
    pvs_build_print_status();
    oled_print_status();
    printf("PVS native SAM: bank%u startup preset%c phrases%u storage:%s\n",
           bank, last_preset ? keypad_label(last_preset - 1) : '-', phrases.count,
           storage_edit_active() ? "USB EDIT" : storage_is_ready() ? "mounted" : "factory fallback");
    printf("Keypad: A=Voice(Speed/Pitch<->Mouth/Throat) B=Sample C=Chromatic D=Bank/preset *=Delay #=DelayFX; A+D=USB edit; B+C=BOOTSEL\n");
    print_voice();
    printf("Delay:%ums Fdbk:%u%% Mix:%u%% Bits:%u LPF\n",
           (unsigned)delay_ms, (unsigned)delay_feedback,
           (unsigned)delay_mix, (unsigned)delay_bits);
    printf("Modes sample:%u delay:%u delayfx:%u bank:%u pitch:%u voice:%u; word modulation ON\n",
           current_mode == MODE_SAMPLE, current_mode == MODE_DELAY, current_mode == MODE_DELAY_FX,
           current_mode == MODE_BANK, current_mode == MODE_PITCH, current_mode == MODE_VOICE_MT);
    printf("Pot1:%s %s Pot2:%s %s\n", context_names[pickup[0].context], pickup[0].active ? "active" : "waiting",
           context_names[pickup[1].context], pickup[1].active ? "active" : "waiting");
    matrix_print_status();
    pots_print_status();
    sam_pvs_print_status();
    pvs_memory_print_status();
    printf("USB MIDI: channel 1; CC20-25 speed/pitch/mouth/throat/rate/bits; CC26-29 delay time/fb/mix/bits; notes36-45 phrase keys\n");
    printf("WS2812 GP22: PIO1 SM1, eight LEDs; USB serial: ? for commands\n");
}

void pvs_init(void) {
    sam_pvs_init();
    matrix_init();
    pots_init();
    ws2812_init();
    oled_init();
    storage_init();
    storage_set_status_callback(pvs_print_status);
    sam_pvs_set_service_callback(speech_service, NULL);
    sam_pvs_set_word_callback(before_word, NULL);
    pvs_memory_init();
    display_cache.valid = false;
    sam_pvs_set_delay(delay_ms, delay_feedback);
    sam_pvs_set_delay_fx(delay_mix, delay_bits);
    initialized = true;
    pvs_reload_storage();
    update_leds();
    pvs_print_status();
    printf("A voice (speed/pitch <-> mouth/throat); B sample; * delay; # delay fx; C chromatic; D bank browser / hold+phrase key presets\n"
           "Hold A/B/C/*/# + phrase: release stores voice/sample/pitch/delay/delayfx lock; hold2s clears\n"
           "Hold D + phrase: release loads preset; hold2s stores. Hold D + B clears bank locks.\n"
           "A+D: USB edit; B+C or serial bootsel: firmware update. Repress playing phrase to restart.\n");
}

void pvs_task(void) {
    if (boot_prepared) oled_task();
    else display_task();
    storage_console_service();
    ws2812_task();
    if (boot_request) {
        if (!sam_pvs_is_busy() && !storage_edit_active() && !boot_ready) {
            if (!boot_prepared && storage_prepare_bootsel()) {
                boot_prepared = true;
                boot_screen_started = time_us_32();
                oled_flash_screen(pvs_build_number());
            } else if (!boot_prepared) {
                boot_request = false;
                printf("BOOTSEL cancelled: storage could not be synchronized.\n");
            }
            if (boot_prepared && (uint32_t)(time_us_32()-boot_screen_started) >= 1500000u)
                boot_ready = true;
        }
        return;
    }
    if (!sam_pvs_is_busy() && storage_format_requested()) {
        if (!storage_format_factory()) printf("Storage factory format failed or refused\n");
    }
    bool serial_edit = !sam_pvs_is_busy() && storage_edit_requested();
    if (!sam_pvs_is_busy() && (button_edit || serial_edit)) {
        button_edit = false;
        if (storage_begin_edit()) {
            deferred_count = deferred_read = 0;
            reset_lock_combo();
            preset_button = -1;
            preset_stored = false;
            if (current_mode == MODE_BANK || current_mode == MODE_DELAY || current_mode == MODE_DELAY_FX)
                current_mode = MODE_VOICE_SP;
            previous_mode = MODE_VOICE_SP;
            sam_pvs_clear_delay();
            memset(modifier_down, 0, sizeof modifier_down);
            memset(modifier_used, 0, sizeof modifier_used);
            modifier_used[MOD_VOICE] = modifier_used[MOD_BANK] = true;
            update_leds();
        }
    }
    if (storage_edit_active()) {
        midi_button = -1;
        /* Drain events during editing so edits cannot enqueue speech. */
        (void)edit_chord(matrix_scan());
        return;
    }
    if (storage_reload_pending()) pvs_reload_storage();
    if (midi_button >= 0) {
        unsigned button = (unsigned)midi_button;
        midi_button = -1;
        speak_phrase(button, true);
    }
    matrix_state_t state;
    if (deferred_count) {
        state = deferred[deferred_read];
        deferred_read = (deferred_read + 1) % DEFERRED_EVENTS;
        --deferred_count;
    } else state = matrix_scan();
    if (edit_chord(state)) return;
    uint32_t now = state.time_ms;
    for (unsigned i = 0; i < MODE_KEY_COUNT; ++i) {
        if (state.pressed & (1u << (MODE_KEY_FIRST + i))) {
            modifier_down[i] = true;
            modifier_used[i] = false;
        }
    }
    if (modifier_down[MOD_BANK] && (state.pressed & (1u << 13))) {
        modifier_used[MOD_SAMPLE] = modifier_used[MOD_BANK] = true;
        reset_lock_combo();
        preset_button = -1;
        preset_stored = false;
        memset(locks, 0, sizeof locks);
        ++phrase_revision;
        if (!storage_save_locks(bank, locks)) printf("Unable to save cleared locks\n");
        printf("ALL PARAMETER LOCKS CLEARED: bank%u\n", bank);
    }
    if (modifier_down[MOD_BANK] && preset_button < 0) {
        for (unsigned button = 0; button < PVS_PHRASE_KEYS; ++button) {
            if (state.pressed & (1u << button)) {
                modifier_used[MOD_BANK] = true;
                preset_button = (int)button;
                preset_started = now;
                preset_stored = false;
                printf("PRESET key %c: release loads; hold2s stores\n", keypad_label(button));
                break;
            }
        }
    }
    if (preset_button >= 0) {
        uint16_t bit = (uint16_t)(1u << preset_button);
        uint32_t elapsed = now - preset_started;
        /* Release duration also handles a hold fully captured during speech. */
        if (!preset_stored && elapsed >= PVS_PRESET_HOLD_MS && ((state.down | state.released) & bit)) {
            store_preset((unsigned)preset_button + 1u);
            preset_stored = true;
        }
        if (state.released & bit) {
            if (!preset_stored) recall_preset((unsigned)preset_button + 1u, true, true);
            preset_button = -1;
            preset_stored = false;
        }
    }
    if (!modifier_down[MOD_BANK] && lock_button < 0 && preset_button < 0) {
        for (unsigned button = 0; button < PVS_PHRASE_KEYS; ++button) {
            if (!(state.pressed & (1u << button))) continue;
            int modifier = modifier_down[MOD_SAMPLE] ? MOD_SAMPLE :
                           modifier_down[MOD_PITCH] ? MOD_PITCH :
                           modifier_down[MOD_VOICE] ? MOD_VOICE :
                           modifier_down[MOD_DELAY] ? MOD_DELAY :
                           modifier_down[MOD_DELAY_FX] ? MOD_DELAY_FX : -1;
            if (modifier < 0) break;
            modifier_used[modifier] = true;
            lock_group = modifier == MOD_SAMPLE ? LOCK_SAMPLE :
                         modifier == MOD_PITCH ? LOCK_PITCH :
                         modifier == MOD_VOICE ? (uint8_t)(LOCK_VOICE | LOCK_PITCH) :
                         modifier == MOD_DELAY ? LOCK_DELAY : LOCK_DELAY_FX;
            lock_button = (int)button;
            lock_started = now;
            lock_cleared = false;
            printf("%s LOCK key %c: release stores; hold2s clears\n", group_name(lock_group), keypad_label(button));
            break;
        }
    }
    if (lock_button >= 0) {
        uint16_t bit = (uint16_t)(1u << lock_button);
        uint32_t elapsed = now - lock_started;
        /* Release duration also handles a hold fully captured during speech. */
        if (!lock_cleared && elapsed >= PVS_LOCK_HOLD_MS && ((state.down | state.released) & bit)) clear_lock();
        if (state.released & bit) {
            if (!lock_cleared) store_lock();
            reset_lock_combo();
        }
    }
    /* A bare mode-button release selects one mode: A cycles Voice
     * (Speed/Pitch <-> Mouth/Throat), while B (Sample), C (Chromatic), D (Bank),
     * * (Delay), and # (Delay FX) toggle their mode and return to the last mode
     * selected when tapped again. Used preset/lock/edit chords never select a mode. */
    bool changed_mode = false;
    for (unsigned i = 0; i < MODE_KEY_COUNT; ++i) {
        if (!(state.released & (1u << (MODE_KEY_FIRST + i))) || modifier_used[i]) continue;
        apply_mode_key(MODE_KEY_FIRST + i);
        changed_mode = true;
    }
    if (changed_mode) {
        update_contexts(true);
        update_leds();
    }
    /* Clear released modifier latches even in bank mode so a modifier cannot stick. */
    for (unsigned i = 0; i < MODE_KEY_COUNT; ++i)
        if (state.released & (1u << (MODE_KEY_FIRST + i))) modifier_down[i] = false;
    bool modifier = lock_button >= 0 || preset_button >= 0;
    for (unsigned i = 0; i < MODE_KEY_COUNT; ++i) modifier |= modifier_down[i];
    if (current_mode == MODE_BANK) {
        if (!modifier) {
            for (unsigned button = 0; button < PVS_PHRASE_KEYS; ++button) {
                if (state.pressed & (1u << button)) {
                    load_bank(button + 1u, true);
                    break;
                }
            }
        }
        return;
    }
    if (!modifier) {
        for (unsigned button = 0; button < PVS_PHRASE_KEYS; ++button)
            if (state.pressed & (1u << button)) speak_phrase(button, false);
    }
}
