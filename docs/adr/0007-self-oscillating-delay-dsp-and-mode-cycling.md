# 0007. Low-Pass Self-Oscillating Delay DSP and Multi-Mode `A`/`B` Cycling

- **Status:** partially superseded by [ADR-0009](0009-dedicated-delay-keys-and-10-slot-architecture.md) *(delay DSP engine and `A` Voice cycling remain accepted; `B`-cycle mapping for Delay/Delay FX was superseded by dedicated `*` and `#` keys)*
- **Date:** 2026-12-10
- **Commits:** `ec40b1d`, `65b1f92`
- **Superseded by:** [ADR-0009](0009-dedicated-delay-keys-and-10-slot-architecture.md) *(keypad mapping portion)*

## Context and Problem Statement

SAM speech synthesis benefits dramatically from dub/tape-style delay and independent wet-signal bitcrushing for live performance. Adding a musical, self-oscillating delay on RP2040 required fitting a static delay ring buffer into SRAM without breaking real-time PWM/DMA audio, avoiding harsh digital clipping or DC latching above 100% feedback, and exposing four new parameters (Time, Feedback, Mix, Delay Bits) on a 2-pot, 4-function-key (`A`–`D`) keypad.

## Decision Drivers

- Musical, dub-style delay up to 1000 ms (22050 samples at 22050 Hz nominal) with smooth live pitch-sweep time modulation and controlled self-oscillation up to 120% feedback.
- Independent wet-path bitcrushing (1–8 bits) and wet/dry mix (0–100%) so echoes can degrade separately from the dry voice.
- Zero dynamic allocation and purely fixed-point integer DSP inside the audio rendering path.
- Clean keypad UX for two Voice pages (Speed/Pitch and Mouth/Throat) and Sample/Delay/Delay FX modes without removing any of the 12 phrase keys at the time.

## Considered Options

- Static fixed-point Q8 mono delay DSP (`src/audio_delay.c`) with 1-pole LPF, DC blocker, soft clipping, and slewed read pointer; expose Voice pages via `A` cycling and Sample/Delay/Delay FX via `B` cycling
- 8-bit unsigned delay ring buffer (22 KiB) without feedback filtering or soft clipping
- External hardware PT2399 delay circuit on the PCB instead of firmware DSP

## Decision Outcome

Chosen option: **Static fixed-point Q8 mono delay DSP (`src/audio_delay.c`) with 1-pole LPF, DC blocker, soft clipping, and slewed read pointer; expose Voice pages via `A` cycling and Sample/Delay/Delay FX via `B` cycling**, because integer Q8.8 internal headroom (`int16_t ring[22050]`, ~44 KiB static SRAM) prevents quantization noise and DC lockup during >100% self-oscillation, while `A`/`B` cycling initially preserved all 12 phrase slots.

Key architectural elements (`ec40b1d`, `65b1f92`):
- **Delay DSP (`src/audio_delay.c`, `include/audio_delay.h`):**
  - 22050-sample `int16_t` ring buffer (0–1000 ms, `0 ms` = bypass; tail capped/monitored up to `AUDIO_DELAY_MAX_TAIL_MS = 8000 ms` when not self-oscillating).
  - Feedback path (0–120%) contains a 1-pole low-pass filter (`alpha = 112/256`, `fc ≈ 2.0 kHz` at 22050 Hz), 1-pole DC blocker (`alpha = 4/256`, `fc ≈ 55 Hz`), and piecewise soft saturation (`soft_clip_q8`) so >100% feedback self-oscillates warmly without rail-locking.
  - Fractional Q8 read-pointer slew (`DELAY_SLEW_Q8 = 96`, ~0.375 samples/sample) gives click-free tape-style pitch sweeps when turning Delay Time live; engaging from bypass snaps cleanly without a 0→target chirp.
  - Independent 1–8 bit wet crusher using a cached 256-byte `delay_quant_lut` and 0–100% wet/dry mix.
- **Control & MIDI mapping:** Added live delay modulation during playback/tails, USB MIDI CC 26–29, purple (Delay) and cyan (Delay FX) LED colors on pair 1–2, and OLED readouts. `A` cycled between Voice Speed/Pitch and Mouth/Throat; `B` initially cycled `Sample → Delay → Delay FX → Normal`.

### Consequences

- Good, because PVS gained rich, tape-like, self-oscillating dub delay and independent bitcrushed echoes on stock hardware with zero extra BOM cost.
- Good, because cycling `A` between Speed/Pitch and Mouth/Throat unified both voice pages under one intuitive `VOICE` key (still active today).
- Bad, because cycling `B` through three modes (`Sample → Delay → Delay FX`) required multiple taps to reach Delay FX during live performance and prevented dedicating separate mode-hold keys for Sample/Delay/Delay FX locks—leading directly to [ADR-0009](0009-dedicated-delay-keys-and-10-slot-architecture.md).
- Bad, because the 44 KiB `int16_t` ring buffer is the largest static RAM consumer in the firmware, making [ADR-0006](0006-firmware-resource-and-host-sync-optimizations.md)'s RAM savings essential.

## Pros and Cons of the Options

### Static Q8.8 fixed-point DSP (`int16_t` ring) + `A`/`B` cycling

| Pros | Cons |
| --- | --- |
| Warm LPF + DC blocker + soft clip enables musical >100% self-oscillation | Uses ~44 KiB static SRAM on RP2040 |
| Pure fixed-point math works fast on Cortex-M0+ (no FPU needed) | Multi-tap `B` cycling slowed down live Delay/Delay FX access (fixed in ADR-0009) |
| Zero extra PCB components; controllable via presets, locks, and MIDI CC 26–29 | — |

### 8-bit raw ring buffer without LPF/soft clip

| Pros | Cons |
| --- | --- |
| Half the SRAM (~22 KiB) | Harsh digital wrap/clipping and DC runaway during self-oscillation |
| Simpler inner loop | High quantization noise floor on quiet delay tails |

### Hardware PT2399 delay PCB redesign

| Pros | Cons |
| --- | --- |
| Zero MCU RAM/CPU usage | Requires PCB/enclosure redesign and higher hardware BOM cost |
| Authentic analog noise character | Cannot save/recall delay settings in presets, locks, or MIDI CC |

## More Information

- [src/audio_delay.c](../../src/audio_delay.c)
- [include/audio_delay.h](../../include/audio_delay.h)
- [src/pvs.c](../../src/pvs.c)
- Keypad mapping superseded by [ADR-0009](0009-dedicated-delay-keys-and-10-slot-architecture.md)
- Parameter locks added in [ADR-0010](0010-unified-parameter-locks-and-release-mode-switching.md)
