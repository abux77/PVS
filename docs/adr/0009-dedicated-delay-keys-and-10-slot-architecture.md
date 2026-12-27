# 0009. Dedicated `*`/`#` Delay Keys, 10-Slot Architecture, and Delay Presets

- **Status:** accepted
- **Date:** 2026-12-23
- **Commits:** `d5ad9c4`
- **Supersedes:** Keypad `B`-cycling portion of [ADR-0007](0007-self-oscillating-delay-dsp-and-mode-cycling.md); amends slot count in [ADR-0004](0004-persistent-bank-mode-and-oled-phrase-browser.md)

## Context and Problem Statement

Cycling `B` through `Sample → Delay → Delay FX → Normal` ([ADR-0007](0007-self-oscillating-delay-dsp-and-mode-cycling.md)) made switching directly to Delay or Delay FX during live performance clunky and made it impossible to assign distinct hold-mode keys for Sample, Delay, and Delay FX parameter locks. At the same time, the `*` and `#` keys at the bottom of the 4×4 keypad were non-numeric phrase slots (11 and 12) that broke the intuitive `1`–`9`, `0` numeric mapping, and presets did not persist the four delay parameters across recalls or reboots.

## Decision Drivers

- Give Sample (`B`), Delay (`*`), and Delay FX (`#`) immediate one-tap access and their own dedicated hold-chord keys.
- Make mode toggling feel natural: tapping any active mode key (`B`, `*`, `#`, `C`, `D`) should return to the previously selected mode rather than always kicking back to Normal/Voice.
- Align phrase keys, banks, presets, locks, chromatic notes, and MIDI notes cleanly onto the 10 numeric keys (`1`–`9`, `0`).
- Persist all four delay settings (`delay_ms`, `delay_feedback`, `delay_mix`, `delay_bits`) in `presets.txt` while staying backward-compatible with existing 6- and 7-column user preset files on flash.

## Considered Options

- Dedicate `*` to Delay and `#` to Delay FX (keeping `B` for Sample), shrink slots to 10 (`1`–`9`, `0`), toggle active modes back to last mode, and extend `presets.txt` to 11 columns with backward-compatible loading
- Keep 12 phrase slots and retain `B` cycling through Sample/Delay/Delay FX
- Keep 12 phrase slots and use double-tap or shift chords (e.g., `B+A`, `B+C`) for Delay/Delay FX

## Decision Outcome

Chosen option: **Dedicate `*` to Delay and `#` to Delay FX (keeping `B` for Sample), shrink slots to 10 (`1`–`9`, `0`), toggle active modes back to last mode, and extend `presets.txt` to 11 columns with backward-compatible loading**, because direct one-tap access to every sound-shaping mode dramatically improves live playability and unlocks clean dedicated lock chords in [ADR-0010](0010-unified-parameter-locks-and-release-mode-switching.md).

Key changes implemented in `d5ad9c4`:
- **Dedicated mode keys & previous-mode toggle:** `B` = Sample, `*` = Delay, `#` = Delay FX, `C` = Chromatic, `D` = Bank, `A` = Voice (`Speed/Pitch ↔ Mouth/Throat`). Tapping the currently active mode key (`B`, `*`, `#`, `C`, `D`) returns to the last selected mode.
- **10-slot architecture (`PVS_PHRASE_KEYS = 10u`):** Phrases, banks (`phrases_1.txt`–`phrases_10.txt`), presets, locks (`locks_1.txt`–`locks_10.txt`), chromatic notes (`C`–`A`), and USB MIDI notes (`36`–`45`) standardized to 10 slots (`1`–`9`, `0`, with legacy `10` accepted as an alias for `0`). Removed factory `phrases_11.txt` and `phrases_12.txt` and re-seeded banks 1–10 cleanly.
- **Extended preset persistence (`STORAGE.md`, `src/storage_format.c`):** `presets.txt` expanded to 11 columns (`key,speed,pitch,mouth,throat,sample_rate,bit_depth,delay_ms,delay_feedback,delay_mix,delay_bits`). Legacy 6- and 7-column rows still load cleanly (defaulting to 8-bit dry audio with delay off) so existing user flash storage never requires reformatting.
- **Documentation & OLED previews:** Updated `docs/pvs-user-guide` to v0.5 with a physical OLED panel and 14 pixel-exact OLED screen previews rendered directly from `src/oled.c`, plus synced `web/`, `pvstest/`, `README.md`, `STORAGE.md`, `docs/KEYPAD_LAYOUT.txt`, and all regression tests.

### Consequences

- Good, because Sample, Delay, and Delay FX each have one-tap access, distinct LED colors, and unambiguous hold chords for locking.
- Good, because toggling any mode returns to the user's previous working mode (e.g., bouncing between Delay and Delay FX or Bank and Voice).
- Good, because existing user `presets.txt` files on flash upgrade seamlessly without data loss or formatting.
- Bad, because users lose 2 phrase/bank/preset slots per bank (10 instead of 12) and 2 chromatic semitones (`A#`, `B` in the single-octave keypad layout).
- Neutral / follow-up: Enabled Delay/Delay FX parameter locks in [ADR-0010](0010-unified-parameter-locks-and-release-mode-switching.md).

## Pros and Cons of the Options

### Dedicated `*`/`#` Delay keys + 10-slot architecture + 11-column presets

| Pros | Cons |
| --- | --- |
| Instant one-tap access to Sample, Delay, and Delay FX | Reduces phrases/banks/presets/chromatic notes from 12 to 10 |
| Clean 1:1 mapping of numeric keys `1–9, 0` to 10 slots | Existing users with `phrases_11.txt`/`phrases_12.txt` cannot select banks 11–12 |
| Enables dedicated `* + phrase` and `# + phrase` lock chords | Touches firmware, storage, OLED, web, pvstest, user guide, and tests |
| Backward-compatible 6/7/11-column `presets.txt` preserves user flash | — |

### Keep 12 slots and `B`-button cycling

| Pros | Cons |
| --- | --- |
| Preserves full 12-semitone chromatic octave and 12 banks | Multi-tap cycling makes live Delay/Delay FX tweaking slow |
| Zero slot-count migration | Cannot distinguish Sample/Delay/Delay FX hold-lock chords cleanly |

### Keep 12 slots + double-tap or shift chords for Delay

| Pros | Cons |
| --- | --- |
| Keeps 12 phrase slots | Double-tap adds input latency to single-tap `B` |
| — | Multi-key shift chords are hard to remember and perform live |

## More Information

- [src/pvs.c](../../src/pvs.c)
- [src/storage_format.c](../../src/storage_format.c)
- [STORAGE.md](../../STORAGE.md)
- [docs/KEYPAD_LAYOUT.txt](../KEYPAD_LAYOUT.txt)
- [docs/pvs-user-guide/index.html](../pvs-user-guide/index.html)
- Supersedes keypad portion of [ADR-0007](0007-self-oscillating-delay-dsp-and-mode-cycling.md)
- Followed by [ADR-0010](0010-unified-parameter-locks-and-release-mode-switching.md)
