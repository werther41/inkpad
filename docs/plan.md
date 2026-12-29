# inkpad: plan

Personal firmware for the Waveshare ESP32-S3-ePaper-3.97. Agreed 2026-12-26.
Screen designs: [mockups/all-screens.png](mockups/all-screens.png).

## What it does

Main job: today's todos and notes at a glance. Then voice notes, books and Muse.

| Area | Decision |
|---|---|
| Base | C++ on ESP-IDF 6.0.3 (required by the Muse SDK). Portrait, English with accented letters. App logic is separate from hardware and tested on the Mac. |
| Font | Atkinson Hyperlegible Next (SIL OFL), converted to 1-bit bitmaps. Default reading size: Medium (30 px), chosen on the device. |
| Home | Date, temperature and humidity; Todos with the next three below it, then Notes, Muse, Books, Recordings, Setup (order since 0.7.0). |
| Notes | Read-only copies of chosen folders on the SD card. Recent three first, then folders. No images at first. Pages, not scrolling. Checkboxes in ordinary notes cannot be ticked. |
| Todos | One todo file; its path is a setting. File order, headings kept, done items hidden after the next sync. New items go at the end. |
| Voice | Hold BOOT, up to 5 minutes. Audio is saved first, then Note / Todo / Send to Muse / Discard. No choice in 30 seconds means Note. Gemini tidies speech without summarizing, titles notes, and splits separate todos. |
| Recordings | Notes go to `Inbox`. Audio is deleted 30 days later, never before it is transcribed and uploaded. Waiting items are sent when awake with Wi-Fi. |
| Books | EPUB and Markdown from the SD card. Text only, font size, chapters, saved position. |
| Muse | Separate screen. Hold BOOT to talk, text replies, no automatic access to notes. |
| Sync | On wake, after changes, and on request. |
| Sleep | After 5 minutes idle, 15 while reading. Standby shows date, battery and last sync. Only PWR wakes it, back to the same place. |
| Sound | Start and stop beeps (can be turned off), and playback the user asks for. |
| Setup | Temporary web page on the device's own Wi-Fi. Secrets live in internal flash, not on the SD card. |
| Updates | USB. Two app slots are reserved so wireless updates can come later. |
| Privacy | No PIN or encryption. If the device is lost, revoke its sync token. |

## Buttons

| Button | Action |
|---|---|
| Up / Down | Move, or turn the page. Lists go round; held down, it stops at the end |
| Middle press / hold | Select / back |
| BOOT hold | Record (on the Muse screen: talk to Muse). 0.3 s, but 0.6 s while reading a book |
| BOOT press | In a book: next page |
| PWR press | Sleep or wake |
| PWR hold 1 s | Quick actions: Home, Sync now, Ask Muse, Power off |
| PWR hold 6 s | Forced power off by the power chip |
| PWR hold while off | Power on |

## Build order

1. **Basic app and stability test** (0.1.0. Test 2026-12-26: 473 rounds, 7 h 38 min, 45 planned sleeps, no errors, crashes or power losses.
   The Mac lost the USB connection at one planned sleep, 02:19:58, until the cable was replugged; inkpad kept running. Cause unknown.)
2. Muse connection test: does it fit in memory? (0.2.0, installed 2026-12-26; paired and message answered in 8 s and 4 s with the real app and service.
   Free internal memory fell from 197 KB to 10 KB meanwhile; fixed, now never below 149 KB. Open: code 502 after a pause. See muse.md.)
3. Notes and todos (works on the device with the user's server, 2026-12-26. The hour-long screen test passed on 0.4.0: 5,000 presses, stuck 0, 69 syncs. See notes.md.)
4. Voice notes (0.4.0, works on the device: recording, playback, Gemini, saving to Inbox, 2026-12-26. See voice.md.)
5. Books (0.5.0, works on the device, 2026-12-26. 0.5.1 passed the hour-long screen test: 5,000 presses, stuck 0, 78 syncs, 144 book openings. See books.md.)
6. Full Muse chat (0.6.2 installed 2026-12-26; talking, the device list and the battery question work with the real service (seen on 0.6.0 and 0.6.1).
   0.6.2 passed the hour-long screen test: 5,000 presses, slowest 2.9 s, stuck 0, 71 syncs, no errors.
   After a pause the Muse app has to be opened to wake Muse; 0.6.2 then connects by itself (seen 2026-12-26 20:01:24).
   0.6.3 installed 2026-12-26 21:09: quieter microphone, asks Muse's service to wake it. Open: level of a new recording, the service's answer.)
7. Everyday use: see [next.md](next.md). (0.7.0, getting around: installed 2026-12-29 12:47; starts and syncs; the user tried the buttons: all good. Open: the hour-long screen test.
   0.8.0, Send to Muse and temperature: installed 2026-12-29 13:01; starts, syncs, and the sensor answers (23.3 °C, 56%).
   Open: Send to Muse with the real services, the hour-long screen test. The temperature reads up to 6 °C too high.
   0.8.1, stores sensor readings to work out the correction: installed 2026-12-29 13:28; starts, syncs, and writes
   its readings to the USB log. Readings are kept through standby.
   0.8.2, takes off the warmth inkpad gives its own sensor ([climate.md](climate.md)): installed 2026-12-29 14:02; starts and syncs.
   Open: comparing it with a thermometer on battery.
   0.9.0, adding books over Wi-Fi: installed 2026-12-29 14:14; starts and syncs.
   The user added books over Wi-Fi: all good. Open: the speed with a large book, and internal memory while the page is open.)

Step 1 passes after 3 hours of repeated screen, SD card, Wi-Fi and sleep tests with no crashes
and no steady memory loss (shortened from 24 hours on 2026-12-26: ChronInkle's trouble was screens
that stopped responding, which points to software).

Step 3 moves SD card and network work off the screen task, and adds an automatic test that opens
and closes every screen thousands of times, also while syncing. A 24-hour run comes back before
inkpad is used every day.

## Obsidian sync (Fast Note Sync 3.7.0)

- HTTPS, `token` header, with a token limited to notes in one vault.
- `GET /api/notes` lists notes; `GET /api/note` reads one.
- `POST /api/note` accepts `baseHash`, but the REST handler does not check it, so a whole-note
  save can overwrite newer edits. **Never save an existing note as a whole.**
- Tick a todo with `POST /api/note/replace`, exact text and `failIfNoMatch: true`. Refuse when the
  same line appears more than once.
- New notes use `createOnly: true`. New todos use `/api/note/append`.

## Still to prove on the device

- Muse fits in memory beside everything else.
- Battery use in sleep, and whether to power off after some days unused.

## Proved on the device (2026-12-26)

- Buttons, Wi-Fi setup, sleep and wake with PWR, and power off all work.
- Quick screen updates take about 0.6 s and full ones 2.2 s. Menus feel quick enough.
