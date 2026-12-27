# Architecture Decision Records (ADRs)

This directory tracks significant architectural, UX, hardware, storage, and tooling decisions for the **PVS (Portable Voice Synthesizer)** project using the [MADR](https://adr.github.io/madr/) (Markdown Architectural Decision Records) format.

ADRs `0001` through `0011` were reconstructed retroactively from git commit history (`1a1a86d`..`fad6e7d`) to establish a complete baseline. Going forward, add a new ADR whenever a change introduces or alters a significant architecture, control scheme, storage/protocol format, DSP design, hardware/enclosure variant, or build/test workflow.

## Index

| ADR | Title | Date | Status | Commits |
| --- | --- | --- | --- | --- |
| [0001](0001-native-pico-sdk-c-firmware-architecture.md) | Native Pico SDK C Firmware Architecture | 2026-11-15 | Accepted | `1a1a86d` |
| [0002](0002-web-companion-usb-midi-and-github-pages.md) | Web Serial Companion, USB MIDI Input, and GitHub Pages Docs | 2026-11-15 | Accepted | `6a77ffb`, `d888262`, `3645773`, `af77d84`, `283c904`, `845e955`, `fe77855` |
| [0003](0003-in-repo-enclosure-cad-and-hardware-sources.md) | In-Repo Enclosure CAD/Print Files and KiCad/FreeCAD Hardware Sources | 2026-11-19 | Accepted | `c58db04`, `6129554`, `3574037`, `6c34c9b` |
| [0004](0004-persistent-bank-mode-and-oled-phrase-browser.md) | Persistent Bank Mode and Scrollable OLED Phrase Browser on `D` | 2026-12-09 | Accepted *(amended by [0009](0009-dedicated-delay-keys-and-10-slot-architecture.md))* | `a3a4d96` |
| [0005](0005-pvstest-desktop-hardware-utility.md) | `pvstest` Qt Quick/C++ Desktop Hardware Test and UF2 Flashing Utility | 2026-12-09 | Accepted | `d28dedd` |
| [0006](0006-firmware-resource-and-host-sync-optimizations.md) | Firmware Flash/RAM/CPU Optimizations and Revision-Based OLED Sync | 2026-12-10 | Accepted | `1bc9866` |
| [0007](0007-self-oscillating-delay-dsp-and-mode-cycling.md) | Low-Pass Self-Oscillating Delay DSP and Multi-Mode `A`/`B` Cycling | 2026-12-10 | Partially Superseded by [0009](0009-dedicated-delay-keys-and-10-slot-architecture.md) | `ec40b1d`, `65b1f92` |
| [0008](0008-automated-ci-firmware-builds-and-rp2350-uf2-validation.md) | Automated GitHub Firmware Builds and Multi-Family RP2350/E10 UF2 Validation | 2026-12-10 | Accepted | `82c21f0`, `b4a0534`, `3578741` |
| [0009](0009-dedicated-delay-keys-and-10-slot-architecture.md) | Dedicated `*`/`#` Delay Keys, 10-Slot Architecture, and Delay Presets | 2026-12-23 | Accepted | `d5ad9c4` |
| [0010](0010-unified-parameter-locks-and-release-mode-switching.md) | Unified Voice/Delay Parameter Locks, Release Mode Switching, and OLED Lock Banner | 2026-12-23 | Accepted *(banner amended by [0012](0012-full-size-inverted-oled-lock-title-banner.md))* | `da48b83`, `70ca71e` |
| [0011](0011-direct-adc-pot-telemetry-for-hardware-testing.md) | Direct ADC `pots` Serial Telemetry for Mode-Independent Hardware Testing | 2026-12-26 | Accepted | `fad6e7d` |
| [0012](0012-full-size-inverted-oled-lock-title-banner.md) | Full-Size Inverted OLED Mode Title Banner with Far-Right Lock Icon | 2026-12-26 | Accepted | *(pending commit)* |

## Creating a New ADR

1. Copy [`0000-adr-template.md`](0000-adr-template.md) to `NNNN-short-kebab-title.md` using the next sequential 4-digit number.
2. Fill in the metadata (`Status`, `Date`, `Commits`), Context, Decision Drivers, Considered Options, Decision Outcome, Consequences, and Pros/Cons tables.
3. Add a row to the index table in this `README.md`.
4. If the new ADR replaces or amends an earlier decision, update the older ADR's `Status` and `Superseded by` fields (do not delete historical ADRs).
5. Commit the ADR alongside the code/hardware/doc change it documents.
