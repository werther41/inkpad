# Books (step 5)

## Adding books over Wi-Fi (0.9.0)
Books, Add books shows an address and a 6-digit code. Open the address on a phone or computer on the same Wi-Fi, type the code, then choose
or drop EPUB and Markdown files. Books can be deleted there too. The page closes when you leave the screen, or after 10 minutes without use.

- EPUB up to 100 MB, Markdown up to 4 MB. 20 MB of the card stays free.
- A file with the same name is replaced only after a yes. The place read is kept, also after deleting.
- An upload goes to `books/.upload` first, so one that breaks off changes nothing.
- The code is new each time, and ten wrong ones lock the page. The page is not encrypted: someone else on the Wi-Fi who records the traffic
  could see the books and the code. It holds no settings or tokens.
- The rules are in `core/book_web`, the web server in `main/book_page.cpp`, the page in `main/books.html`.

## With the SD card
Copy EPUB or Markdown files into `books` on the SD card; folders in it work too, up to 3 deep. inkpad makes that folder itself.
Power inkpad off before taking the card out (hold PWR, Power off, press twice).

The wheel turns pages both ways, and a short BOOT press goes to the next page. Hold BOOT 0.6 s to record.

## Reading
Up/Down turn the page. Press the middle button for Contents, Text size and Close book; hold it to go back to the list.
The place is kept per book in `/sd/inkpad/books.json`: 20 seconds after turning a page, and before sleep or power off. It
belongs to the file's name, so a newer edition under the same name keeps it. It sleeps after 15 minutes without a press.

## What it can't do
- Text only: pictures show as `[Picture]`, bold and italics as normal text.
- Copy-protected books (most bought from Kindle, Apple or Kobo) can't be opened, and it says so.
- Only Latin letters. Others, such as Greek, show as `?`.
- Markdown books up to 4 MB.

## How it works
- `components/books`: unzipping, EPUB, HTML, Markdown and the list. No hardware. The unzip code is our own so that the Mac
  tests run exactly what the device runs; every file is checked against its checksum.
- A book is a row of sections, laid out one at a time (`core/reader`). Files over about 480 KB are cut into several. The next
  section is prepared ahead. Until a section is ready the page before stays on the screen.
- Places are counted in letters from the start of a section, so they survive a change of text size.
- Notes and books share one page layout (`core/document`).

## Tests
`build-host/tests build-host books`. With `INKPAD_BOOKS=<folder>` it also turns every page of the books there, to the end and
back, and compares the text. Done with Walden, Pride and Prejudice, Alice and Moby Dick from Project Gutenberg (2026-12-26).

`python3 test/web/run.py build-host/web` uploads over real connections to the same rules and page on the Mac. To try the page in a browser:
`build-host/web 8123 <folder> main/books.html`, code 123456.

## Uploads on the device (2026-12-29)
Three small books, all stored: 59 KB in 0.25 s, 50 KB in 0.26 s, 26 KB in 0.16 s, so up to about 235 KB/s. No large book has been timed.
`error in recv : 104` in the log only means that a browser closed its connection. Internal memory while the page is open isn't logged.

## On the device (2026-12-26)
Books open in about 0.1 seconds (`book: N ms` in the log) and the next section is ready before it is needed; 7.5 MB of external
memory stays free. Not yet proved: Moby Dick, the longest, and names with accents on the card.
