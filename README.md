# inkpad

A pocket e-paper notepad: today's todos, your notes, voice notes, books, and an AI assistant you talk to.
Open firmware and a 3D-printable case for the Waveshare ESP32-S3-ePaper-3.97.

<p>
<img src="docs/photos/inkpad.jpg" width="49%" alt="inkpad in a yellow and grey printed case, showing the home screen">
<img src="docs/photos/in-hand.jpg" width="49%" alt="inkpad held in one hand">
</p>

This is a personal project, shared as it is, without warranty. It fits my board, my note sync and my taste.
Yours will differ, so it also comes with [instructions for your AI agent](#make-it-yours) to change it.

## What it's for

inkpad is designed to be distraction-free. It does a few things you'd otherwise pick up your phone for, without notifications, a feed or a browser.
After a few minutes it goes to standby and shows only the date, the battery and the last sync.

- **See what's next.** Your next three todos are on the first screen. Tick them off, and your Obsidian file is updated.
- **Catch a thought.** Hold a button, talk, let go. AI turns it into a clean note in your vault, or into separate todos. Without Wi-Fi it waits on the card.
- **Ask an AI agent, and only when you want to.** Hold the button, ask Muse, read the answer. Muse can't interrupt you here.
- **Read.** A book, or a note you saved for later.

### Let your agent do the filing

Your notes are ordinary files in Obsidian, so an agent that can reach your vault can work on them while inkpad stays a quiet place to read the result:

- **Tidy up:** sort voice notes from `Inbox` into folders, or clean up and reorder the todo file.
- **Send you something to read:** have Muse write a short read, such as a morning briefing or a summary of a long article, into a `reading` folder
  that inkpad syncs.
  It appears under Notes at the next sync: when you wake inkpad, every 15 minutes while it's awake, or with Sync now.

You set this up between your agent and your vault, not on inkpad: [how I did it with Muse](docs/notes.md#letting-muse-work-on-the-same-notes). The Muse screen on inkpad only sends what you say, and never your notes.

## Screens

| Home | Todos | After recording |
|:---:|:---:|:---:|
| <img src="docs/screens/home.png" width="240" alt="Home: date, next todos and the menu"> | <img src="docs/screens/todos.png" width="240" alt="Todo list with one item ticked"> | <img src="docs/screens/recorded.png" width="240" alt="Choices after recording: Note, Todo, Send to Muse, Discard"> |
| **Muse** | **Note** | **Book** |
| <img src="docs/screens/muse.png" width="240" alt="A question to Muse and its answer"> | <img src="docs/screens/note.png" width="240" alt="A note with headings, a list and checkboxes"> | <img src="docs/screens/reading.png" width="240" alt="A page of Walden"> |

## What it does

| | |
|---|---|
| **Todos and notes** | Read-only copies of your Obsidian notes, and one todo file you can tick on the device |
| **Voice notes** | Hold a button and talk. Gemini turns it into a note or todos |
| **Books** | EPUB and Markdown, added from a browser on your Wi-Fi |
| **Muse** | Hold the button, ask, and read the answer |

Reading books and recording audio need no account. Notes, transcription and Muse are optional, and each uses **your own** account.

## What you need

- [Waveshare ESP32-S3-ePaper-3.97](https://docs.waveshare.com/ESP32-S3-ePaper-3.97). Other boards and screen sizes need changes.
- A microSD card formatted as FAT32, and 2.4 GHz Wi-Fi.
- For the case: a 3D printer, 4 M2.5 x 5 mm screws, and the battery and speaker from Waveshare's kit. The board is
  sold with or without the battery, so check before ordering. See [case/](case/README.md).

| Optional service | Used for | Can be replaced? |
|---|---|---|
| [Fast Note Sync](https://github.com/haierkeys/fast-note-sync-service) server, with its Obsidian plugin | Notes and todos | Yes |
| Gemini API key | Turning recordings into text | Yes |
| [Muse gadget](https://github.com/meta/muse-gadget-sdk) token | The assistant. Read Meta's gadget terms first | Yes |

## Install

**Without building:** download the firmware from this repo's Releases and follow the instructions there ([same text](docs/install.html)).
It installs from Chrome or Edge. It erases the board's current firmware and settings.

**From source,** with ESP-IDF 6.0.3:

    . ~/esp/esp-idf-v6/export.sh        # wherever your ESP-IDF is
    idf.py build
    idf.py -p PORT flash

Then on the device: Setup, Set up Wi-Fi.

Passwords and tokens are kept in the board's flash and are **not encrypted**. Crash reports on the SD card can contain them too,
so never attach one to a public issue.

## Make it yours

Open this repo in an AI coding agent and describe what you have and want. [AGENTS.md](AGENTS.md) explains the project to any agent.
Two skills do the longer jobs. Claude Code finds them by itself; with other agents, say "read" and the file's path.

| You want | Skill | Example |
|---|---|---|
| Another board, note sync, assistant, or fewer features | [adapt-inkpad](.claude/skills/adapt-inkpad/SKILL.md) | "Use the adapt-inkpad skill. I have a LilyGo T5 and my notes are in a Git repo. I don't need Muse." |
| Another case style, battery or board | [design-case](.claude/skills/design-case/SKILL.md) | "Use the design-case skill. I want a slim aluminium look, and here is the drawing of my board." |

You can also only borrow the idea: point your agent at this repo and ask it to plan a similar project for your hardware.

## How the code is laid out

Everything that isn't hardware runs and is tested on a computer.

| Folder | What |
|---|---|
| `components/core` | Screens, text, button timing, test rules. No hardware. |
| `components/board` | Drivers: screen, power chip, clock, SD card, sound, temperature. |
| `components/notes` | Notes list, todos, sync. No hardware. |
| `components/books` | EPUB and Markdown books. No hardware. |
| `components/voice` | Recordings, Gemini request and answer, upload. No hardware. |
| `components/muse` | Messages to and from Muse. No hardware. |
| `components/noise_core`, `secure_random`, `mg_link_setup`, `cjson` | Copied libraries, see [docs/muse.md](docs/muse.md). |
| `main` | Wi-Fi, background work, Muse connection, setup page, settings, main loop. |
| `case` | The 3D-printable case. |
| `tools` | Font and mockup generators, serial logger. |

Test without a board (needs CMake, Ninja, and Python with Pillow for the picture):

    cmake -S test/host -B build-host -G Ninja && ninja -C build-host && ctest --test-dir build-host -j5
    python3 tools/contact_sheet.py build-host build-host/sheet.png    # every screen in one picture

More: [plan and decisions](docs/plan.md), [notes](docs/notes.md), [voice](docs/voice.md), [books](docs/books.md), [Muse](docs/muse.md), [temperature](docs/climate.md).

inkpad never formats the SD card. Crash reports go to `inkpad/logs` on the card; decode one with the matching build:
`idf.py coredump-info -c crash-1.elf`.

## License and credits

- Code: [MIT](LICENSE). Case: [CC BY 4.0](case/LICENSE.md). Copied parts keep their own licenses: [THIRD_PARTY_LICENSES.txt](THIRD_PARTY_LICENSES.txt).
- Font: Atkinson Hyperlegible Next, Braille Institute, SIL OFL 1.1.
- Screen commands follow the Muse gadget SDK's `epd_ssd1677.c`, MIT, (c) 2026 JoJang2u and limengdu.
- Muse encryption and pairing: Muse Gadget SDK, (c) Meta Platforms, Apache-2.0. cJSON, MIT.

Not affiliated with Waveshare, Meta, Google or Obsidian.
