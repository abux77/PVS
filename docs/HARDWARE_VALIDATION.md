# Hardware acceptance checks

Compilation and host tests cannot validate audio continuity, electrical matrix
behavior, USB enumeration, or flash timing on the instrument. Record the board,
firmware build, and result when running these checks. They require a USB cable;
a debug probe is not required. The `pvstest/` desktop utility automates keypad,
potentiometer, OLED mirror, USB MIDI, and UF2 flashing checks against stock
firmware.

## Flash and serial

1. Copy the board's `pvs.uf2` to its BOOTSEL drive. Use the RP2040 build for Pico
   and the RP2350 build for Pico 2.
2. Open the USB serial port and request `status`. Check the board, clock, pins,
   storage state, bank, all four voice values, sample rate, bit depth, and delay
   parameters.
3. On factory data, startup state is bank 3, preset 1: speed 72, pitch 96, mouth
   128, throat 128, rate 22050 Hz, depth 8, delay off. A previously edited volume
   should retain its own startup state across a firmware update.

## Speech and controls

The default audio backend is hardware PWM/DMA. Verify `status` reports
`PWM slice0` and a DMA timer, then repeat a long phrase with unchanged settings.
Test live sample rate, all bit depths, low-pass self-oscillating delay, short
words, long phrases, and cancellation. Check midpoint idle and GP0 carrier
through the existing low-pass filter. Audio remains on core 0.

The optional PIO backend (`PVS_AUDIO_PIO=ON`) retains `Audio FIFO underruns`.
Hardware PWM has no TX FIFO, so that diagnostic does not apply. `restarts`
counts software buffer resumes and is not a measured audio-gap count.
DMA completion handoff has one sample period of timing budget instead of
PIO FIFO buffering; hardware testing must confirm continuity at 88200 Hz.

1. Speak both `S:` and `P:` phrases. Compare output against the golden C
   renderer fixtures (`tests/sam_c_renderer_golden.json`).
2. Verify speed and pitch independently in Voice mode (`A`). After a mode change
   or preset recall, each pot must wait for movement equivalent to 800 counts on
   a 16-bit ADC (check live pickup via `pots` serial command or `pvstest`).
3. Tap `A`: LED pair 7/8 white; cycles Voice pages (`VOICE`) between
   Speed/Pitch and Mouth/Throat.
4. Tap `B`: LED pair 1/2 blue; pot 1 controls 88200–8000 Hz (reversed direction)
   with 22050 near the midpoint and 50 Hz steps; pot 2 controls bit depth (1–8).
   Change rate during a long word and check continuity. Tap `B` again to return
   to the previous mode and confirm rate and bit depth persist.
5. Tap `*`: LED pair 1/2 purple; pot 1 controls Delay Time (0–1000 ms, 0 = off),
   pot 2 controls Low-Pass Feedback (0–120%, self-oscillating above 100%).
   Tap `#`: LED pair 1/2 cyan; pot 1 controls Delay Mix (0–100%), pot 2 controls
   Delay Bit Depth (1–8 bit). Confirm live delay modulation during playback and
   delay tails, and confirm toggling `*` or `#` returns to the previous mode
   while delay settings persist.
6. Select `A`, `B`, `*`, `#`, `C`, and `D` in turn: each replaces the previous
   mode on key release (when no chord occurs) and only its LED pair lights.
   Specifically check switching between `C` and `B` restores rate/bit-depth
   controls with fresh pot pickup.
7. Speak a phrase, tap `C` (LED pair 5/6 red), and play keys `1`–`9`, `0`. All 10
   notes must replay that last phrase from `C` through `A`. Repeat notes out of
   order to check that pitch derives from the base value without accumulating
   error.
8. Move pots between words in a long phrase. Voice changes apply at word
   boundaries, while sample-rate and delay changes apply live during playback.

## Matrix and LEDs

1. Verify all physical buttons against this reference layout:

   ```text
    1   2   3   A
    4   5   6   B
    7   8   9   C
    *   0   #   D
   ```

2. Check rapid taps, held keys, same-row modifier combinations, and releases
   during speech. Each action should produce one debounced event. Inactive
   columns must remain high impedance.
