---
name: adapt-inkpad
description: Adapt the inkpad e-paper firmware to other hardware or services. Use when someone wants to run inkpad on a different board or screen, replace Fast Note Sync, Gemini or Muse, remove or add features, or build a similar e-paper device of their own.
---

# Adapt inkpad

## 1. Ask first

Ask only what the person hasn't said, a few questions at a time:

1. **Hardware:** exact board name and a link to its schematic or wiki. Screen size and driver chip, flash and PSRAM, buttons, microphone, speaker, SD card, battery.
2. **Use:** what should it show when picked up? Which of todos, notes, voice notes, books and assistant do they want?
3. **Notes:** where do they live now, and must the device write back or only read?
4. **Speech and assistant:** which service, if any? Do they accept audio going to a cloud?
5. **Case:** none, the one in `case/`, or a new one? For a new one, use the `design-case` skill.

Then say what fits, what must be replaced, and what can't work on their hardware. Agree on a short plan before writing code.

## 2. Decide: adapt or start again

- **Same board:** keep everything and change services or screens.
- **Another ESP32-S3 board with PSRAM and a black-and-white e-paper screen:** port `components/board`.
- **No PSRAM, no ESP32, or a very different screen:** don't port. Use `docs/plan.md` as an example of the decisions to make, reuse
  the hardware-free components, and plan a new project.

## 3. Where to change what

| Change | Where |
|---|---|
| Pins | `components/board/include/board/pins.h` |
| Screen, power chip, clock, sound, SD card, sensor | One file each in `components/board`, behind `board.h`. Keep the function names; replace what is inside. |
| Flash and PSRAM | `sdkconfig.defaults`, `partitions.csv` |
| Screen size | `components/core/include/core/canvas.h`, then every screen in `core/app.cpp`. Layouts are made for 480 x 800. |
| Fonts, other alphabets | `tools/make_fonts.py`. Only Latin letters are included now. |
| Buttons | `core/buttons`, and what they do in `core/app.cpp` |
| Note sync | `components/notes`: `sync.cpp` and `server.cpp` speak to Fast Note Sync through `Api`. `voice/recordings.cpp` uses the same `Api` to save notes and todos. |
| Speech to text | `components/voice/transcribe.cpp` builds the request and reads the answer; `main/voice.cpp` sends it |
| Assistant | `components/muse` (messages), `main/muse_*.cpp` (pairing, connection, chat) |
| Settings page | `main/portal.cpp`, `main/settings.cpp`, `NotesSettings` in `main/services.h` |

If a part is missing on their board, make its functions in `board.h` report failure, and hide the screens that need it.

### Another note sync

It must be able to list notes with something that changes when they do, read one, and, for ticking todos, change one line **only if it is still the same**.
If the service can't do the last, make todos read-only or explain the risk of overwriting newer edits. Options to discuss: WebDAV, a Git host's API,
a small server of their own, or plain files copied to the SD card. Keep `Library`, `Files` and `Host`, and write a new `sync()` beside the old one.

### Another assistant

Most others need only an HTTPS request with audio or text, so Bluetooth pairing and the `noise_core`, `secure_random` and `mg_link_setup` components can go.
Then also remove the `CONFIG_BT_*` lines, which frees memory. Keep the `Chat` and screen parts.

## 4. Order of work

1. Build the unchanged project and run the host tests.
2. On a new board, bring up one part at a time: screen, buttons, SD card, power, Wi-Fi, sound. Test each on the device before the next.
   Check pins against the schematic, not against another project.
3. Replace services one by one. Write host tests with invented replies first, including lost connections and half answers.
4. Look at every screen in the contact sheet.
5. Give the person a short list to try on the device: buttons, sleep and wake, power off, no Wi-Fi, card removed.
6. Run the stability test (Setup, Tests and checks) for some hours before everyday use.

## Traps found the hard way

- With Wi-Fi, Bluetooth and TLS together, free internal memory fell to 10 KB until large buffers were moved to PSRAM.
- E-paper is slow: about 0.6 s for a quick update and 2.2 s for a full one here. Don't show anything that changes every second.
- The device warms its own temperature sensor (`docs/climate.md`).
- A server that answers "HTTP 200" may still report an error in the body. Fast Note Sync always does.
- Sleep drops the USB connection. That isn't a crash.
