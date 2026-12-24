#include "storage.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) ++s;
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

bool storage_parse_phrase(char *line, phrase_t *out, bool *present) {
    if (!line || !out || !present) return false;
    *present = false;
    char *text = trim(line);
    if (!*text || *text == '#') return true;
    out->kind = PHRASE_SAY;
    if (text[1] == ':' && (toupper((unsigned char)*text) == 'P' ||
                           toupper((unsigned char)*text) == 'S')) {
        out->kind = toupper((unsigned char)*text) == 'P' ? PHRASE_PHONETIC : PHRASE_SAY;
        text = trim(text + 2);
    }
    size_t n = strlen(text);
    if (!n) return true;
    if (n >= sizeof(out->text)) return false;
    memcpy(out->text, text, n + 1);
    *present = true;
    return true;
}

static unsigned csv_numbers(char *line, long *values, unsigned capacity) {
    char *p = trim(line);
    if (!*p || *p == '#') return 0;
    unsigned count = 0;
    while (*p && count < capacity) {
        char *end;
        errno = 0;
        long value = strtol(p, &end, 10);
        if (p == end || errno == ERANGE) return 0;
        while (isspace((unsigned char)*end)) ++end;
        if (*end && *end != ',') return 0;
        values[count++] = value;
        if (!*end) return count;
        p = end + 1;
        if (!*p) return 0;
    }
    return 0; /* Extra columns cannot be silently accepted. */
}

static bool parse_voice(const long *v, long bits, sam_voice_t *out) {
    /* Edited files cannot wrap integer conversions or create zero-speed loops. */
    if (v[0] < 1 || v[0] > 255 || v[1] < 0 || v[1] > 255 ||
        v[2] < 0 || v[2] > 255 || v[3] < 0 || v[3] > 255 ||
        v[4] < PVS_MIN_RATE || v[4] > PVS_MAX_RATE) return false;
    out->speed = (uint8_t)v[0];
    out->pitch = (uint8_t)v[1];
    out->mouth = (uint8_t)v[2];
    out->throat = (uint8_t)v[3];
    out->sample_rate = (uint32_t)v[4];
    out->bit_depth = (uint8_t)(bits < 1 ? 1 : bits > 8 ? 8 : bits);
    return true;
}

/* Consume a printed phrase/preset key (1-9, 0) before the numeric CSV fields.
 * Legacy numeric 10 is accepted as an alias for 0; * and # are dedicated delay keys. */
static bool key_column(char *line, unsigned *slot, char **fields) {
    char *p = trim(line);
    char *comma = strchr(p, ',');
    if (!comma) return false;
    size_t n = (size_t)(comma - p);
    while (n && isspace((unsigned char)p[n - 1])) --n;
    if (n == 1) {
        if (*p >= '1' && *p <= '9') *slot = (unsigned)(*p - '1');
        else if (*p == '0') *slot = 9u;
        else return false;
    } else if (n == 2 && p[0] == '1' && p[1] == '0') {
        *slot = 9u;
    } else return false;
    *fields = comma + 1;
    return true;
}

bool storage_parse_preset(char *line, unsigned *slot, pvs_preset_t *out) {
    long v[10];
    char *fields;
    if (!line || !slot || !out || !key_column(line, slot, &fields)) return false;
    unsigned count = csv_numbers(fields, v, 10);
    if (count != 5 && count != 6 && count != 10) return false;
    if (!parse_voice(v, count >= 6 ? v[5] : 8, &out->voice)) return false;
    if (count == 10) {
        if (v[6] < 0 || v[6] > (long)AUDIO_DELAY_MAX_MS ||
            v[7] < 0 || v[7] > (long)AUDIO_DELAY_MAX_FEEDBACK ||
            v[8] < 0 || v[8] > 100) return false;
        out->delay_ms = (uint16_t)v[6];
        out->delay_feedback = (uint8_t)v[7];
        out->delay_mix = (uint8_t)v[8];
        out->delay_bits = (uint8_t)(v[9] < 1 ? 1 : v[9] > 8 ? 8 : v[9]);
    } else {
        out->delay_ms = 0u;
        out->delay_feedback = AUDIO_DELAY_DEFAULT_FEEDBACK;
        out->delay_mix = AUDIO_DELAY_DEFAULT_MIX;
        out->delay_bits = AUDIO_DELAY_DEFAULT_BITS;
    }
    return true;
}

bool storage_parse_lock(char *line, unsigned *slot, phrase_lock_t *out) {
    long v[11];
    char *fields;
    if (!line || !slot || !out || !key_column(line, slot, &fields)) return false;
    unsigned count = csv_numbers(fields, v, 11);
    if (count != 7 && count != 11) return false;
    unsigned allowed = count == 11 ? LOCK_ALL_MASK : (LOCK_PITCH | LOCK_VOICE | LOCK_SAMPLE);
    unsigned flags = (unsigned long)v[0] & allowed;
    if (!flags || !parse_voice(v + 1, v[6], &out->voice)) return false;
    if (count == 11) {
        if (v[7] < 0 || v[7] > (long)AUDIO_DELAY_MAX_MS ||
            v[8] < 0 || v[8] > (long)AUDIO_DELAY_MAX_FEEDBACK ||
            v[9] < 0 || v[9] > 100) return false;
        out->delay_ms = (uint16_t)v[7];
        out->delay_feedback = (uint8_t)v[8];
        out->delay_mix = (uint8_t)v[9];
        out->delay_bits = (uint8_t)(v[10] < 1 ? 1 : v[10] > 8 ? 8 : v[10]);
    } else {
        out->delay_ms = 0u;
        out->delay_feedback = AUDIO_DELAY_DEFAULT_FEEDBACK;
        out->delay_mix = AUDIO_DELAY_DEFAULT_MIX;
        out->delay_bits = AUDIO_DELAY_DEFAULT_BITS;
    }
    out->flags = (uint8_t)flags;
    return true;
}

bool storage_parse_startup(char *line, unsigned *bank, unsigned *preset) {
    long v[2];
    if (!line || !bank || !preset) return false;
    *bank = 1;
    *preset = 0;
    /* The Python reader consumes only the first two columns. */
    char *first_comma = strchr(line, ',');
    if (first_comma) {
        char *second_comma = strchr(first_comma + 1, ',');
        if (second_comma) *second_comma = '\0';
    }
    unsigned count = csv_numbers(line, v, 2);
    if (!count) return false;
    if (v[0] >= 1 && v[0] <= (long)PVS_PHRASE_KEYS) *bank = (unsigned)v[0];
    if (count >= 2 && v[1] >= 0 && v[1] <= (long)PVS_PHRASE_KEYS) *preset = (unsigned)v[1];
    return true;
}
