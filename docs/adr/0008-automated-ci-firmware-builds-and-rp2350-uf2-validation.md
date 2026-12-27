# 0008. Automated GitHub Firmware Builds and Multi-Family RP2350/E10 UF2 Validation

- **Status:** accepted
- **Date:** 2026-12-10
- **Commits:** `82c21f0`, `b4a0534`, `3578741`

## Context and Problem Statement

Building and distributing board-specific `.uf2` images for both Raspberry Pi Pico (RP2040) and Pico 2 (RP2350) manually was error-prone, and `pvstest` users needed a one-key way to fetch and flash the newest verified firmware without setting up the Pico SDK locally. Furthermore, Pico SDK 2.3.1 emits multi-family UF2 images for RP2350—including an RP2350-E10 erratum workaround consisting of a single `ABSOLUTE` (`0xE48BFF57`) preamble block whose `num_blocks` header field is `2`—which caused naive single-family UF2 validators to falsely reject valid Pico 2 firmware.

## Decision Drivers

- Automatically produce and publish verified `pvs-pico.uf2`, `pvs-pico2.uf2`, and a machine-readable `firmware-manifest.json` on every firmware push to `main`.
- Allow `pvstest` (`U` shortcut) to fetch, checksum-verify, cache, and flash the latest GitHub Release without requiring a local ARM toolchain or Pico SDK.
- Accurately validate UF2 magic numbers, block counts, and expected board family IDs for both RP2040 (`0xE48BFF56`) and multi-family RP2350 (`0xE48BFF59`/`0xE48BFF5A`/`0xE48BFF5B`, plus the `0xE48BFF57` RP2350-E10 preamble).
- Keep CI and `pvstest` UF2 validation rules identical so broken images are never published or flashed.

## Considered Options

- GitHub Actions rolling `latest` release workflow (`.github/workflows/firmware.yml`) with cached Pico SDK 2.3.1, manifest + SHA-256, per-family UF2 validation (handling RP2350-E10), and `pvstest` auto-fetch
- Manual local builds uploaded to versioned GitHub Releases
- Single universal UF2 combining RP2040 and RP2350 images

## Decision Outcome

Chosen option: **GitHub Actions rolling `latest` release workflow (`.github/workflows/firmware.yml`) with cached Pico SDK 2.3.1, manifest + SHA-256, per-family UF2 validation (handling RP2350-E10), and `pvstest` auto-fetch**, because it guarantees every `main` firmware change builds cleanly for both boards, validates UF2 integrity before publishing, and delivers instant updates inside `pvstest`.

Key architectural elements (`82c21f0`, `b4a0534`, `3578741`):
- **CI workflow (`.github/workflows/firmware.yml`):** Triggers on pushes to `main` touching firmware/build/data paths (or manual `workflow_dispatch`), caches Pico SDK 2.3.1 + TinyUSB, derives deterministic `PVS_BUILD_NUMBER` from `git rev-list --count HEAD`, and builds separate `build-pico` (`pico`) and `build-pico2` (`pico2`) trees with Ninja.
- **Per-family UF2 validation:** Parses every 512-byte UF2 block, verifies magic numbers (`0x0A324655`, `0x9E5D5157`, `0x0AB16F30`), groups block counts by `familyID`, confirms board-appropriate family presence (`0xE48BFF56` for Pico; `0xE48BFF59`/`0xE48BFF5A`/`0xE48BFF5B` for Pico 2), and explicitly permits the RP2350-E10 single-block `ABSOLUTE` (`0xE48BFF57`) preamble where `1 <= count <= num_blocks`.
- **Manifest & rolling release:** Generates `firmware-manifest.json` (schema v1 with build number, commit SHA, subject, timestamps, URLs, byte sizes, and SHA-256 hashes) and updates the rolling `latest` tag/GitHub Release.
- **`pvstest` integration (`pvstest/src/backend.cpp`, `pvstest/tests/pvstest_tests.cpp`):** Fetches `firmware-manifest.json`, downloads and SHA-256-verifies board-specific UF2s into local cache, applies the identical multi-family + RP2350-E10 validator before flashing, and covers all edge cases in unit tests.

### Consequences

- Good, because both RP2040 and RP2350 builds are continuously verified in CI and immediately downloadable inside `pvstest` (`U` then `F`).
- Good, because RP2350-E10 erratum UF2 images pass strict structural validation without weakening integrity checks for payload families.
- Bad, because force-moving the rolling `latest` tag means historical firmware binaries are overwritten unless explicit versioned tags/releases are also cut.
- Neutral / follow-up: CI still does not prove physical hardware behavior; `docs/HARDWARE_VALIDATION.md` remains required for hardware sign-off.

## Pros and Cons of the Options

### Automated rolling `latest` CI release + manifest + multi-family UF2 validator

| Pros | Cons |
| --- | --- |
| Zero-effort dual-board (Pico + Pico 2) verification on every firmware push | Rolling `latest` tag overwrites prior artifacts unless versioned releases are tagged |
| `pvstest` auto-fetches SHA-256-verified firmware with one keypress (`U`) | CI depends on caching/cloning Pico SDK 2.3.1 and `picotool` on Ubuntu runners |
| Catches RP2040/RP2350 cross-target regressions and corrupt UF2s early | Validator must stay mirrored between `.github/workflows/firmware.yml` and `pvstest` |

### Manual local builds and uploads

| Pros | Cons |
| --- | --- |
| No CI workflow maintenance | Easy to forget building Pico 2 or upload stale binaries |
| Clean immutable release history | Slower iteration when testing hardware on multiple machines |

### Single combined universal UF2

| Pros | Cons |
| --- | --- |
| Only one `.uf2` file for users to pick | Larger download/flash file and extra merge tooling |
| — | Harder to assert strict per-board target selection in `pvstest` |

## More Information

- [.github/workflows/firmware.yml](../../.github/workflows/firmware.yml)
- [tools/build_id.py](../../tools/build_id.py)
- [pvstest/src/backend.cpp](../../pvstest/src/backend.cpp)
- [pvstest/tests/pvstest_tests.cpp](../../pvstest/tests/pvstest_tests.cpp)
