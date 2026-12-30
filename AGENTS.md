# inkpad, for AI agents

Firmware (C++, ESP-IDF 6.0.3) and a printable case for the Waveshare ESP32-S3-ePaper-3.97: 480 x 800 e-paper in portrait, 16 MB flash,
8 MB PSRAM, SD card, microphone, speaker, five buttons. `README.md` has the overview, `docs/plan.md` the decisions and why.

## Which guide to use

- Another board, sync service, assistant, or set of features: `.claude/skills/adapt-inkpad/SKILL.md`
- A new or changed case: `.claude/skills/design-case/SKILL.md`

Ask the person what hardware they have and what they want before changing code. Don't assume they use Obsidian, Fast Note Sync, Gemini or Muse.

## Build and test

    cmake -S test/host -B build-host -G Ninja && ninja -C build-host && ctest --test-dir build-host -j5
    python3 tools/contact_sheet.py build-host build-host/sheet.png
    idf.py build

Run the host tests after every change to `components/`. After a change to a screen, also look at `sheet.png`.
A passing build doesn't show that something works on the device. Say which parts only the person can check there.

## Rules

- `components/core`, `notes`, `books`, `voice` and `muse` contain no hardware or network calls. These go behind an interface, in `components/board` or `main`.
- The main task only handles buttons and the screen. It never waits for the card or the network.
- The screen is used from one task. A quick update needs a full one before it since power-on or sleep.
- Files are written under another name, then renamed, so a power cut leaves the old or the new one.
- Never save an existing note as a whole; replace single lines. `docs/notes.md` says why.
- Never format the SD card. Never log tokens, passwords or note text.
- Keep internal memory free: Wi-Fi, Bluetooth and TLS need it. Large buffers belong in PSRAM.
- `noise_core`, `secure_random`, `mg_link_setup` and `cjson` are copied from elsewhere. Don't edit them.
- Never commit Wi-Fi details, tokens, crash reports or logs.

Flashing replaces what is on the board. Ask first, and offer to back up its factory firmware (`esptool read-flash`).
