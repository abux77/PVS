/* Bounded C port of reference_python/sam/reciter.py, including PVS exceptions. */
#include "sam_engine.h"
#include <string.h>
#include "sam_rules.h"
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

enum {
    CF_ALPHA      = 1u << 0,
    CF_VOWEL      = 1u << 1,
    CF_CONS       = 1u << 2,
    CF_ALPHABETIC = 1u << 3,
    CF_DOT        = 1u << 4,
    CF_AMP        = 1u << 5,
    CF_AT         = 1u << 6,
    CF_PLUS       = 1u << 7,
};

static const uint8_t CHAR_FLAGS[128] = {
    ['\''] = CF_ALPHABETIC,
    ['A']  = CF_ALPHA | CF_ALPHABETIC | CF_VOWEL,
    ['B']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT,
    ['C']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_AMP,
    ['D']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT | CF_AT,
    ['E']  = CF_ALPHA | CF_ALPHABETIC | CF_VOWEL | CF_PLUS,
    ['F']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS,
    ['G']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT | CF_AMP,
    ['H']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS,
    ['I']  = CF_ALPHA | CF_ALPHABETIC | CF_VOWEL | CF_PLUS,
    ['J']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT | CF_AMP | CF_AT,
    ['K']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS,
    ['L']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT | CF_AT,
    ['M']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT,
    ['N']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT | CF_AT,
    ['O']  = CF_ALPHA | CF_ALPHABETIC | CF_VOWEL,
    ['P']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS,
    ['Q']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS,
    ['R']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT | CF_AT,
    ['S']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_AMP | CF_AT,
    ['T']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_AT,
    ['U']  = CF_ALPHA | CF_ALPHABETIC | CF_VOWEL,
    ['V']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT,
    ['W']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT,
    ['X']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_AMP,
    ['Y']  = CF_ALPHA | CF_ALPHABETIC | CF_VOWEL | CF_PLUS,
    ['Z']  = CF_ALPHA | CF_ALPHABETIC | CF_CONS | CF_DOT | CF_AMP | CF_AT,
};

static inline uint8_t cflags(char c) {
    unsigned char u = (unsigned char)c;
    return u < 128u ? CHAR_FLAGS[u] : 0u;
}
static inline bool alpha(char c) { return (cflags(c) & CF_ALPHA) != 0; }
static inline bool consonant(char c) { return (cflags(c) & CF_CONS) != 0; }
static inline bool alphabetic(char c) { return (cflags(c) & CF_ALPHABETIC) != 0; }
static inline char upper(char c) { return c >= 'a' && c <= 'z' ? c - ('a'-'A') : c; }

static bool pattern_char(char c, char pattern) {
    uint8_t f = cflags(c);
    switch (pattern) {
    case ' ': return !(f & CF_ALPHABETIC);
    case '#': return (f & CF_VOWEL) != 0;
    case '.': return (f & CF_DOT) != 0;
    case '&': return (f & CF_AMP) != 0;
    case '@': return (f & CF_AT) != 0;
    case '^': return (f & CF_CONS) != 0;
    case '+': return (f & CF_PLUS) != 0;
    default: return c == pattern;
    }
}

static bool prefix_matches(const char *text, size_t pos, const char *pattern) {
    if (!pattern[0]) return true;
    int t = (int)pos - 1;
    for (int i = (int)strlen(pattern) - 1; i >= 0; --i) {
        char p = pattern[i];
        if (p == ':') { while (t >= 0 && consonant(text[t])) --t; }
        else if (p == ' ' && t < 0) continue;
        else if (t < 0 || !pattern_char(text[t--], p)) return false;
    }
    return true;
}