3. For Pico 2, reproduce the hardware's external 10 kΩ pull-ups from GP10–GP13
   to 3V3. Verify the electrical behavior on the actual board revision.
4. Verify LED pairs: Sample blue / Delay purple / Delay FX cyan (1–2), Bank
   green (3–4), Chromatic red (5–6), and Voice white (7–8).

## Banks, presets and locks

1. Tap `D` to enter Bank Mode (OLED shows compact 6-row phrase list for the
   current bank). Press each key `1`–`9`, `0` to load banks 1–10 while staying
   in Bank Mode; scroll vertically with pot 2 and pan long phrases with pot 1;
   tap `D` again to return to the previous mode. Power cycle and check bank
   persistence.
2. Hold `D` + short press a phrase key (`1`–`9`, `0`): recall its preset, hear
   "Preset loaded," wait for pot movement, and release `D` without toggling Bank
   Mode. Power cycle to verify recall.
3. Hold `D` + hold a phrase key for at least two seconds: store its preset, hear
   "Preset stored," and release without recalling or toggling Bank Mode. Recall
   and inspect all ten stored values (Speed, Pitch, Mouth, Throat, Sample Rate,
   Bit Depth, Delay Time, Delay Feedback, Delay Mix, Delay Bits).
4. Hold `A`/`B`/`C`/`*`/`#` with a phrase key (`1`–`9`, `0`), then release the
   phrase key to store Voice (all 4: Speed/Pitch/Mouth/Throat), Sample,
   Speed/Pitch, Delay, or Delay FX locks respectively without changing modes.
   Hold the phrase key for two seconds instead to clear only that group.
5. Combine all five lock groups on a phrase. Pots must not override its locked
   parameters. An unlocked phrase must still use the global voice/delay. Verify
   persistence, per-bank isolation, and chromatic playback of a locked phrase.
6. Hold `D` and press `B` to clear every lock in the current bank immediately.

## USB editing and persistence

1. Send `edit` over serial while idle. Confirm the `PVS` disk becomes available
   and synth buttons are suspended while the host owns it.
2. Edit a phrase, a preset, a lock, and startup state using a plain-text editor.
   Eject the disk using the operating system; wait for serial remount/reload
   output. Speak the changed phrase and power cycle to verify persistence.
3. Try CRLF files, comments, empty files, and malformed/out-of-range records.
   Check diagnostics and ensure malformed input does not crash or corrupt RAM.
4. Enter edit mode during speech: the request must wait until audio has stopped.
   Firmware must never access mounted files while the host has ownership.
5. Unplug/reconnect while in edit mode and exercise normal host eject. Keep a
   backup before deliberately interrupting a host write: FAT is not journaled,
   and unplugging during a write can corrupt the volume.
6. After updating firmware, confirm existing user files remain intact. Factory
   defaults must only be installed on erased storage, never over a damaged or
   unrecognized existing volume.

## Sustained operation

Run long phonetic and text phrases at both rate extremes, slow speech settings,
and self-oscillating delay while moving pots and tapping buttons. Check audio
for gaps and USB for disconnects. Repeat on each MCU before describing the port
as hardware validated. A successful Pico 2 build alone does not establish parity.

## Cache, retrigger and button-driven USB edit

1. Play the same phrase twice unchanged. Check cache hits increase on the
   second play, with the same sound and timing. Change speed/pitch/mouth/throat
   and confirm affected words render again. Check sample rate, bit depth, and
   delay still apply to cached audio, including live changes.
2. Repress the same phrase button during a word and during a punctuation pause.
   It must restart once, immediately after stopping the old playback. Repeat
   during first-time rendering and cached playback. Other buttons stay queued.
3. Try a phrase too long for the reservation: speech must complete by streaming.
4. Press `A+D` in either order, idle and during speech. Release both, edit,
   save, and eject. Confirm speech stops before mounting and neither mode toggles.

## OLED

Power-cycle and check that the complete PVS logo stays visible for three seconds,
then changes to the current mode. Check orientation (rotated 180 degrees for the
current PCB mounting) and confirm buttons/audio still respond during the splash.

