# Books (step 5)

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

## On the device (2026-12-26)
Books open in about 0.1 seconds (`book: N ms` in the log) and the next section is ready before it is needed; 7.5 MB of external
memory stays free. Not yet proved: Moby Dick, the longest, and names with accents on the card.
