# 0004. Persistent Bank Mode and Scrollable OLED Phrase Browser on `D`

- **Status:** accepted *(slot count later amended from 12 to 10 by [ADR-0009](0009-dedicated-delay-keys-and-10-slot-architecture.md))*
- **Date:** 2026-12-09
- **Commits:** `a3a4d96`

## Context and Problem Statement

In the original MicroPython-derived control layout, tapping `D` entered Preset Mode while holding `D + key` switched phrase banks. Once PVS gained a 128×64 SSD1306 OLED display, users frequently wanted to inspect what phrases lived in each bank before triggering them—something awkward to do while holding a two-key chord—whereas recalling/storing presets is an occasional deliberate action well suited to a hold chord.

## Decision Drivers

- Make browsing phrases and switching banks effortless with one hand on the physical keypad and 128×64 OLED.
- Allow users to read long phrases across multiple banks without accidentally mutating live SAM voice parameters via the potentiometers.
- Preserve quick access to preset recall (<2 s) and preset store (≥2 s hold) with spoken confirmations.
- Keep Bank Mode visually distinct via dedicated green WS2812 LEDs and a compact OLED layout.

## Considered Options

- Swap `D` so Tap `D` toggles persistent Bank Mode (with OLED phrase browser) and Hold `D + key` recalls/stores presets
- Keep Tap `D` for Preset Mode and add a separate chord to open an OLED phrase browser
- Show phrase previews only in the Web Serial companion and keep the OLED purely for voice parameters

## Decision Outcome

Chosen option: **Swap `D` so Tap `D` toggles persistent Bank Mode (with OLED phrase browser) and Hold `D + key` recalls/stores presets**, because bank exploration and phrase inspection are high-frequency live performance tasks that benefit from a persistent single-tap mode and pot-driven scrolling.

Key behavioral changes in `a3a4d96`:
- **Tap `D`:** Toggles persistent Bank Mode (green LEDs on pair 3–4). The OLED renders a compact 5×7 font list (6 visible rows, right-edge scrollbar, and horizontal overflow chevron).
- **Bank selection & pot browsing:** Pressing phrase keys while in Bank Mode loads the corresponding phrase bank while remaining in Bank Mode; Pot 2 scrolls the phrase rows and Pot 1 pans long phrase text horizontally without altering SAM voice parameters (soft pickup protects voice params upon exit).
- **Hold `D + key`:** Short release (<2 s) recalls the preset and speaks confirmation; ≥2 s hold stores the current voice to that preset and speaks confirmation.
- **Cross-stack sync:** Updated web companion mode labels, user guide, `pvstest`, documentation, and host tests (`tests/test_controls.c`, `tests/test_oled.py`).

### Consequences

- Good, because performers can audit every bank's phrases directly on the instrument without memorizing bank sheets or attaching a computer.
- Good, because holding `D + key` for presets reduces accidental preset overwrites while keeping recall fast.
- Bad, because it diverges from the historical MicroPython `D` button assignment (explicitly overriding it per the user-request source-of-truth rule in `AGENTS.md`).
- Neutral / follow-up: [ADR-0009](0009-dedicated-delay-keys-and-10-slot-architecture.md) later reduced phrase/bank/preset slots from 12 (`1–9, *, 0, #`) to 10 (`1–9, 0`) and made tapping `D` return to the previously active mode.

## Pros and Cons of the Options

### Swap `D`: Tap = persistent Bank Mode + OLED browser; Hold `D + key` = Presets

| Pros | Cons |
| --- | --- |
| One-tap browsing across banks with live OLED phrase list | Reverses legacy MicroPython `D` tap/hold semantics |
| Pot 1/Pot 2 repurposed cleanly for pan/scroll without altering voice | Requires soft-pickup reset when leaving Bank Mode |
| Hold chord makes preset store/recall deliberate and safe | — |

### Keep legacy `D` and add a new chord for phrase browsing

| Pros | Cons |
| --- | --- |
| Preserves legacy MicroPython muscle memory | Adds another obscure multi-key chord to memorize |
| — | Bank switching remains a two-hand/chorded operation |

### Phrase browsing only in Web Serial companion

| Pros | Cons |
| --- | --- |
| Zero extra OLED/UI code on firmware | Breaks standalone portable instrument usability |
| — | Requires a tethered laptop/phone to remember bank contents |

## More Information

- [src/pvs.c](../../src/pvs.c)
- [src/oled.c](../../src/oled.c)
- [tests/test_controls.c](../../tests/test_controls.c)
- [tests/test_oled.py](../../tests/test_oled.py)
- Amended by [ADR-0009](0009-dedicated-delay-keys-and-10-slot-architecture.md)
