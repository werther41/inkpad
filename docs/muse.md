# Muse

Hold BOOT on the Muse screen, talk (up to 20 seconds, the most Muse's own gadgets send), let go. The answer appears as text.
Up and Down turn its pages, and go to older questions past the first page. The middle button opens a menu: try again, text size,
clear this chat, pair again.

## Setting it up

1. Get a gadget token (`mgst_...`) from gadgets.muse.ai.
2. On inkpad: Setup, Open setup page. Paste the token there. An empty Wi-Fi password keeps the saved one.
3. Muse, Connect to Muse. In the phone app add a device and choose `MuseGadget-XXXXXX` as shown on
   the screen. Press the middle button when inkpad asks.

## How it behaves

- The recording goes straight to Muse, which writes down what was said. Gemini is not involved. The WAV file (`/inkpad/muse.wav`) is deleted
  once an answer is there, and kept after a failure so that "Try again" can send it.
- inkpad connects when the Muse screen opens, and stays connected until 2 minutes after it is left. Standby and Wi-Fi off end it.
- 0.6.0 stayed connected but never appeared under Settings, Devices in the Muse app. Since 0.6.1 inkpad registers like the SDK's gadgets: the name
  `MuseGadget-XXXXXX`, one heartbeat, and the commands `device.health` (battery) and `device.guide` (a short description). Whether that is enough is not known yet.
- Every 30 s without traffic it checks the connection. Before sending after a pause it checks first, and connects again if needed.
- A question is never sent twice by itself. If the connection drops after sending, inkpad says so and points to the Muse app.
- Muse may answer 502, 503 or 504 at first. inkpad says that Muse is asleep and tries for 4 minutes. Nothing has been sent by then.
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

## Open: code 502 after a pause

Seen several times on 2026-12-26, once after only 5 minutes. The account lookup works, but the connection is refused with 502 until the Muse app is
opened on the phone: 6 tries in 36 s did not wake it. The lookup's answer is 2 bytes longer while this lasts, so it probably says that Muse sleeps.
0.6.1 logs that answer's field names, and the values of its status words only. The SDK has no documented way to wake Muse.

## Only the device can show

- Whether the phone app accepts a gadget that offers neither Wi-Fi setup nor Bluetooth commands.
- Whether the real service behaves like the stand-in.
- Memory use and stack left, with real Bluetooth and TLS. Both are written to `events.log` after each try.
- Whether the app keeps inkpad under Settings, Devices while it is connected.
- Whether a sync and an open Muse connection fit in memory at the same time.
