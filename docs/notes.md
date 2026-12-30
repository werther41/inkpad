# Notes and todos (step 3)

## Setting up
1. On the Fast Note Sync web page, make a token: Protocol REST, Note Read/Write, only your vault, and Client restriction `inkpad`
   (the page suggests `ObsidianPlugin`, which refuses inkpad).
2. On inkpad: Setup > Open setup page. Enter the address, vault name, token, and the todo file's path in the vault.
   Folders are optional; empty means all of them.

The token is stored in inkpad's internal flash, never shown again and never logged. A new address needs its token
again, so a saved token can't be sent to another server. Redirects are not followed. HTTPS only.

## Letting Muse work on the same notes

This is how I share one small vault between inkpad and Muse. It works the same for any other agent that supports MCP.

1. In the Fast Note Sync web page, make a **separate vault** for inkpad and Muse. Then neither can reach the rest of your notes.
2. Make **two tokens**, both limited to that vault, so that you can revoke one without the other:

   | Token for | Client restriction | Protocols |
   |---|---|---|
   | inkpad | `inkpad` | REST. (I also turned on WebSocket; inkpad doesn't use it.) |
   | Muse | `muse` | REST, WebSocket and MCP |

3. Put the first token into inkpad's setup page, as above.
4. When you create Muse's token, the page shows a config (JSON) with the API address, the token and the vault name.
   Send Muse a message with everything **except the token**:

   > Create a connector for my notes server, Fast Note Sync: https://github.com/haierkeys/fast-note-sync-service
   > API address: https://YOUR-SERVER. Vault: YOUR-VAULT.
   > Use its MCP server, and send `muse` as the `X-Client` header. Ask me for the token in the secure way.

   Muse creates the connector and asks for the token in a secure field. Enter it there, never in the chat.
   `X-Client` has to match the token's client restriction.
   If Muse asks for the MCP address, it is `https://YOUR-SERVER/api/mcp`.
5. Tell Muse what to do, for example: "Every morning, write a five-minute read about my open todos into the folder `reading`."

Muse can change and delete notes in that vault, so keep a backup, and don't put anything in it that you wouldn't show Muse.

## How sync works
- Runs on wake, 3 seconds after ticking, every 15 minutes while awake, and from Setup > Sync now.
- Setup > Turn Wi-Fi off keeps it off, through sleep and power off too, until it is turned on again. Ticks and recordings wait on the card.
- Todos go first. inkpad never uploads a whole note: it asks the server to replace one line. It reads the file just before,
  and sends enough neighbouring text that only that line can match. If the todo changed meanwhile, nothing is written and
  you're told. If the same todo is in the file twice, it can't be ticked.
- One small gap remains: the server has no "only if unchanged" check, so an edit made in the fraction of a second between
  reading and replacing is only caught if it touches the text being matched.
- Then the list of notes, then every new or changed one, newest first. A sync that stops halfway carries on next time.
- A note is removed from the card only when the whole list arrived and the note isn't in it.
- Notes over 512 KB are listed but not downloaded. At most 5,000 notes.

Todos are Obsidian tasks: `- [ ] text` (also `*`, `+` or `1.`). `[ ] text` without a list marker is not one.

## On the card, in `inkpad/notes`
`index.txt` (the list), `<id>.md` (notes), `todo.txt` (last known todo file), `edits.txt` (ticks not sent yet).
Files are written under another name and then renamed, so a power cut leaves the old or the new one.

## Tasks
The main task handles buttons and the screen only. "work" reads the card, lays out notes and runs the setup page.
"sync" talks to the server. The main task never waits for either, except to finish a file before sleep or power off.

## Tests
- `ctest --test-dir build-host -j5`: includes 150 random sync histories (edits on both sides, lost connections and
  replies, a failing card, stops) and 2 x 20,000 random button presses.
- `test/server/run.py SERVER CONFIG build-host/live`: the same sync code against a real server, started on this computer only.
- On inkpad: Setup > Tests and checks > Screen test. 5,000 presses, about an hour. It never ticks, sleeps or changes settings.
