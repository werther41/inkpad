# Voice notes (step 4)

Hold BOOT, wait for the beep, talk, let go. The screen counts every second up to 10, then every 5,
because it takes over half a second to change. Then choose Note, Todo or Discard; after 30 seconds it becomes a note.
On the Muse screen BOOT talks to Muse instead (muse.md). It does nothing during tests, and while the setup page is open.

## Setting up
Setup > Open setup page > Gemini API key. The model is a setting too (`gemini-3.5-flash-lite`), because Google retires models.
The key is stored in internal flash and never shown or logged. Beeps can be turned off in Setup.

## What happens to a recording
1. **Card first.** `inkpad/recordings/<id>.wav`, 16 kHz mono, written every 2 seconds, so a power cut loses at most the last 2.
   Audio found without an entry in `index.json` is added as a note. If the list itself was lost, it asks before sending anything.
2. **Gemini.** The audio goes inside one request (Interactions API), read from the card in pieces. `store: false` asks Google not to
   keep the request for later retrieval; what else Google does with it depends on the terms of the account the key belongs to.
   It tidies speech without summarizing.
3. **Notes server.** A note goes to `Inbox/<title>.md` with a `recorded:` property; an existing note is never replaced, the new one gets
   a number. Todos are added at the end of the todo file; one that is already open there isn't added again.
4. **Clean-up.** The audio and its row in Recordings go 30 days after recording, only once sent. The note and todos stay.

Lost answers are safe to repeat: the path and the state of the todo file are saved before sending, and checked before trying again.
Problems that need the person (no speech, refused) wait for "Try again"; others are retried every 5 minutes while awake.
A wrong key arrives as HTTP 400 in a list, unlike in Google's documentation; both forms are recognized.

## Proved on the device (2026-12-26)
A 10 second note: no samples lost, loudest 49%, clear playback, transcribed by Gemini and saved to Inbox.
Spoken todos and a note recorded without Wi-Fi and sent later work too. Not yet: a 5 minute recording.

Speech at a normal distance reached 63 to 100% of full scale, so 0.6.3 records 20% lower (`components/board/audio.cpp`).
