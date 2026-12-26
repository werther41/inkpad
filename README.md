# inkpad

Personal firmware for the Waveshare ESP32-S3-ePaper-3.97. The plan and decisions are in
[docs/plan.md](docs/plan.md).

**Now: step 5**, books ([docs/books.md](docs/books.md)), on top of voice notes ([docs/voice.md](docs/voice.md)), notes and todos ([docs/notes.md](docs/notes.md)), the Muse connection test
([docs/muse.md](docs/muse.md)) and step 1: screen, buttons, SD card,
Wi-Fi setup, sleep, power off, and a stability test.

## Build and test

    . ~/esp/esp-idf-v6/export.sh        # ESP-IDF 6.0.3
    idf.py build

    # App logic on the Mac, with memory checks. Also draws every screen.
    cmake -S test/host -B build-host -G Ninja && ninja -C build-host && ctest --test-dir build-host -j5
    python3 tools/contact_sheet.py build-host build-host/sheet.png

## Layout

| Folder | What |
|---|---|
| `components/core` | Screens, text, button timing, test rules. No hardware, runs on the Mac. |
| `components/board` | Drivers: screen, power chip, clock, SD card, sound. |
| `components/notes` | Notes list, todos, sync. No hardware. |
| `components/books` | EPUB and Markdown books, the list of books. No hardware. |
| `components/voice` | Recordings list, Gemini request and answer, upload. No hardware. |
| `components/muse` | Messages to and from Muse. No hardware. |
| `components/noise_core`, `secure_random`, `mg_link_setup`, `cjson` | Copied libraries, see docs/muse.md. |
| `main` | Wi-Fi, background work, screen test, Muse, setup page, settings, crash reports, stability test, main loop. |
| `tools` | Font and mockup generators, serial logger. |

## On the SD card

`inkpad/logs/events.log` (starts, sleeps, battery), `stability.csv` (one line per test round) and
`crash-N.txt` / `crash-N.elf` (crash reports). Decode a crash with the matching build:

    idf.py coredump-info -c crash-1.elf

inkpad never formats the card.

## Credits

Atkinson Hyperlegible Next, Braille Institute, SIL OFL 1.1 (`assets/fonts/OFL.txt`).
Screen commands follow the Muse gadget SDK's `epd_ssd1677.c`, MIT, (c) 2026 JoJang2u and limengdu.
Muse encryption and pairing libraries: Muse Gadget SDK, (c) Meta Platforms, Apache-2.0. cJSON, MIT.