1. With 3.3 V power and OLED connected on any supported pinout (`SDA GP15 / SCL GP14` v2.0 PCB, `SDA GP14 / SCL GP15` v2.1 PCB, or `SDA GP16 / SCL GP17` prototype), reboot and check `status` reports
   OLED online at `0x3C` or `0x3D` with the expected pins and readable orientation. Confirm the full 128×64
   area and that the Audiowide font and three-line mode/pot layout fit cleanly,
   especially `CHROMATIC`, `DELAY FX`, `88200 HZ`, and `THROAT 255`.
2. Select every mode (`VOICE`, `SAMPLE`, `DELAY`, `DELAY FX`, `CHROMATIC`, Bank),
   bank, and preset; check headings and settings. Play text and phonetic phrases,
   move pots, retrigger, and verify the screen keeps up without audio crackles.
3. Play a phrase with an active lock in each locked mode (`VOICE`, `SAMPLE`,
   `DELAY`, `DELAY FX`, `CHROMATIC`): confirm the top title bar inverts to black
   text on a white 20 px bar in the same full-size Audiowide font with the
   padlock icon on the far right (`CHROMATIC` clears the padlock cleanly),
   displays the locked values during playback, and returns to unlocked display
   afterward.
4. Enter `A+D` USB edit and verify `USB EDIT / SAVE FILES / EJECT FILES` stay in
   that order; eject and verify the normal UI returns. Check that speech remains
   correct with OLED unplugged at boot and that a bus fault disables display
   updates without hanging audio.
5. Without playing a phrase, move both knobs in Voice, Sample, Delay, Delay FX,
   and Chromatic modes. Check the display and next spoken phrase use the new
   values after pickup; changing modes must not cause a value jump.
6. Bank loads, lock saves, and preset loads/stores should show full-screen
   inverted notices for 1.5 seconds (loaded) or 3 seconds (stored/locked), then
   return to the mode/pot screen without pausing audio.

## USB MIDI

1. Check PVS enumerates as CDC serial + mass storage + MIDI, with a `PVS MIDI`
   input/output pair in the host's MIDI tools. Serial `status`/`params`/`pots`
   and the companion/pvstest virtual or physical OLED must still work.
2. Route channel-1 CC 20–29, values 0 and 127. Verify Speed 1/255, Pitch 0/255,
   Mouth 0/255, Throat 0/255, Rate 8000/88200, Bits 1/8, Delay Time 0/1000 ms,
   Delay Feedback 0/120%, Delay Mix 0/100%, and Delay Bits 1/8 in `params` and
   the companion controls. Check interior values and other-channel/unsupported-CC
   filtering.
3. Pick up a hardware knob, send its CC, and leave it stationary: the MIDI value
   must persist. Move by the pickup threshold to recover hardware control.
4. Send channel-1 notes 36–45 and check the ten bank keys (`1`–`9`, `0`) in
   order. Verify phonetic phrases, new-note interruption, and same-note
   retriggering. Note Off, velocity-zero Note On, and notes outside 36–45 must
   not trigger speech.
5. Check notes trigger bank phrases in Chromatic and Bank modes without changing
   presets/banks. Phrase locks retain priority during playback while MIDI
   updates the base values. Try CCs during speech and a dense note/CC burst;
   listen for audio faults and check physical BOOTSEL/edit chords still work.
6. In USB edit mode, notes/CCs must not play or modify voice state; eject, then
   verify MIDI works again. Retain user files across firmware updates.

## Companion phrase grid & `pvstest`

1. Connect the web companion and check that the bank label, ten key labels
   (`1`–`9`, `0`), loaded text/phonemes, and five lock groups match the
   hardware's current files. Unassigned slots must be disabled.
2. Click a phrase, retrigger it, and choose another during playback. Check the
   active-key highlight and verify no preset/bank change occurs in any mode.
3. Change bank and store/clear locks on the hardware while the page is open.
   Check that the grid refreshes to one coherent bank, including long phrases.
4. Switch each hardware mode and check the toolbar mode readout. During USB
   editing or a pending firmware reboot, disable all phrase triggers.
5. Connect `pvstest` and verify all 16 keypad keys, full-travel sweep of both
   pots across modes (including Bank and Chromatic via `pots` ADC telemetry),
   live OLED mirror, and automated ALSA USB MIDI check.
