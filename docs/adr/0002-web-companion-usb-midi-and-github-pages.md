# 0002. Web Serial Companion, USB MIDI Input, and GitHub Pages Docs

- **Status:** accepted
- **Date:** 2026-11-15
- **Commits:** `6a77ffb`, `d888262`, `3645773`, `af77d84`, `283c904`, `845e955`, `fe77855`

## Context and Problem Statement

With core firmware working over USB CDC serial and USB MSC, users still needed an intuitive way to control PVS remotely, mirror its 128×64 OLED screen, integrate it with DAWs/sequencers, and learn the keypad layout without installing platform-specific drivers or native desktop software.

## Decision Drivers

- Zero-install remote control and live OLED viewing across macOS, Linux, and Windows.
- Standard musical instrument integration via class-compliant USB MIDI (CC parameter control and Note On phrase triggering) without breaking audio timing.
- Single, always-up-to-date public URL hosting both the web companion app and an interactive illustrated user guide.
- Bounded, nonblocking firmware protocol extensions that stay strictly on core 0 and never disrupt DMA audio.

## Considered Options

- Composite USB (CDC + MSC + MIDI) with a static Web Serial companion (`web/`) and interactive HTML user guide (`docs/pvs-user-guide/`) deployed together on GitHub Pages
- Native cross-platform desktop companion app (Electron/Qt) only
- USB CDC text-only terminal workflow with static Markdown docs

## Decision Outcome

Chosen option: **Composite USB (CDC + MSC + MIDI) with a static Web Serial companion (`web/`) and interactive HTML user guide (`docs/pvs-user-guide/`) deployed together on GitHub Pages**, because it adds class-compliant DAW/MIDI support and a zero-install browser UI while keeping the firmware protocol simple and bounded.

Key architectural elements:
- **USB MIDI input (`src/midi.c`, `include/tusb_config.h`, `src/usb_descriptors.c`):** Class-compliant TinyUSB MIDI device interface filtered to Cable 0 / Channel 1, bounded to 16 packets per `midi_task()` call so MIDI traffic cannot starve audio or controls. Supports CC modulation and Note On phrase triggering.
- **Line-oriented USB serial protocol (`src/storage_usb.c`, `web/protocol.mjs`):** Added request/response commands (`bank`, `phrase KEY CHUNK`, `key`, `params`, `set`, `oled 0..15`) returning bounded lines/64-byte OLED chunks with no background streaming task.
- **Static web companion (`web/`):** Vanilla HTML/CSS/ES modules using the browser Web Serial API, tested via Node (`tests/test_web.mjs`) and headless browser tests (`tests/test_companion_browser.py`).
- **Interactive user guide & unified deployment (`docs/pvs-user-guide/`, GitHub Pages workflow):** Single-page interactive HTML guide with vector PVS logo and clickable keypad highlighting, published alongside `web/` under the same GitHub Pages site (`abux77.github.io/PVS/` and `/pvs-user-guide/`).

### Consequences

- Good, because users can operate PVS, inspect OLED output, and browse documentation straight from Chromium-based browsers without installing software.
- Good, because PVS acts as a plug-and-play USB MIDI synth module alongside CDC serial and MSC edit mode.
- Bad, because Web Serial requires Chromium-based browsers and lacks direct OS-level BOOTSEL drive flashing or ALSA MIDI loopback testing (later addressed by [ADR-0005](0005-pvstest-desktop-hardware-utility.md)).
- Bad, because adding USB MIDI increases composite USB descriptor complexity and requires careful TinyUSB endpoint budgeting.

## Pros and Cons of the Options

### Composite USB + static Web Serial app + GitHub Pages user guide

| Pros | Cons |
| --- | --- |
| Zero installation; works on any OS with a Web Serial browser | Web Serial not supported in Firefox/Safari |
| Class-compliant USB MIDI works natively in DAWs and hardware hosts | Composite CDC+MSC+MIDI descriptor must stay within RP2040 endpoint limits |
| Zero-dependency static hosting on GitHub Pages | Cannot flash BOOTSEL `.uf2` files directly from browser sandbox |

### Native desktop companion app only

| Pros | Cons |
| --- | --- |
| Full OS access (serial, MIDI, filesystem, flashing) | Requires building, packaging, and distributing OS binaries for casual users |
| Browser-independent | Slower onboarding for end users |

### CDC terminal + Markdown docs only

| Pros | Cons |
| --- | --- |
| Minimal firmware and maintenance overhead | Poor usability for live parameter tweaking and OLED mirroring |
| No browser API dependency | No MIDI integration with external music gear |

## More Information

- [src/midi.c](../../src/midi.c)
- [web/README.md](../../web/README.md)
- [web/protocol.mjs](../../web/protocol.mjs)
- [docs/pvs-user-guide/README.md](../pvs-user-guide/README.md)
- [tests/test_midi.py](../../tests/test_midi.py)
- [tests/test_companion_browser.py](../../tests/test_companion_browser.py)