static bool suffix_matches(const char *text, size_t text_len, size_t pos, const char *pattern) {
    if (!pattern[0]) return true;
    static const struct { const char *text; uint8_t length; } endings[] = {
        {"ING", 3}, {"ER", 2}, {"ES", 2}, {"ED", 2}, {"ELY", 3}, {"EFUL", 4}, {"ENESS", 5}
    };
    for (size_t i = 0; pattern[i]; ++i) {
        char p = pattern[i];
        if (p == ':') { while (pos < text_len && consonant(text[pos])) ++pos; }
        else if (p == '%') {
            size_t j;
            for (j = 0; j < COUNT(endings); ++j) {
                size_t length = endings[j].length;
                if (length <= text_len - pos && !memcmp(text + pos, endings[j].text, length)) {
                    pos += length;
                    break;
                }
            }
            if (j == COUNT(endings)) return false;
        } else if (p == ' ' && pos >= text_len) continue;
        else if (pos >= text_len || !pattern_char(text[pos++], p)) return false;
    }
    return true;
}

static bool append(char *output, size_t capacity, size_t *used, const char *value) {
    size_t n = strlen(value);
    if (n >= capacity - *used) return false;
    memcpy(output + *used, value, n);
    *used += n;
    output[*used] = 0;
    return true;
}

static bool word_equals(const char *a, size_t length, const char *b) {
    for (size_t i = 0; i < length; ++i)
        if (b[i] != a[i]) return false;
    return b[length] == '\0';
}

bool sam_recite(const char *input, char *output, size_t capacity) {
    if (!input || !output || !capacity) return false;
    output[0] = 0;
    char text[SAM_TEXT_CAPACITY + 3];
    size_t n = 0;
    while (input[n] && n < SAM_TEXT_CAPACITY) ++n;
    if (input[n]) return false;
    text[0] = ' ';
    for (size_t i = 0; i < n; ++i) {
        if ((unsigned char)input[i] >= 128) return false;
        text[i + 1] = upper(input[i]);
    }
    text[n+1] = ' ';
    text[n+2] = 0;
    const size_t text_len = n + 2;
    size_t used = 0;
    for (size_t pos = 1; pos <= n;) {
        char c = text[pos];
        if (alpha(c)) {
            size_t end = pos;
            while (alphabetic(text[end])) ++end;
            size_t stripped = end;
            while (stripped > pos && text[stripped-1] == '\'') --stripped;
            bool found = false;
            for (unsigned pass = 0; pass < 2 && !found; ++pass) {
                size_t word_end = pass ? stripped : end;
                if (pass && end == stripped) break;
                size_t word_len = word_end - pos;
                for (size_t e = 0; e < COUNT(EXCEPTIONS); ++e) {
                    const char *word = EXCEPTIONS[e].word;
                    if (word[0] == c && word_equals(text + pos, word_len, word)) {
                        if (!append(output,capacity,&used,EXCEPTIONS[e].phonemes)) return false;
                        pos = word_end;
                        found = true;
                        break;
                    }
                }
            }
            if (found) continue;
        }
        if (c >= '0' && c <= '9') {
            if (!append(output,capacity,&used,RULES_NUM[c-'0'].replacement)) return false;
            ++pos;
            continue;
        }
        if (c == ' ') {
            if (!append(output,capacity,&used," ")) return false;
            ++pos;
            continue;
        }
        sam_rule_group_t group = alpha(c) ? RULE_GROUPS[c-'A'] :
            (sam_rule_group_t){RULES_PUNCT, COUNT(RULES_PUNCT)};
        bool found = false;
        for (size_t r = 0; r < group.count; ++r) {
            const sam_rule_t *rule = &group.rules[r];
            /* The Python '(' rule has an empty match; do not permit zero progress. */
            if (!rule->match[0] || rule->match[0] != c) continue;
            size_t m = strlen(rule->match);
            if (m > text_len - pos || (m > 1 && memcmp(text + pos + 1, rule->match + 1, m - 1))) continue;
            if (!prefix_matches(text,pos,rule->prefix) || !suffix_matches(text,text_len,pos+m,rule->suffix)) continue;
            if (!append(output,capacity,&used,rule->replacement)) return false;
            pos += m;
            found = true;
            break;
        }
        if (!found) ++pos;
    }
    return true;
}
