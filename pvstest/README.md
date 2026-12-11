# pvstest

![PVS Hardware Test](screenshot.png)

Hardware test utility for the PVS (Portable Voice Synthesizer). Connects to a
PVS running stock firmware over USB serial and ALSA USB MIDI to verify:

- All 16 pushbuttons on the 4×4 keypad matrix (`1–9`, `*`, `0`, `#`, `A–D`)
- Both potentiometers (`GP26` / `GP27`) with live position and full-travel sweep tracking
- OLED presence (`SSD1306` on I2C `GP15` / `GP14`), error counters, and live 128×64 display mirror
- USB MIDI port detection, automated Channel 1 CC round-trip verification, and Note On triggering
- One-key firmware flashing (`.uf2`) for both running PVS units (automatic `bootsel` reboot, board-family check, copy, and build verification) and blank/BOOTSEL Picos (`RPI-RP2` / `RP2350`), with automatic GitHub Release fetching and local caching for both Pico and Pico 2

## Build, test, and install

```sh
./bin/build
./bin/test
./bin/install
```

## Keyboard shortcuts

| Key | Action |
|---|---|
| `Space` | Run automated OLED and USB MIDI checks |
| `F` | Flash selected UF2 firmware to connected PVS or BOOTSEL Pico |
| `U` | Fetch latest firmware release from GitHub (`abux77/PVS` `latest`) |
| `O` | Choose a firmware `.uf2` file |
| `M` | Run USB MIDI CC round-trip test |
| `N` | Send USB MIDI Note 36 (C2 → triggers Phrase 1) |
| `R` | Reset all hardware test results |
| `C` | Reconnect USB serial and MIDI ports |
| `L` | Toggle serial log drawer |
| `?` | Show or hide keyboard shortcuts overlay |
| `Q` | Quit |
