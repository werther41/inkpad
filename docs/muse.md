# Muse connection

Step 2 is a test: connect to a Muse account once, send one message, show the answer and the memory used.

## Trying it

1. Get a gadget token (`mgst_...`) from gadgets.muse.ai.
2. On inkpad: Setup, Open setup page. Paste the token there. An empty Wi-Fi password keeps the saved one.
3. Muse test, Connect to Muse. In the phone app add a device and choose `MuseGadget-XXXXXX` as shown on
   the screen. Press the middle button when inkpad asks.
4. Send test message. It also appears in the normal Muse chat.

## How it works

- `main/muse_pair.cpp`: pairing over Bluetooth. Wi-Fi is off meanwhile, and Bluetooth is off at all other times.
- `main/muse_link.cpp`: account lookup, renewing the sign-in, encrypted session, message and answer.
- `main/muse_test.cpp`: runs either one on its own task, so the screen never waits for them.
- `components/muse`: the messages themselves. No hardware.
- The sign-in is saved as one entry, so a power cut leaves the old or the new one. Tokens and message
  texts are never logged. inkpad offers Muse no commands, so Muse can't control it.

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

## Open: code 502 after a pause (seen twice on 2026-12-26)

After 24 minutes or more without use, the account lookup still works (HTTP 200), so the sign-in is not lost, but the connection to the
Muse computer is refused with 502. Pairing again helped once, 40 s later. Likely, not proven: that computer sleeps when idle and needs
time to start. For step 6: on 502, 503 or 504 keep trying for about a minute before giving up (nothing has been sent at that point), show
"Waking Muse", and don't suggest pairing again. Then test whether it answers without pairing.

## Only the device can show

- Whether the phone app accepts a gadget that offers neither Wi-Fi setup nor Bluetooth commands.
- Whether the real service behaves like the stand-in.
- Memory use and stack left, with real Bluetooth and TLS. Both are written to `events.log` after each try.
