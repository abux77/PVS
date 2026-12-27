# 0005. `pvstest` Qt Quick/C++ Desktop Hardware Test and UF2 Flashing Utility

- **Status:** accepted
- **Date:** 2026-12-09
- **Commits:** `d28dedd`

## Context and Problem Statement

Assembled PVS hardware units require systematic physical bring-up and regression testing across all 16 keypad switches, both potentiometers, the SSD1306 OLED display, USB serial, ALSA USB MIDI, and firmware flashing (including blank BOOTSEL Pico and Pico 2 boards). The browser-based Web Serial companion (`web/`) cannot mount/copy `.uf2` files to BOOTSEL drives, cannot verify OS-level USB MIDI round-trips reliably across platforms, and is designed as a user instrument interface rather than a factory/bench test jig.

## Decision Drivers

- Fast, repeatable bench validation of physical hardware against `docs/HARDWARE_VALIDATION.md` using stock PVS firmware (no special test firmware required).
- Native access to USB serial ports, ALSA USB MIDI, local filesystem/portal file pickers, and BOOTSEL mass-storage mounts (`RPI-RP2` / `RP2350`).
- One-key firmware flashing (`F`) supporting both running PVS units (automatic `bootsel` command, board check, UF2 copy, post-flash build verification) and blank BOOTSEL boards.
- Keep the test utility versioned in-repo alongside firmware so protocol changes stay synchronized.

## Considered Options

- Native Qt Quick / C++ desktop utility in `pvstest/` alongside `web/`
- Extend the browser Web Serial companion (`web/`) with hardware-test panels
- Python CLI/Tkinter test script

## Decision Outcome

Chosen option: **Native Qt Quick / C++ desktop utility in `pvstest/` alongside `web/`**, because Qt Quick/C++ provides direct OS-level USB serial, ALSA MIDI, and filesystem/portal access with a crisp, responsive hardware test UI and standalone unit tests (`pvstest/tests/pvstest_tests.cpp`).

Key capabilities rolled into `pvstest/` in `d28dedd`:
- **Full bench checklist against stock firmware:** 16-key matrix verification, dual-pot sweep tracking, live 128×64 OLED mirror with I2C error counters, and automated ALSA USB MIDI Channel 1 CC round-trip + Note On tests.
- **One-key UF2 flashing (`F`) and file picker (`O`):** Handles both running PVS devices (issues `bootsel`, verifies board family, copies UF2, verifies running build) and blank BOOTSEL Picos, with repo-relative UF2 auto-discovery.
- **Keyboard-driven workflow:** Single-key shortcuts (`Space`, `F`, `O`, `M`, `N`, `R`, `C`, `L`, `?`, `Q`) and localization support (`pvstest/src/i18n/da.json`).

### Consequences

- Good, because assembling and validating new PVS units takes seconds instead of manual multi-terminal procedures.
- Good, because `pvstest` validates stock firmware over the same serial/MIDI interfaces used in production.
- Bad, because protocol/UI changes in firmware now need to stay aligned across firmware, `web/`, and `pvstest/` (three places instead of two).
- Neutral / follow-up: Later extended with GitHub Release auto-fetching ([ADR-0008](0008-automated-ci-firmware-builds-and-rp2350-uf2-validation.md)) and mode-independent direct ADC pot tracking ([ADR-0011](0011-direct-adc-pot-telemetry-for-hardware-testing.md)).

## Pros and Cons of the Options

### Native Qt Quick / C++ utility (`pvstest/`)

| Pros | Cons |
| --- | --- |
| Direct access to serial, ALSA USB MIDI, and BOOTSEL block/mount paths | Requires Qt6/C++ build toolchain on the test host |
| Fast, responsive live OLED mirror and visual 16-key/pot pass-fail dashboard | Linux/ALSA-centric MIDI integration (would need porting for macOS/Windows MIDI) |
| Ships unit tests (`pvstest_tests.cpp`) and clean build scripts (`./bin/build`, `./bin/test`) | Another frontend to update when firmware serial commands evolve |

### Extend browser `web/` companion

| Pros | Cons |
| --- | --- |
| Single client codebase | Browser sandbox blocks BOOTSEL `.uf2` drive detection and flashing |
| No native build toolchain needed | Web MIDI / Web Serial permission prompts slow down bench testing |

### Python CLI / Tkinter script

| Pros | Cons |
| --- | --- |
| Easy to edit without compiling | Harder to render a crisp live 128×64 OLED mirror + full visual switch matrix |
| Cross-platform standard library | Extra runtime dependency management (`pyserial`, `mido`/`python-rtmidi`) |

## More Information

- [pvstest/README.md](../../pvstest/README.md)
- [pvstest/src/backend.cpp](../../pvstest/src/backend.cpp)
- [pvstest/src/Main.qml](../../pvstest/src/Main.qml)
- [docs/HARDWARE_VALIDATION.md](../HARDWARE_VALIDATION.md)
- Extended by [ADR-0008](0008-automated-ci-firmware-builds-and-rp2350-uf2-validation.md) and [ADR-0011](0011-direct-adc-pot-telemetry-for-hardware-testing.md)
