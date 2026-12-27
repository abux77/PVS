# 0012. Full-Size Inverted OLED Mode Title Banner with Far-Right Lock Icon

- **Status:** accepted
- **Date:** 2026-12-26
- **Commits:** *(pending commit)*
- **Supersedes:** OLED lock banner styling in [ADR-0010](0010-unified-parameter-locks-and-release-mode-switching.md)

## Context and Problem Statement

When a phrase with an active parameter lock played in the corresponding mode, `oled_show_locked()` previously replaced the full-size Audiowide mode title with a 13 px inverted strip rendered in the compact 5×7 font (`<MODE>` + padlock + `LOCKED`). That abrupt switch to small text broke visual continuity with the normal mode screen and felt cramped compared to the standard three-line Audiowide layout.

## Decision Drivers

- Preserve the exact same Audiowide title font size, weight, and vertical position (`y = 2`, cap rows `4..15`) between unlocked (`oled_show`) and locked (`oled_show_locked`) screens so the title never jumps or shrinks when a lock activates.
- Communicate lock status immediately at a glance via a white inverted header bar with black title text and a compact padlock icon on the far right (`x = 118..124`).
- Accommodate all five mode titles (`VOICE`, `SAMPLE`, `DELAY`, `DELAY FX`, and the 109 px wide `CHROMATIC`) without clipping letters or colliding with the lock icon.
- Keep `oled.c` bounded, nonblocking, and free of dynamic allocation.

## Considered Options

- Full-size inverted 20 px top banner (`y = 0..19`) with the standard Audiowide title at `y = 2` (centered when room permits, nudged left only if needed for wide titles like `CHROMATIC`) and the 7×9 padlock icon at the far right (`x = 118..124, y = 5..13`)
- Keep the 13 px small-font inverted bar (`<MODE>` + padlock + `LOCKED`)
- Invert the entire 128×64 OLED (`0xA7`) while a locked phrase is active

## Decision Outcome

Chosen option: **Full-size inverted 20 px top banner (`y = 0..19`) with the standard Audiowide title at `y = 2` and the 7×9 padlock icon at the far right (`x = 118..124, y = 5..13`)**, because it keeps the mode header visually identical in size and alignment to the unlocked screen while making active parameter locks unmistakable.

Key implementation details (`src/oled.c`, `tests/test_oled.py`):
- **Symmetric 20 px header bar (`y = 0..19`):** Fills SSD1306 pages 0 and 1 (`0xff`) and the lower 4 bits of page 2 (`0x0f`), giving symmetric 4 px white padding above (`y = 0..3`) and below (`y = 16..19`) the 12 px Audiowide capitals while preserving a 6 px black gap above the middle parameter row (`y = 26`).
- **Shared title rendering (`draw_line_at`):** Draws the mode title in black (`on = false`) at `y = 2`. `VOICE`, `SAMPLE`, `DELAY`, and `DELAY FX` stay at the exact same centered `x` as `oled_show()`; wider titles (`CHROMATIC`, 109 px) shift left just enough to maintain ≥3 px clearance before `lock_x = 118`, and drawing clips at `lock_x - 2` so even oversized strings never overwrite the padlock.
- **Far-right lock icon:** Reuses the 7×9 padlock bitmap (`draw_lock_icon(118, 5, false)`) optically centered in the 20 px banner without needing the redundant `LOCKED` text.

### Consequences

- Good, because toggling between locked and unlocked playback keeps the exact same Audiowide typography and layout with zero vertical shift.
- Good, because removing the redundant small `LOCKED` text leaves the header cleaner and more legible from playing distance.
- Good, because `CHROMATIC` and arbitrary long titles are cleanly protected from overlapping the padlock icon.
- Neutral / follow-up: The inverted banner touches 3 SSD1306 pages (24 chunks) instead of 2 (16 chunks) on transition, well within the existing nonblocking chunked I2C transfer budget.

## Pros and Cons of the Options

### Full-size inverted 20 px banner + far-right 7×9 padlock

| Pros | Cons |
| --- | --- |
| Exact same Audiowide font size and look as normal mode screens | Slightly taller header bar (20 px vs 13 px), updating one extra SSD1306 page on lock transition |
| Zero vertical jump for `VOICE`, `SAMPLE`, `DELAY`, `DELAY FX` | Wide `CHROMATIC` title shifts 3 px left to keep clean clearance before the padlock |
| Immediately legible at distance without small-font clutter | — |

### 13 px small-font `<MODE>` + padlock + `LOCKED` bar

| Pros | Cons |
| --- | --- |
| Explicit word `LOCKED` shown on screen | Small 5×7 font looks mismatched and cramped compared to the Audiowide UI |
| Slightly fewer changed I2C chunks | Title shrinks and jumps vertically whenever a locked phrase plays |

### Whole-screen hardware inversion (`0xA7`)

| Pros | Cons |
| --- | --- |
| Single 2-byte I2C command | Visually collides with `oled_notice()` confirmations (`PARAMETER / LOCKED`, `PRESET / STORED`) |
| Zero framebuffer redraw | Too bright/jarring during rapid rhythmic phrase triggering |

## More Information

- [src/oled.c](../../src/oled.c)
- [tests/test_oled.py](../../tests/test_oled.py)
- [README.md](../../README.md)
- [docs/pvs-user-guide/index.html](../pvs-user-guide/index.html)
- Supersedes banner styling in [ADR-0010](0010-unified-parameter-locks-and-release-mode-switching.md)
