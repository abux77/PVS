# AGENTS.md — PVS Portable Voice Synthesizer

## Project overview

PVS (Portable Voice Synthesizer) is a standalone Raspberry Pi Pico speech
synthesizer built in native Pico SDK C around SAM (Software Automatic Mouth),
targeting **RP2040 (Pico, 250 MHz)** and **RP2350 (Pico 2, 150 MHz)** from one
source tree.

- **Licensing:** Original Andrew Buckie code and documentation are MIT licensed
  (`LICENSE`). The logo and derivatives use CC BY-NC 4.0 (`assets/LOGO_LICENSE.md`).
  Third-party exclusions and notices live in `THIRD_PARTY_NOTICES.md`.
- **Source of truth:** Resolve behavior in this order:
  1. Explicit current user request
  2. Current validated C firmware, `README.md`, `STORAGE.md`, and `docs/adr/`
  3. Golden regression fixtures (`tests/sam_behavior_golden.json`,
     `tests/sam_c_renderer_golden.json`)
- Historical design decisions and supersessions are tracked in `docs/adr/`.

## Development & build environment

- **Framework:** Raspberry Pi Pico SDK `2.3.1`, CMake + Ninja, ARM GCC, Python 3.
- **No SWD probe required:** Normal workflow is edit → compile → `.uf2` → flash →
  USB serial / `pvstest` verification.
- **Keep fixes in source control:** Never patch generated files under `build/`
  (or `build/_deps/`) as a permanent fix. Vendored SAM (`third_party/sam/`) and
  FatFs (`third_party/fatfs/`) live directly in-tree; checked-in SAM parser/reciter
  tables are maintained directly.
- **Build commands:**
  - Pico (RP2040): `cmake -S . -B build -G Ninja -DPICO_BOARD=pico && cmake --build build`
  - Pico 2 (RP2350): `cmake -S . -B build-pico2 -G Ninja -DPICO_BOARD=pico2 && cmake --build build-pico2`
  - Expected artifacts: `pvs.elf`, `pvs.bin`, `pvs.hex`, `pvs.uf2`.
- **Host regression tests (ASan/UBSan):** `python3 tests/run_tests.py`
  - Successful compilation or host tests do **not** prove physical hardware
    behavior; report hardware validation (`docs/HARDWARE_VALIDATION.md`)
    separately.

## Hardware & peripheral ownership

All pins and constants live in `include/pvs_config.h`; avoid magic GPIO numbers.
Keep core 1 unused and run flash writes on core 0 only after audio stops.

| Subsystem | Pin(s) / Resource | Implementation |
| --- | --- | --- |
| Audio (default) | GP0, PWM slice 0, DMA 0/1, DMA timer 0 (IRQ0 highest priority) | `src/audio_pwm.c` (+ `src/audio_delay.c` DSP) |
| Audio (optional comparison) | GP0, PIO0 SM0 (`-DPVS_AUDIO_PIO=ON`) | `src/audio_pio.c`, `src/audio_pwm.pio` |
| 4×4 keypad matrix | Cols GP6–GP9, Rows GP10–GP13 (active-low, external 10 kΩ pull-ups on Pico 2), PIO1 SM0 + DMA | `src/matrix.c`, `src/matrix.pio` |
| Dual potentiometers | Pot 1 GP26/ADC0, Pot 2 GP27/ADC1, ADC+DMA averaging, 800-count soft pickup | `src/pots.c` |
| SSD1306 128×64 OLED | Auto-detected PIO0 SM1 I2C: GP15/GP14 (v2.0), GP14/GP15 (v2.1), or GP16/GP17 (prototype, 0°); no DMA/IRQ, bounded 16-col chunks | `src/oled.c`, `src/oled_i2c.c`, `src/oled_i2c.pio` |
| 8× WS2812B LEDs | GP22, PIO | `src/ws2812.c`, `src/ws2812.pio` |
| Composite USB | TinyUSB CDC serial + MSC (`PVS` disk) + USB MIDI (Ch 1) | `src/storage_usb.c`, `src/midi.c`, `src/usb_descriptors.c` |

## Current UI, audio, and storage contract

See `README.md` and `STORAGE.md` for full details:

