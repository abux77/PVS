# 0006. Firmware Flash/RAM/CPU Optimizations and Revision-Based OLED Sync

- **Status:** accepted
- **Date:** 2026-12-10
- **Commits:** `1bc9866`

## Context and Problem Statement

Before adding real-time DSP effects (such as a delay line requiring a substantial static RAM ring buffer), the firmware and its companion clients carried unnecessary Flash, RAM, CPU, and USB bandwidth overhead: `sscanf()` and float `printf` pulled ~25 KiB of libc code into Flash, a 6 KiB `bank_scratch` buffer and RAM-resident SAM tables consumed scarce RP2040 SRAM, OLED rendering rescanned idle screens, and `web/`/`pvstest` continuously re-polled unchanged OLED framebuffers.

## Decision Drivers

- Reclaim RP2040 SRAM and Flash headroom for upcoming audio DSP features (e.g., 44 KiB delay buffer) while keeping firmware safely clear of the reserved 1 MiB QSPI flash tail.
- Eliminate per-sample and idle-loop CPU waste on core 0 so real-time audio and keypad response stay crisp.
- Make `web/` and `pvstest` feel instant on slider/key edits while cutting redundant USB serial traffic.
- Preserve exact SAM audio output and pass all golden/ASan/UBSan host tests.

## Considered Options

- Targeted embedded C optimizations (Flash-resident tables, LUT/integer DSP math, dirty-tracked OLED with revision counter, bounded integer parser replacing `sscanf`) plus wakeable client polling
- Move heavy synthesis or UI work onto RP2040 Core 1
- Leave firmware unoptimized and restrict future features to Pico 2 (RP2350)

## Decision Outcome

Chosen option: **Targeted embedded C optimizations (Flash-resident tables, LUT/integer DSP math, dirty-tracked OLED with revision counter, bounded integer parser replacing `sscanf`) plus wakeable client polling**, because it frees substantial Flash and RAM on both RP2040 and RP2350 without introducing dual-core synchronization complexity.

Key optimizations implemented in `1bc9866`:
- **Firmware CPU & audio:** Dirty-flag skipping for idle OLED scans and `display_task()`; bitmask quantization + 256-byte LUT in PWM/PIO audio; eliminated per-sample `memmove` in `PVSOutputSamples()`; cached `SetMouthThroat()`; character-class bitmask and fast exception filtering in SAM reciter; Q20 fixed-point integer chromatic pitch ratios; 128-byte buffered FatFs text reads.
- **Firmware Flash & RAM:** Replaced `sscanf()` in USB console with bounded integer parsing (~25 KiB Flash saved); disabled unused float/exponential `printf` support (`PICO_PRINTF_SUPPORT_FLOAT=0`, `PICO_PRINTF_SUPPORT_EXPONENTIAL=0`); removed redundant 6 KiB `bank_scratch` buffer; moved read-only SAM tables into Flash (`const`).
- **Revision-based host sync:** Firmware emits an OLED display revision counter so `web/` and `pvstest` skip fetching unchanged 16-chunk OLED frames. Both clients gained wakeable poll loops, chained OLED chunk polling (`pvstest`), reused canvas/pixel buffers with nibble hex decoding, and a compact two-column web companion layout.

### Consequences

- Good, because ~25 KiB Flash and >6 KiB SRAM were reclaimed on RP2040, directly enabling the static delay buffer introduced in [ADR-0007](0007-self-oscillating-delay-dsp-and-mode-cycling.md).
- Good, because companion UI interactions feel immediate while USB serial traffic drops to near zero when the display is static.
- Good, because core 1 remains unused, avoiding cross-core locking around flash writes and audio state.
- Bad, because hand-rolled integer parsing and Q20 fixed-point math require slightly more care and dedicated unit tests than `sscanf`/floating-point math.

## Pros and Cons of the Options

### Single-core embedded optimizations + revision-based client sync

| Pros | Cons |
| --- | --- |
| Reclaims significant Flash and SRAM on both RP2040 and RP2350 | Slightly more specialized C code (LUTs, Q20 math, manual parsing) |
| Keeps single-core execution model simple and deterministic | Disabling float `printf` means future debug logs must format integers/fixed-point |
| Eliminates idle OLED I2C and USB serial polling overhead | — |

### Offload synthesis/UI to Core 1

| Pros | Cons |
| --- | --- |
| Additional CPU cycles available | Does not save Flash or SRAM (needed for delay buffer) |
| — | Complicates flash writes (which require pausing/locking out XIP on both cores) |

### Defer optimization / require Pico 2 (RP2350)

| Pros | Cons |
| --- | --- |
| Zero refactoring effort | Violates primary RP2040 target requirement in `AGENTS.md` |
| — | Leaves sluggish web/pvstest polling and wasted I2C/USB bandwidth |

## More Information

- [CMakeLists.txt](../../CMakeLists.txt)
- [src/audio_pwm.c](../../src/audio_pwm.c)
- [src/oled.c](../../src/oled.c)
- [src/storage_usb.c](../../src/storage_usb.c)
- [web/app.js](../../web/app.js)
- [pvstest/src/backend.cpp](../../pvstest/src/backend.cpp)
