#pragma once
#include <stdint.h>
/* Logical order: phrase/bank/preset keys 1-9,0 (0..9), delay keys *,# (10..11), mode keys A-D (12..15). */
static inline char keypad_label(unsigned index) {
    return index < 16 ? "1234567890*#ABCD"[index] : '?';
}
/* Convert the previous column-major physical button index to logical order. */
static inline unsigned keypad_logical_index(unsigned physical) {
    static const uint8_t mapping[16] = {0,3,6,10,1,4,7,9,2,5,8,11,12,13,14,15};
    return mapping[physical];
}
