# 0011. Direct ADC `pots` Serial Telemetry for Mode-Independent Hardware Testing

- **Status:** accepted
- **Date:** 2026-12-26
- **Commits:** `fad6e7d`

## Context and Problem Statement

In `pvstest`, potentiometer sweep verification previously inferred physical pot movement indirectly from mapped synth parameters reported by the `params` serial command. That approach broke down whenever the instrument was in a mode whose pots did not map cleanly to `params` (such as Bank Mode, where Pot 1/Pot 2 pan and scroll the OLED phrase list, or Chromatic Mode, where Pot 1 is inactive), or while soft-pickup (`PVS_PICKUP_THRESHOLD = 800`) suppressed parameter changes until the user turned past the threshold.

## Decision Drivers

- Verify both physical potentiometers (`GP26`/ADC0 and `GP27`/ADC1) reliably across full 0–65535 travel in *every* operating mode (Voice, Sample, Delay, Delay FX, Chromatic, Bank, etc.).
- Keep hardware validation working on stock firmware without requiring a special test build or mutating instrument voice state.
- Expose soft-pickup engagement state alongside raw ADC readings for transparent diagnostics.
- Follow the existing bounded, core-0 request/response USB serial protocol design (no background streaming, no audio interference).

## Considered Options

- Add a dedicated `pots` USB serial command (`PVS POTS 1 <raw0> <raw1> <active_mask> <mode>`) returning direct averaged ADC readings and pickup state, and poll it in `pvstest`
- Force PVS into Voice mode automatically from `pvstest` before running pot checks
- Extend the existing `params` response line with extra raw ADC columns

## Decision Outcome

Chosen option: **Add a dedicated `pots` USB serial command (`PVS POTS 1 <raw0> <raw1> <active_mask> <mode>`) returning direct averaged ADC readings and pickup state, and poll it in `pvstest`**, because it decouples physical ADC hardware verification from mode-dependent synth parameter mapping while keeping the existing `params` protocol untouched for `web/` and older clients.

Key changes implemented in `fad6e7d`:
- **Firmware API (`include/pvs.h`, `src/pvs.c`):** Added `pvs_pots_t` (`uint16_t raw[2]`, `uint8_t active_mask`, `uint8_t mode`) and `pvs_pots_read()`, reading live averaged 16-bit ADC values from `pots_read()` together with each pot's soft-pickup active bit and current mode (including USB edit / BOOTSEL states).
- **USB serial command (`src/storage_usb.c`):** Added bounded `pots` command responding with a single versioned line: `PVS POTS 1 <raw0> <raw1> <active_mask> <mode>\n`.
- **`pvstest` integration (`pvstest/src/backend.cpp`, `pvstest/src/Main.qml`, `pvstest/tests/pvstest_tests.cpp`):** Polls `pots` to track live pot position and full-travel sweep completion across all modes, with fallback/tests covering both firmware (`tests/test_controls.c`) and `pvstest`.

### Consequences

- Good, because bench technicians can test both pots immediately regardless of what mode the PVS is currently in—including Bank Mode and Chromatic Mode—without hitting soft-pickup blind spots.
- Good, because the versioned `PVS POTS 1 ...` response leaves `params` backward-compatible for `web/` and external scripts.
- Good, because `pots` is a tiny, bounded, request/response query on core 0 with negligible Flash/CPU cost.
- Bad, because `pvstest` issues one additional short serial command per poll cycle when connected to newer firmware.

## Pros and Cons of the Options

### Dedicated `pots` serial command (`PVS POTS 1 ...`)

| Pros | Cons |
| --- | --- |
| Mode-independent, direct 16-bit ADC visibility across all operating modes | Adds one extra serial command to the console surface |
| Zero breaking changes to `params` or `web/` companion | Older firmware builds without `pots` require fallback handling in `pvstest` |
| Exposes soft-pickup `active_mask` for debugging pickup behavior | — |

### Auto-switch PVS into Voice mode from `pvstest`

| Pros | Cons |
| --- | --- |
| No firmware protocol change | Mutates user/device mode during testing and still suffers from soft-pickup deadzones |
| — | Cannot verify pots while testing Bank/Chromatic/Delay modes |

### Append raw ADC fields to `params`

| Pros | Cons |
| --- | --- |
| No extra serial round-trip | Risks breaking strict `params` parsers in `web/` or existing tests |
| — | Couples hardware ADC telemetry into the logical synth-parameter endpoint |

## More Information

- [include/pvs.h](../../include/pvs.h)
- [src/pvs.c](../../src/pvs.c)
- [src/storage_usb.c](../../src/storage_usb.c)
- [pvstest/src/backend.cpp](../../pvstest/src/backend.cpp)
- [tests/test_controls.c](../../tests/test_controls.c)
- [pvstest/tests/pvstest_tests.cpp](../../pvstest/tests/pvstest_tests.cpp)
