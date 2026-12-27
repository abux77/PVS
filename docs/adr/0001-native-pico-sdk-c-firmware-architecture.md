# 0001. Native Pico SDK C Firmware Architecture

- **Status:** accepted
- **Date:** 2026-11-15
- **Commits:** `1a1a86d`

## Context and Problem Statement

PVS (Portable Voice Synthesizer) originated as a MicroPython instrument running SAM (Software Automatic Mouth) speech synthesis on a Raspberry Pi Pico (RP2040). To produce a deterministic, maintainable, standalone hardware instrument that supports both RP2040 (Pico) and RP2350 (Pico 2) from one source tree—without heap fragmentation, MicroPython overhead, or external build-time dependency breakage—PVS needed a native Pico SDK C architecture.

## Decision Drivers

- Real-time, glitch-free audio output on GP0 without per-sample CPU interrupts or utterance-sized PCM allocations.
- Single source tree targeting both RP2040 (250 MHz) and RP2350 (150 MHz) using Pico SDK 2.3.1, CMake, and Ninja.
- Editable user text files (`phrases_*.txt`, `presets.txt`, `locks_*.txt`, `startup_state.txt`) over USB without requiring firmware recompilation or an SD card.
- Reproducible offline builds without unpinned upstream dependency fetches or manual edits to generated `build/_deps/`.
- Host-side regression testing against golden SAM behavior fixtures without requiring a debug probe.

## Considered Options

- Native Pico SDK C firmware with vendored SAM/FatFs, hardware PWM+DMA audio (with PIO comparison option), and reserved-flash FAT + exclusive USB MSC edit mode
- Continuing with MicroPython plus native C user modules
- Pico SDK C++ firmware with LittleFS and runtime-fetched upstream SAM

## Decision Outcome

Chosen option: **Native Pico SDK C firmware with vendored SAM/FatFs, hardware PWM+DMA audio (with PIO comparison option), and reserved-flash FAT + exclusive USB MSC edit mode**, because it satisfies strict RP2040 memory/timing bounds, eliminates upstream linker/fetch fragility, and gives users direct OS file editing over USB.

Key architectural elements established in `1a1a86d`:
- **Vendored SAM engine (`third_party/sam/`, `src/sam/`):** Bounded C reciter, phoneme parser, and streaming renderer adapter with checked-in tables and zero dynamic utterance-sized PCM buffers.
- **Audio pipeline (`src/audio_pwm.c`, optional `src/audio_pio.c`):** Hardware PWM on GP0 (slice 0, carrier `sys_clk / 256`) paced by a fractional DMA timer using double-buffered 2048-sample halfword buffers (8 KiB) and DMA IRQ0 handoff; PIO0 SM0 retained behind `-DPVS_AUDIO_PIO=ON`.
- **Peripheral offload:** Autonomous PIO+DMA 4×4 matrix scanner (`src/matrix.c`, `src/matrix.pio`), ADC+DMA dual-potentiometer sampling with 800-count soft pickup (`src/pots.c`), PIO WS2812 LED driver on GP22 (`src/ws2812.c`), and PIO I2C SSD1306 128×64 OLED driver on GP14/GP15 (`src/oled_i2c.c`, `src/oled.c`).
- **Storage (`src/flash_disk.c`, `src/storage*.c`, `third_party/fatfs/`, `cmake/storage_reservation.ld`):** Last 1 MiB of QSPI flash reserved via linker check for a FAT12 volume (`PVS`), provisioned on blank flash from embedded `data/*.txt` defaults (`tools/embed_storage.py`). Firmware and USB host never mount the volume concurrently; USB edit mode (`A+D` or serial `edit`) unmounts firmware access until SCSI eject.
- **Host test harness (`tests/run_tests.py`):** C + Python tests compiled with ASan/UBSan covering SAM golden outputs, controls, FatFs storage, OLED, and DMA handoff logic.

### Consequences

- Good, because audio, keypad scanning, OLED I2C, and LEDs run deterministically on core 0 with static/bounded buffers and no SWD probe required.
- Good, because firmware updates via UF2 preserve user phrase/preset files in the reserved flash tail.
- Good, because vendoring SAM and FatFs makes builds self-contained and reproducible.
- Bad, because FAT12 on raw QSPI flash lacks journaling and wear levelling, requiring careful eject discipline and backup-file atomic replacement on firmware saves.
- Neutral / follow-up: Physical hardware verification remains distinct from host tests (`docs/HARDWARE_VALIDATION.md`).

## Pros and Cons of the Options

### Native Pico SDK C with vendored SAM/FatFs, PWM+DMA audio, and exclusive USB MSC

| Pros | Cons |
| --- | --- |
| Deterministic static memory and real-time DMA audio | Higher initial porting effort than MicroPython |
| Self-contained offline builds with no upstream CMake fetch issues | Requires maintaining vendored SAM/FatFs adaptations in-tree |
| Native OS drag-and-drop phrase editing via standard FAT12 USB disk | No flash wear levelling or filesystem journaling on FAT12 |
| Portable across RP2040 and RP2350 from one tree | Must enforce strict exclusive ownership between firmware and host |

### Continuing with MicroPython + native C modules

| Pros | Cons |
| --- | --- |
| Faster prototyping and existing reference behavior | Heap fragmentation and GC pauses threaten real-time audio |
| Built-in REPL and filesystem tooling | Higher RAM/CPU overhead and custom firmware image maintenance |

### Pico SDK C++ with LittleFS and fetched upstream SAM

| Pros | Cons |
| --- | --- |
| Better flash wear levelling with LittleFS | Host OSes cannot natively mount LittleFS as a USB drive |
| Upstream SAM updates via CMake FetchContent | Upstream `sam.c`/`reciter.c` linker collisions and unpinned fetches |

## More Information

- [AGENTS.md](../../AGENTS.md)
- [STORAGE.md](../../STORAGE.md)
- [CMakeLists.txt](../../CMakeLists.txt)
- [cmake/storage_reservation.ld](../../cmake/storage_reservation.ld)
- [docs/HARDWARE_VALIDATION.md](../HARDWARE_VALIDATION.md)
