# Muse

Hold BOOT on the Muse screen, talk (up to 20 seconds, the most Muse's own gadgets send), let go. The answer appears as text.
Up and Down turn its pages, and go to older questions past the first page. The middle button opens a menu: try again, text size,
clear this chat, pair again.

## Setting it up

1. Get a gadget token (`mgst_...`) from gadgets.muse.ai.
2. On inkpad: Setup, Open setup page. Paste the token there. An empty Wi-Fi password keeps the saved one.
3. Muse, Connect to Muse. In the phone app add a device and choose `MuseGadget-XXXXXX` as shown on
   the screen. Press the middle button when inkpad asks.

## Send to Muse

After recording anywhere else, "Send to Muse" is a third choice beside Note and Todo (since 0.8.0).

- Under 20 seconds the recording itself is sent, as on the Muse screen. From 20 seconds on Gemini writes it down first, and Muse gets the text.
- The recording stays in Recordings for 30 days, so "Try again" can send it once more. Only what was said is sent, never the open note or book.
- One question at a time: the choice says why it can't be used now (Wi-Fi off, Muse busy, not connected, no Gemini key).
- The chat shows the first 280 letters of a long question; Recordings has all of it.
- In the code: `voice::Kind::Muse`. The sync task has it written down, and the work task (`toMuse()` in `main/work.cpp`) hands it to the chat.

## How it behaves

- The recording goes straight to Muse, which writes down what was said. Gemini is not involved. The WAV file (`/inkpad/muse.wav`) is deleted
  once an answer is there, and kept after a failure so that "Try again" can send it.
- inkpad connects when the Muse screen opens, and stays connected until 2 minutes after it is left. Standby and Wi-Fi off end it.
- 0.6.0 stayed connected but never appeared under Settings, Devices in the Muse app. Since 0.6.1 inkpad registers like the SDK's gadgets: the name
  `MuseGadget-XXXXXX`, one heartbeat, and the commands `device.health` (battery) and `device.guide` (a short description). Proven on 2026-12-26: it is listed while
  connected, and Muse read the battery.
- Every 30 s without traffic it checks the connection. Before sending after a pause it checks first, and connects again if needed.
- A question is never sent twice by itself. If the connection drops after sending, inkpad says so and points to the Muse app.
- Muse may answer 502, 503 or 504 at first. inkpad says that Muse is asleep and keeps trying while the Muse screen is open or a
  question waits (standby ends it). If Muse is awake and still refuses, it gives up after 4 minutes. Nothing has been sent by then.
- The last 20 questions and answers are kept in `/inkpad/muse.json`. Everything also is in the normal Muse chat.

## Where it is

- `main/muse_pair.cpp`: pairing over Bluetooth. Wi-Fi is off meanwhile, and Bluetooth is off at all other times.
- `main/muse_link.cpp`: account lookup, renewing the sign-in, encrypted session, questions and answers.
- `main/muse_chat.cpp`: the background task, and the kept conversation.
- `components/muse`: the messages themselves. No hardware.
- The sign-in is saved as one entry, so a power cut leaves the old or the new one. Tokens and message
  texts are never logged. Muse can read the battery and the description above, and nothing else.

## Copied from the Muse Gadget SDK

Commit 21de8617, Apache-2.0, sources unmodified: `noise_core`, `secure_random`, `mg_link_setup` (without its optional
flash store and PSA crypto; own CMakeLists.txt). `cjson` is cJSON, MIT.

## Tests on the Mac

They run the real `muse_link.cpp` and `muse_pair.cpp` against a stand-in Muse and a simulated phone, both built on the
SDK's own Python code. Small imitations of ESP-IDF are in `test/link/shims`.

    cmake -S test/link -B build-host/link -G Ninja && ninja -C build-host/link link pair_address pair_thread
    PY=~/.espressif/python_env/idf6.0_py3.11_env/bin/python
    $PY test/link/run.py build-host/link/link <muse-gadget-sdk>
    $PY test/link/pair.py <muse-gadget-sdk> build-host/link/pair_address build-host/link/pair_thread

## Code 502: Muse is asleep

After a pause the account lookup says `vm_state=SUSPENDED` instead of `RUNNING`, and the connection is refused with 502. Opening the Muse app on
the phone wakes it. inkpad's own tries did not in a full 4 minutes (18:14 to 18:18 on 2026-12-26). 

Others see the same: https://github.com/meta/muse-gadget-sdk/issues/701 (open on 2026-12-26). The SDK has asked Muse's service to wake it since
2026-12-16 (`POST /vm/wake`), but the service refuses gadgets (401 or 403). inkpad asks in the same way since 0.6.3, at most every 30 s and every
10 minutes after a refusal, so it will wake Muse by itself once Meta allows it. `muse_link: /vm/wake: HTTP ...` in the log shows the answer.

## Only the device can show

- Whether the phone app accepts a gadget that offers neither Wi-Fi setup nor Bluetooth commands.
- Whether the real service behaves like the stand-in.
- Memory use and stack left, with real Bluetooth and TLS. Both are written to `events.log` after each try.
- Whether a sync and an open Muse connection fit in memory at the same time.
