# inkpad: next versions

From a few days of everyday use of 0.6.3 (87% battery left) and an interview on 2026-12-29. 0.7.0 was installed on 2026-12-29 and works; 0.8.0 was installed the same day; 0.9.0 was installed the same day too; uploading to the device is not proven yet.
"Agreed" was chosen or asked for by the user; "proposed" is a detail filled in, open to change.

## 0.7.0: getting around

Chosen from the mockups ([Home](mockups/next-home.png), [Quick actions](mockups/next-quick-actions.png)): Home B, only the title turns black;
Quick actions A, full screen.

| Change | Status |
|---|---|
| Hold PWR 1 s opens Quick actions on every screen: Home, Sync now, Ask Muse, Power off. A short PWR press stays standby. Holding the wheel still goes back one level. | Agreed |
| Power off asks for a second press, since it sits one step above Home once lists loop. Holding the wheel closes the menu. | Proposed |
| Sync now leaves Wi-Fi connected and returns to the screen you were on. | Proposed |
| Home order: Todos widget, Notes, Muse, Books, Recordings, Setup. The widget (next three todos and the open count) is one item that opens Todos. | Agreed |
| Selection loops from last to first on Home. | Agreed |
| The same in every menu and list, but not when turning pages. Holding a button stops at the end; the next press loops. | Proposed |
| Notes shows 3 recent notes instead of 4. | Agreed |
| Books: a short BOOT press turns to the next page. Holding BOOT still records. | Agreed |
| While reading, BOOT has to be held 0.6 s to record instead of 0.3 s, so a slow page turn does not start a recording. | Proposed |
| Leaving through Quick actions finishes what was open: an undecided recording becomes a note, playing stops, the setup page closes, pairing is cancelled. | Proposed |
| Sync now also reconnects at once if Wi-Fi had failed. | Proposed |

## 0.8.0: Send to Muse, temperature

| Change | Status |
|---|---|
| After recording anywhere, choose Note, Todo, Send to Muse or Discard. Send to Muse then opens the Muse screen. No choice in 30 s still means Note. | Agreed |
| Muse gets the voice only: no title, no page text. | Agreed |
| Over 20 s, Gemini transcribes it and the text goes to Muse. Needs the Gemini key; without one, or if it fails, the recording is kept. | Agreed (keeping it: proposed) |
| Home shows temperature in °C and humidity. | Agreed |
| They sit on the date line, so the todos lose no space. | Proposed |

- How Send to Muse works: [muse.md](muse.md). A recording that can't go now says why, and stays in Recordings.
- The board has an SHTC3 at I2C address 0x70. It is read once a minute, together with the clock. inkpad warms it while awake; how that is
  taken off: [climate.md](climate.md). Setup, Tests and checks, Device check shows one decimal.
  Compare with a thermometer, just after waking and after 10 minutes awake, before trusting the number.

## 0.9.0: books over Wi-Fi

| Change | Status |
|---|---|
| Books, Add books: a page on the home Wi-Fi, opened with the address and short code on the screen. Upload, list and delete EPUB and Markdown books. It closes when you leave the screen. | Agreed |
| Uploads go to a temporary file first, so a broken upload never leaves half a book. | Proposed |

- "Add books" is the last row of Books, always in view; Up from the first book reaches it. How it works: [books.md](books.md). (Placement: proposed.)
- The page is plain HTTP, so it must not show or change any settings or tokens.
- Short reads keep going through the synced "reading" folder in Notes.

## Later

- Images from Muse: not now. The SDK has `display.show_image`; inkpad would need a JPEG decoder.
- Waking Muse: Meta still refuses gadgets (SDK issue 701, open on 2026-12-29). The user's own cron job, every 5 minutes from 7:00 to 22:00, works.