- **Keypad (10 phrase/bank/preset/lock/chromatic/MIDI slots: `1`–`9`, `0`):**
  - `A`: Voice (`VOICE` — cycles Speed/Pitch ↔ Mouth/Throat)
  - `B`: Sample (rate reversed / bit depth)
  - `*`: Delay (0–1000 ms / 0–120% low-pass self-oscillating feedback)
  - `#`: Delay FX (0–100% mix / 1–8 bit wet crusher)
  - `C`: Chromatic (`1`–`9`, `0` play last phrase at `C`–`A`)
  - `D`: Persistent Bank Mode (compact OLED phrase browser; `1`–`9`, `0` load banks 1–10; Pot 2 scrolls, Pot 1 pans)
  - Mode keys switch on release when no chord occurred; tapping the active mode (`B`, `*`, `#`, `C`, `D`) returns to the previous mode.
  - Hold `D + phrase`: recall preset (<2 s) or store preset (≥2 s) with spoken confirmation.
  - Hold `A`/`B`/`C`/`*`/`#` + phrase: store lock group (`A` locks all 4 Voice params; `C` locks Speed/Pitch; hold ≥2 s clears group; `D+B` clears all locks in bank).
  - `A+D`: USB edit mode; `B+C`: BOOTSEL.
- **Persistent storage (`STORAGE.md`):** Last 1 MiB of QSPI flash reserved via
  `cmake/storage_reservation.ld` for FAT12 volume `PVS`. Firmware updates must
  preserve user files; never auto-format a damaged/nonblank volume; firmware and
  USB host must **never** mount the volume concurrently. Keep backward-compatible
  parsing for legacy `presets.txt` (6/7/11 cols) and `locks_*.txt` (8/12 cols).
- **Speech input:** `S:` text through SAM reciter, `P:` SAM phonemes, `#` comments.
  Never split or truncate phonetic input mid-phoneme. Keep PCM streaming bounded
  without utterance-sized allocations.

## Real-time, memory, and C conventions

- **Audio is highest priority:** No blocking sleeps, dynamic allocations in
  timing-critical paths, flash writes during audio, or USB serial floods inside
  real-time loops.
- **Static & bounded memory:** Treat user files and serial/MIDI input as
  untrusted. Never use unbounded `strcpy`, `strcat`, `sprintf`, or `sscanf`;
  prefer `snprintf`, explicit bounds checks, and integer/fixed-point math.
- **Embedded C style:** Stick to straightforward C11 (`stdint.h`, `bool`,
  `static` module-private helpers, enums for modes/state, short IRQs, checked
  return values). Keep RP2040/RP2350 portable via Pico SDK APIs.
- **Cross-stack sync:** When changing controls, OLED protocol, storage formats,
  or serial/MIDI commands, keep `web/`, `pvstest/`, `docs/pvs-user-guide/`,
  `README.md`, `STORAGE.md`, and host tests aligned.

## Non-goals

Do not:
- Replace SAM with another speech engine or drop phonetic phrases.
- Permanently replace editable flash files with compile-time-only arrays
  (embedded `data/*.txt` are provisioning defaults and read-only fallback only).
- Require an SWD debug probe or SD card.
- Silently change button semantics, slot numbering, or break existing user flash
  files on firmware upgrades.
- Treat generated `build/` files as source or weaken compiler warnings/sanitizers
  to hide bugs.

## Architecture Decision Records (ADRs)

Significant architectural, UX/control-scheme, DSP, storage/protocol format,
hardware/enclosure, and CI/tooling decisions are recorded in `docs/adr/` using
the MADR template (`docs/adr/0000-adr-template.md`) and indexed in
`docs/adr/README.md`.

When making a non-trivial architectural or behavioral change:

- Review relevant existing ADRs in `docs/adr/` before changing established
  designs.
- Add a new sequential ADR (`docs/adr/NNNN-short-kebab-title.md`) and update
  `docs/adr/README.md` alongside the change.
- If the new decision replaces or amends an earlier ADR, update the earlier
  ADR's `Status` and `Superseded by` fields rather than deleting it.
- Include the implementing commit hash(es) once committed.

## Guidance for coding agents

- Before substantial changes, inspect the relevant C modules, headers, tests,
  and ADRs to understand complete behavior and constraints.
- When fixing build or test errors, fix the root cause in source control—never
  patch generated output or weaken `-Wall -Wextra -Werror` / ASan / UBSan.
- When a feature is incomplete or unverified on physical hardware, state that
  explicitly—never present a stub or compile-only change as hardware-verified.
- Preserve working functionality and progress incrementally.
