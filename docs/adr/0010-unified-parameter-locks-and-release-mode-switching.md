# 0010. Unified Voice/Delay Parameter Locks, Release Mode Switching, and OLED Lock Banner

- **Status:** accepted *(OLED lock banner rendering superseded by [ADR-0012](0012-full-size-inverted-oled-lock-title-banner.md))*
- **Date:** 2026-12-23
- **Commits:** `da48b83`, `70ca71e`
- **Superseded by:** [ADR-0012](0012-full-size-inverted-oled-lock-title-banner.md) *(OLED lock banner styling portion)*

## Context and Problem Statement

With `*` (Delay) and `#` (Delay FX) now dedicated mode keys ([ADR-0009](0009-dedicated-delay-keys-and-10-slot-architecture.md)), performers wanted per-phrase parameter locks for Delay and Delay FX just like Voice and Sample locks. However, two usability friction points existed: (1) switching modes immediately on key *press* caused unwanted mode flickers when holding a mode key (`A`/`B`/`C`/`*`/`#`/`D`) strictly to execute a lock, preset, or `A+D` chord; and (2) `A + phrase` originally locked only Mouth/Throat (or depended on which Voice sub-page was active), surprising performers who expected `A + phrase` to snapshot the entire Voice (`Speed`, `Pitch`, `Mouth`, `Throat`), while lock store/clear operations lacked clear visual confirmation on the OLED.

## Decision Drivers

- Extend per-phrase locks cleanly to Delay (time/feedback) and Delay FX (mix/bits) with backward-compatible `locks_*.txt` storage.
- Eliminate spurious mode jumps when holding a mode key as a modifier for locks, presets, or chords (`A+D`, `B+C`, `D+B`).
- Make `A + phrase` lock all four Voice parameters (`Speed`, `Pitch`, `Mouth`, `Throat`) predictably, while keeping `C + phrase` for Pitch/Speed-only locks.
- Give immediate, unmistakable visual confirmation on the 128×64 OLED whenever a lock is stored or cleared.

## Considered Options

- Extend `locks_*.txt` to 12 columns with bit flags `8` (Delay) and `16` (Delay FX), switch modes on key release when no chord occurred, lock all four Voice parameters on `A + phrase`, and show a transient OLED lock banner
- Keep press-triggered mode switching and undo the mode change if a phrase key is pressed during the hold
- Keep `A + phrase` locking only the currently visible Voice sub-page (Speed/Pitch vs Mouth/Throat)

## Decision Outcome

Chosen option: **Extend `locks_*.txt` to 12 columns with bit flags `8` (Delay) and `16` (Delay FX), switch modes on key release when no chord occurred, lock all four Voice parameters on `A + phrase`, and show a transient OLED lock banner**, because release-based switching cleanly separates tap-to-switch from hold-for-chord without mode flicker, and locking all four Voice parameters on `A + phrase` matches the unified `VOICE` heading.

Key changes implemented in `da48b83` and `70ca71e`:
- **Delay & Delay FX lock flags (`include/storage.h`, `src/storage_format.c`, `STORAGE.md`):** Expanded `locks_1.txt`…`locks_10.txt` to 12 columns (`key,flags,speed,pitch,mouth,throat,sample_rate,bit_depth,delay_ms,delay_feedback,delay_mix,delay_bits`). Added lock bit flags `8` (`* + phrase`: Delay time/feedback) and `16` (`# + phrase`: Delay FX mix/bits) alongside `1` (Speed/Pitch), `2` (Mouth/Throat), and `4` (Sample rate/bit depth). Legacy 8-column lock files continue to load cleanly.
- **Unified Voice lock (`70ca71e`):** Holding `A + phrase` now sets both flags `1 | 2` (all four Voice parameters: Speed, Pitch, Mouth, Throat) regardless of which Voice OLED page is displayed; holding for ≥2 s clears both. `C + phrase` remains available for Speed/Pitch-only locks (flag `1`).
- **Release-based mode switching (`src/pvs.c`):** Mode keys (`A`, `B`, `C`, `D`, `*`, `#`) record press state and perform their mode switch on key *release* only if no chord (lock, preset, `A+D` USB edit, `B+C` BOOTSEL, `D+B` clear-all-locks) was consumed during the hold.
- **OLED lock banner (`src/oled.c`, `include/oled.h`):** While playing a phrase whose active mode has a parameter lock, replaces the normal mode header with an inverted top banner (`oled_show_locked`) and displays the locked values on the two parameter rows. *(Banner typography and icon layout later updated in [ADR-0012](0012-full-size-inverted-oled-lock-title-banner.md).)*

### Consequences

- Good, because every sound-shaping dimension (Voice, Sample, Pitch, Delay, Delay FX) can be locked per phrase and persisted across reboots without breaking legacy 8-column lock files.
- Good, because holding a mode key to lock a phrase, recall a preset, or enter USB edit mode no longer flashes or leaves the instrument in the wrong mode.
- Good, because `A + phrase` behaves consistently no matter which `VOICE` page is active, and the OLED lock banner confirms every store/clear visually.
- Bad, because release-based mode switching introduces a tiny perceptual delay (from press to release, typically ~50–100 ms) compared to press-edge switching, though this is standard for tap-vs-hold modifier keys.

## Pros and Cons of the Options

### Release mode switching + 12-column Delay locks + 4-param `A` lock + OLED banner

| Pros | Cons |
| --- | --- |
| Zero mode flicker or accidental mode changes during lock/preset/edit chords | Mode tap activates on release rather than press edge |
| Full per-phrase Delay and Delay FX locking with legacy 8-column file compatibility | Slightly more complex hold/chord state machine in `src/pvs.c` |
| `A + phrase` always snapshots complete voice timbre (all 4 params) | — |
| Clear OLED visual confirmation on lock store/clear | — |

### Press-triggered switching with rollback on chord

| Pros | Cons |
| --- | --- |
| Instant press-edge feedback for mode taps | OLED and WS2812 LEDs visibly flicker to the wrong mode before rolling back |
| — | Soft-pickup state gets disturbed on every hold chord |

### Lock only the active Voice sub-page on `A + phrase`

| Pros | Cons |
| --- | --- |
| Finer-grained Mouth/Throat-only lock without changing Speed/Pitch | Confusing UX since both pages share the `VOICE` OLED title; users expect full voice recall |
| — | Forces two separate lock actions to snapshot one voice |

## More Information

- [src/pvs.c](../../src/pvs.c)
- [src/oled.c](../../src/oled.c)
- [src/storage_format.c](../../src/storage_format.c)
- [STORAGE.md](../../STORAGE.md)
- [tests/test_controls.c](../../tests/test_controls.c)
- [tests/test_storage.c](../../tests/test_storage.c)
- [tests/test_oled.py](../../tests/test_oled.py)
