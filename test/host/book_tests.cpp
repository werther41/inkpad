// Books: unzipping, EPUB and Markdown, the list of books, and reading them page by page.
#include <zlib.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <map>
#include <random>
#include <string>
#include "../../components/books/markup.h"
#include "check.h"
#include "core/reader.h"
#include "core/text.h"

namespace {
struct Memory : books::Source {
    explicit Memory(const std::string& s) : s_(s) {}
    int64_t size() override { return static_cast<int64_t>(s_.size()); }
    size_t read(size_t at, void* p, size_t n) override {
        if (at >= s_.size()) return 0;
        n = std::min(n, s_.size() - at);
        memcpy(p, s_.data() + at, n);
        return n;
    }
    const std::string s_;
};

std::string deflated(const std::string& s, int level, int strategy) {
    z_stream z = {};
    CHECK(deflateInit2(&z, level, Z_DEFLATED, -15, 8, strategy) == Z_OK);
    std::string out(deflateBound(&z, s.size()) + 64, 0);
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(s.data())), z.avail_in = static_cast<uInt>(s.size());
    z.next_out = reinterpret_cast<Bytef*>(out.data()), z.avail_out = static_cast<uInt>(out.size());
    CHECK(deflate(&z, Z_FINISH) == Z_STREAM_END);
    out.resize(z.total_out);
    deflateEnd(&z);
    return out;
}

books::Unpacked unpack(const std::string& packed, std::string& out, size_t limit = SIZE_MAX, size_t step = 977) {
    size_t at = 0;
    out.clear();
    return books::inflate(
        [&](uint8_t* p, size_t n) {
            n = std::min({n, step, packed.size() - at});
            memcpy(p, packed.data() + at, n);
            at += n;
            return n;
        },
        [&](const uint8_t* p, size_t n) {
            out.append(reinterpret_cast<const char*>(p), n);
            return out.size() < limit;
        });
}

void put16(std::string& s, uint32_t v) { s += static_cast<char>(v), s += static_cast<char>(v >> 8); }
void put32(std::string& s, uint32_t v) { put16(s, v), put16(s, v >> 16); }
std::string zipped(const std::vector<std::pair<std::string, std::string>>& files, const std::string& comment = "") {
    std::string out, list;
    int i = 0;
    for (const auto& [name, data] : files) {
        const bool pack = i++ % 3 != 0;
        const std::string body = pack ? deflated(data, 9, Z_DEFAULT_STRATEGY) : data;
        const uint32_t at = static_cast<uint32_t>(out.size()), crc = static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
        const auto common = [&](std::string& s) {
            put16(s, 20), put16(s, 0), put16(s, pack ? 8 : 0), put32(s, 0), put32(s, crc), put32(s, static_cast<uint32_t>(body.size())), put32(s, static_cast<uint32_t>(data.size()));
            put16(s, static_cast<uint32_t>(name.size()));
        };
        out += "PK\3\4", common(out), put16(out, 3), out += name + "xyz" + body;
        list += "PK\1\2", put16(list, 20), common(list), put16(list, 0), put16(list, 0), put16(list, 0), put16(list, 0), put32(list, 0), put32(list, at), list += name;
    }
    const uint32_t at = static_cast<uint32_t>(out.size());
    out += list + "PK\5\6", put32(out, 0), put16(out, static_cast<uint32_t>(files.size())), put16(out, static_cast<uint32_t>(files.size()));
    put32(out, static_cast<uint32_t>(list.size())), put32(out, at), put16(out, static_cast<uint32_t>(comment.size())), out += comment;
    return out;
}

void testInflate() {
    std::mt19937 rng(5);
    std::string out;
    for (int i = 0; i < 300; i++) {
        std::string s;
        const int kind = rng() % 4;
        for (size_t n = rng() % (i % 10 ? 3000 : 200000); s.size() < n;) {
            if (kind == 0) s += static_cast<char>(rng());
            else if (kind == 1) s += "abcdefgh"[rng() % 8];
            else if (kind == 2 && s.size() > 40000) s += s.substr(rng() % s.size(), rng() % 300);
            else s += "the woods and " + std::to_string(rng() % 50);
        }
        for (int strategy : {Z_DEFAULT_STRATEGY, Z_HUFFMAN_ONLY, Z_FIXED, Z_RLE}) {
            const std::string p = deflated(s, rng() % 10, strategy);
            CHECK(unpack(p, out) == books::Unpacked::Ok && out == s);
            // Cut short or with wrong bytes: must end, and never touch memory it shouldn't.
            CHECK(unpack(p.substr(0, p.size() / 2), out) == books::Unpacked::Damaged);
            std::string bad = p;
            for (int k = 0; k < 3; k++) bad[rng() % bad.size()] = static_cast<char>(rng());
            unpack(bad, out, 5000000);
        }
    }
    for (int i = 0; i < 20000; i++) {
        std::string noise(1 + rng() % 200, 0);
        for (char& c : noise) c = static_cast<char>(rng());
        unpack(noise, out, 1000000);
    }
}

std::string shown(const Blocks& b) {
    std::string out;
    static const char* const kinds = "THIMCR-";
    for (const auto& x : b.list) {
        out += kinds[x.kind];
        if (x.kind == Block::Heading || x.kind == Block::Item) out += std::to_string(x.level);
        if (x.mark == Block::Bullet) out += "*";
        if (x.quote) out += ">";
        out += "(" + x.text + ")";
    }
    return out;
}
void same(const std::string& html, const std::string& want) {
    const std::string got = shown(htmlBlocks(html));
    if (got != want) printf("html: %s\n got: %s\nwant: %s\n", html.c_str(), got.c_str(), want.c_str());
    CHECK(got == want);
}

void testHtml() {
    same("<p>One\n  two</p><p>Three<br/>four</p>", "T(One two)T(Three\nfour)");
    same("<html><head><title>No</title><style>p{}</style></head><body><h1>A <i>big</i> title</h1>loose</body></html>", "H1(A big title)T(loose)");
    same("<ul><li>a</li><li><p>b</p><p>c</p><ol start=\"3\"><li>d</li></ol></li></ul><p>e</p>", "I0*(a)I0*(b)M(c)I1(3. d)T(e)");
    same("<blockquote><p>q</p></blockquote><hr/><hr/><p>x</p>", "T>(q)-()T(x)");
    same("<pre>a\n  b\n</pre>", "C(a\n  b)");
    same("<table><tr><td>a</td><td>b</td></tr></table>", "R(a · b)");
    same("caf&eacute; &#8212; &#x201C;x&#x201D; &amp; &nope; &", "T(café — “x” & &nope; &)");
    same("e\xCC\x81t\xC2\xADre \xEF\xAC\x81n&nbsp;a", "T(étre fin a)");
    same("word<sup><a href=\"#n\">1</a></sup> and <a href=\"#n\"><sup>2</sup></a>, 10<sup>6</sup>, 1<sup>st</sup>", "T(word[1] and [2], 10^6, 1st)");
    same("<p>a<span epub:type=\"pagebreak\" id=\"p9\">9</span>b</p><p style=\"display: none\">x</p>", "T(ab)");
    same("<div><img src=\"a.jpg\"/></div><p>t<img src=\"b.png\" alt=\"\"/></p><img alt=\"A map\"/>", "T([Picture])T(t)T([Picture: A map])");
    same("<script>if (a<b) x();</script><p>1 < 2 <!-- <p>no</p> --><![CDATA[<&>]]></p>", "T(1 < 2 <&>)");
    same("<p title=\"a>b\">ok</p><p title=\"never closed>still here</p>", "T(ok)T(still here)");
    same("", "");
    const Blocks b = htmlBlocks("<h2 id=\"one\">A</h2><p>x</p><a id=\"two\"/><p>y</p>");
    CHECK(b.anchors.size() == 2 && b.anchors[0].first == "one" && b.anchors[0].second == 0 && b.anchors[1].second == 2);
    CHECK(toUtf8("<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>caf\xE9 \x93x\x94").find("café “x”") != std::string::npos);
    CHECK(toUtf8(std::string("\xFF\xFE" "a\0\xE9\0", 6)) == "aé");
    std::mt19937 rng(9);
    const char* const bits[] = {"<p>", "</p>", "<li>", "</li>", "<ul>", "</ol>", "<sup>", "</sup>", "<a href='x'>", "</a>", "<pre>", "</pre>", "<blockquote>", "</blockquote>", "x", " ", "&amp;", "&", "<",
                                ">", "\"", "<br/>", "<table>", "<tr>", "<td>", "</table>", "<img alt='q'>", "<div style='display:none'>", "</div>", "<!--", "-->", "\xC3", "<h1>", "</h1>", "<![CDATA[", "]]>"};
    for (int i = 0; i < 20000; i++) {
        std::string s;
        for (int n = rng() % 30; n > 0; n--) s += bits[rng() % (sizeof bits / sizeof *bits)];
        for (const auto& x : htmlBlocks(s).list) CHECK(x.kind == Block::Rule || !x.text.empty());
    }
}

const std::string kContainer = "<?xml version=\"1.0\"?><container><rootfiles><rootfile full-path=\"OEBPS/book.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>";
std::string words(int n, int from = 0) {
    std::string s;
    for (int i = 0; i < n; i++) s += "word" + std::to_string(from + i) + " ";
    return s;
}
using Contents = std::vector<std::pair<std::string, std::string>>;
Contents sampleBook(bool old = false) {
    std::string opf = "<package xmlns:dc=\"x\"><metadata><dc:title>A &amp; B</dc:title><dc:creator>Ann Author</dc:creator><dc:creator>Bob Helper</dc:creator></metadata><manifest>"
                      "<item id=\"c\" href=\"cover.xhtml\" media-type=\"application/xhtml+xml\"/><item id=\"e\" href=\"empty.xhtml\" media-type=\"application/xhtml+xml\"/>"
                      "<item id=\"o\" href=\"text/one%20two.xhtml\" media-type=\"application/xhtml+xml\"/><item id=\"t\" href=\"text/two.xhtml\" media-type=\"application/xhtml+xml\"/>";
    opf += old ? "<item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/></manifest><spine toc=\"ncx\">"
               : "<item id=\"nav\" href=\"nav.xhtml\" properties=\"nav\" media-type=\"application/xhtml+xml\"/></manifest><spine>";
    opf += "<itemref idref=\"c\"/><itemref idref=\"e\"/><itemref idref=\"o\"/><itemref idref=\"t\"/><itemref idref=\"missing\"/></spine></package>";
    const std::string nav = "<html><body><nav epub:type=\"landmarks\"><ol><li><a href=\"cover.xhtml\">Cover</a></li></ol></nav><nav epub:type=\"toc\"><ol><li><a href=\"text/one%20two.xhtml\">One</a>"
                            "<ol><li><a href=\"text/one%20two.xhtml#mid\">Middle</a></li></ol></li><li><a href=\"text/two.xhtml\">Two</a></li><li><a href=\"gone.xhtml\">Gone</a></li></ol></nav></body></html>";
    const std::string ncx = "<ncx><docTitle><text>T</text></docTitle><navMap><navPoint><navLabel><text>One</text></navLabel><content src=\"text/one%20two.xhtml\"/><navPoint><navLabel><text>Middle</text>"
                            "</navLabel><content src=\"text/one%20two.xhtml#mid\"/></navPoint></navPoint><navPoint><navLabel><text>Two</text></navLabel><content src=\"text/two.xhtml\"/></navPoint></navMap></ncx>";
    return {{"mimetype", "application/epub+zip"}, {"META-INF/container.xml", kContainer}, {"OEBPS/book.opf", opf},
            {"OEBPS/cover.xhtml", "<html><body><svg><image href=\"c.jpg\"/></svg></body></html>"}, {"OEBPS/empty.xhtml", "<html><body> </body></html>"},
            {"OEBPS/text/one two.xhtml", "<html><body><h1>One</h1><p>" + words(900) + "</p><h2 id=\"mid\">Middle</h2><p>" + words(900, 5000) + "</p></body></html>"},
            {"OEBPS/text/two.xhtml", "<html><body><h1>Two</h1><p>" + words(700, 9000) + "</p></body></html>"}, {old ? "OEBPS/toc.ncx" : "OEBPS/nav.xhtml", old ? ncx : nav}};
}

void testEpub() {
    for (bool old : {false, true}) {
        Memory f(zipped(sampleBook(old), old ? std::string(3000, 'c') : ""));
        books::Book b;
        CHECK(books::open(f, "x/y.epub", b).empty());
        CHECK(b.title == "A & B" && b.author == "Ann Author" && b.sections.size() == 4 && b.chapters.size() == 3);
        CHECK(b.chapters[0].title == "One" && b.chapters[0].section == 2 && b.chapters[0].depth == 0);
        CHECK(b.chapters[1].title == "Middle" && b.chapters[1].anchor == "mid" && b.chapters[1].section == 2 && b.chapters[1].depth == 1);
        CHECK(b.chapters[2].section == 3);
        std::string title, author;
        CHECK(books::details(f, "x/y.epub", title, author).empty() && title == "A & B" && author == "Ann Author");
    }
    books::Book b;
    std::string title, author;
    Memory junk("this is not a book at all, but it has some length to it"), nothing("");
    CHECK(!books::open(junk, "a.epub", b).empty() && !books::open(nothing, "a.epub", b).empty());
    CHECK(!books::details(junk, "dir/My book.epub", title, author).empty() && title == "My book");
    // Copy protection is said to be that; scrambled fonts are fine.
    auto files = sampleBook();
    files.push_back({"META-INF/encryption.xml", "<encryption><EncryptedData><EncryptionMethod Algorithm=\"http://www.idpf.org/2008/embedding\"/><CipherData><CipherReference URI=\"OEBPS/f.otf\"/></CipherData></EncryptedData></encryption>"});
    Memory fonts(zipped(files));
    CHECK(books::open(fonts, "a.epub", b).empty());
    files.back().second = "<encryption><EncryptedData><EncryptionMethod Algorithm=\"http://www.w3.org/2001/04/xmlenc#aes128-cbc\"/><CipherData><CipherReference URI=\"OEBPS/text/two.xhtml\"/></CipherData></EncryptedData></encryption>";
    Memory locked(zipped(files));
    CHECK(books::open(locked, "a.epub", b).find("copy-protected") != std::string::npos);
    // A very long file becomes several sections, with nothing lost and chapters in the right one.
    files = sampleBook();
    std::string all = "<html><body>";
    for (int i = 0; i < 9000; i++) all += (i == 7000 ? "<h2 id=\"mid\">M</h2>" : "") + ("<p>" + words(20, i * 20)) + "</p>\n";
    files[5].second = all + "</body></html>";
    Memory large(zipped(files));
    CHECK(books::open(large, "a.epub", b).empty() && b.sections.size() > 6);
    CHECK(b.chapters[0].section == 2 && b.chapters[1].section > 4 && b.chapters[2].section == static_cast<int>(b.sections.size()) - 1);
    std::string text;
    for (int i = 2; i < static_cast<int>(b.sections.size()) - 1; i++) {
        Blocks k;
        CHECK(books::read(large, b, i, k).empty());
        for (const auto& x : k.list) if (x.kind == Block::Text) text += x.text + " ";
    }
    CHECK(text == words(9000 * 20));
    // Any damage must end in a message or in text, never in a crash.
    std::mt19937 rng(3);
    const std::string good = zipped(sampleBook());
    for (int i = 0; i < 4000; i++) {
        std::string bad = good;
        for (int n = 1 + rng() % 4; n > 0; n--) bad[rng() % 3 ? rng() % bad.size() : bad.size() - 1 - rng() % 700] = static_cast<char>(rng());
        if (rng() % 5 == 0) bad.resize(rng() % bad.size());
        Memory f(bad);
        if (!books::open(f, "a.epub", b).empty()) continue;
        for (int s = 0; s < static_cast<int>(b.sections.size()); s++) {
            Blocks k;
            books::read(f, b, s, k);
        }
    }
}

void testMarkdownBook() {
    books::Book b;
    Memory f("---\ntags: x\n---\n# The Book\nIntro\n\n## One\ntext\n```\n## not a heading\n```\n### Small\nmore\n#### Smaller\n## Two **bold**\nlast");
    CHECK(books::open(f, "d/file.md", b).empty() && b.title == "The Book" && b.chapters.size() == 3 && b.sections.size() == 4);
    CHECK(b.chapters[0].title == "One" && b.chapters[1].depth == 1 && b.chapters[2].title == "Two bold" && b.chapters[2].section == 3);
    Blocks k;
    CHECK(books::read(f, b, 1, k).empty() && shown(k) == "H2(One)T(text)C(## not a heading)");
    CHECK(books::read(f, b, 0, k).empty() && shown(k) == "H1(The Book)T(Intro)");
    Memory plain("no headings"), empty("");
    CHECK(books::open(plain, "a/b.md", b).empty() && b.title == "b" && b.sections.size() == 1 && b.chapters.empty());
    CHECK(books::open(empty, "b.md", b).empty() && b.sections.size() == 1);
}

void testShelf() {
    books::Shelf s;
    CHECK(books::isBook("a/b.EPUB") && books::isBook("b.md") && !books::isBook("a/._b.epub") && !books::isBook("x.pdf"));
    s.adopt({{"b.epub", 10}, {"A/a.md", 5}, {"c.pdf", 1}, {"._b.epub", 4}});
    CHECK(s.count() == 2 && s.list[0].title == "a" && !s.list[0].known);
    const int64_t id = books::idOf("b.epub");
    auto* e = s.find(id);
    e->known = true, e->title = "Bee", e->author = "X", e->opened = 100, e->section = 3, e->offset = 77, e->percent = 12;
    s.sort();
    CHECK(s.list[0].id == id);
    books::Shelf t;
    CHECK(books::Shelf::unpack(s.pack(), t) && t.list.size() == 2 && t.list[0].title == "Bee" && t.list[0].offset == 77 && t.list[0].known && t.list[0].id == id);
    t.adopt({{"A/a.md", 5}});  // taken off the card: hidden, but its place is kept
    CHECK(t.count() == 1 && t.list.size() == 2 && !t.list[1].here);
    CHECK(books::Shelf::unpack(t.pack(), t) && t.count() == 1);
    t.adopt({{"A/a.md", 5}, {"b.epub", 11}});  // back, in another edition
    CHECK(t.count() == 2 && t.list[0].id == id && t.list[0].section == 3 && !t.list[0].known);
    CHECK(!books::Shelf::unpack("{", t) && t.list.empty());
}

// Turns every page of a book to the end and back, and compares with the text of the book.
void readThrough(const std::string& path, const std::string& data, int size, bool print = false) {
    Reader reader([&](const std::string&) { return std::make_unique<Memory>(data); });
    Model m;
    m.sdOk = true;
    m.textSize = size;
    auto shelf = std::make_shared<books::Shelf>();
    shelf->adopt({{path, static_cast<int64_t>(data.size())}});
    m.shelf = shelf;
    App a;
    a.show(Screen::Books);
    const auto follow = [&](Action act) {
        while (act == Action::OpenBook) {
            m.reading = reader.open(a.bookRequest(), path, m.textSize);
            CHECK(m.reading.error.empty());
            if (reader.ahead()) reader.prepare();
            act = a.tick(m);
        }
        return act;
    };
    follow(a.onButton({Button::Middle, Press::Tap}, m));
    CHECK(a.screen() == Screen::Reading && m.reading.part);
    std::string got;
    std::vector<std::pair<int, uint32_t>> places;
    int percent = 0;
    const int count = static_cast<int>(m.reading.book->sections.size());
    while (true) {
        const auto place = a.bookPlace();
        if (!places.empty() && places.back() == std::pair{place.section, place.offset}) break;
        places.push_back({place.section, place.offset});
        CHECK(place.percent >= percent && place.percent <= 100);
        percent = place.percent;
        const BookPart& p = *m.reading.part;
        const int page = p.pageAt(place.offset);
        int last = 0;
        for (uint32_t i = p.pages[page]; i < (page + 1 < p.count() ? p.pages[page + 1] : p.lines.size()); i++) {
            const DocLine& l = p.lines[i];
            CHECK(l.y > last && l.y < 745 && l.x + textWidth(std::string(p.line(l)), *l.font) <= kWidth - 20);
            last = l.y;
            got += std::string(p.line(l)) + " ";
        }
        CHECK(last || p.lines.empty());
        const Action act = follow(a.onButton({places.size() % 2 ? Button::Down : Button::Boot, Press::Tap}, m));  // both turn the page
        CHECK(act == Action::None || act == Action::BookMoved);
        a.tick(m);
    }
    CHECK(percent == 100);
    Memory f(data);
    std::string want;
    for (int i = 0; i < count; i++) {
        Blocks k;
        CHECK(books::read(f, *m.reading.book, i, k).empty());
        for (const auto& b : k.list) want += b.text + " ";
    }
    const auto bare = [](const std::string& s) {
        std::string out;
        for (char c : s) if (c != ' ' && c != '\n') out += c;
        return out;
    };
    CHECK(bare(got) == bare(want));
    for (size_t i = places.size(); i-- > 0;) {
        CHECK(a.bookPlace().section == places[i].first && a.bookPlace().offset == places[i].second);
        follow(a.onButton({Button::Up, Press::Tap}, m));
        a.tick(m);
    }
    // Every line of the contents leads to a page that begins with, or holds, its chapter.
    for (size_t i = 0; i < m.reading.book->chapters.size(); i++) {
        a.show(Screen::Contents);
        for (size_t k = 0; k < i; k++) a.onButton({Button::Down, Press::Tap}, m);
        follow(a.onButton({Button::Middle, Press::Tap}, m));
        CHECK(a.screen() == Screen::Reading);
    }
    if (print) {
        size_t odd = 0, letters = 0;
        for (size_t at = 0; at < got.size(); letters++) {
            const uint32_t c = nextChar(got, at);
            odd += c != '?' && fonts::r30.find(c) == fonts::r30.find('?');
        }
        printf("%-16s size %d: %zu pages, %d sections, %zu chapters, %zu of %zu letters not in the font: %s, %s\n", path.c_str(), size, places.size(), count, m.reading.book->chapters.size(), odd, letters,
               m.reading.book->title.c_str(), m.reading.book->author.c_str());
    }
}
}  // namespace

std::string sampleEpub() { return zipped(sampleBook()); }
std::unique_ptr<books::Source> memorySource(const std::string& s) { return std::make_unique<Memory>(s); }

// The Add books page: names, limits, broken uploads. What was there before must survive whatever goes wrong.
static void testBookWeb() {
    CHECK(bookFileName("Walden.epub") == "Walden.epub" && bookFileName("C:\\fakepath\\a.MD") == "a.MD" && bookFileName("../../inkpad/x.md") == "x.md");
    CHECK(bookFileName("What? A: \"B\" <c>|*.epub") == "What A B c.epub" && bookFileName(" ._.x .epub") == "x.epub" && bookFileName("a\nb.epub") == "ab.epub");
    CHECK(bookFileName("Émile.epub") == "Émile.epub" && bookFileName("\xC3.epub").empty() && bookFileName("\xED\xA0\x80.epub").empty() && bookFileName("a\xC0\xAF.md").empty());
    for (const char* n : {"", ".epub", "a.pdf", "a", "epub", "?.epub", "...epub", "a.epub/", "a.epub.exe"}) CHECK(bookFileName(n).empty());
    CHECK(bookFileName(std::string(300, 'x') + ".epub").size() == 125);

    struct Disk : BookWeb::Card {
        std::map<std::string, std::string> files;
        std::string temporary;
        books::Shelf list;
        int64_t free = 1000LL << 20;
        int failAt = -1, writes = 0;
        bool fine() { return writes++ != failAt; }
        std::shared_ptr<const books::Shelf> shelf() override { return std::make_shared<books::Shelf>(list); }
        int64_t freeBytes() override { return free; }
        bool names(std::vector<std::string>& out) override {
            for (const auto& [n, d] : files) if (n.find('/') == std::string::npos) out.push_back(n);
            return true;
        }
        bool begin() override { return temporary.clear(), fine(); }
        bool append(const void* d, size_t n) override { return fine() && (temporary.append(static_cast<const char*>(d), n), true); }
        bool finish(const std::string& n) override { return fine() && (files[n] = std::move(temporary), temporary.clear(), true); }
        void discard() override { temporary.clear(); }
        bool remove(const std::string& p) override { return files.erase(p) == 1; }
        void changed(int64_t) override {
            std::vector<std::pair<std::string, int64_t>> all;
            for (const auto& [n, d] : files) all.push_back({n, static_cast<int64_t>(d.size())});
            list.adopt(all);
        }
    } disk;
    disk.files = {{"Old.epub", "old"}, {"Deep/in.md", "deep"}};
    disk.changed(0);
    int shown = 0;
    BookWeb web(disk, "004217", [&] { shown++; });
    const auto ask = [&](BookWeb& w, const char* method, const char* path, const std::string& query, const std::string& body = "", size_t breakAt = SIZE_MAX, const char* code = "004217") {
        size_t at = 0;
        return w.handle({method, path, query, code, static_cast<int64_t>(body.size()), [&, body](char* to, size_t n) {
                             n = std::min({n, body.size() - at, size_t{1460}, breakAt - std::min(at, breakAt)});
                             memcpy(to, body.data() + at, n);
                             at += n;
                             return static_cast<int>(n);
                         }});
    };
    std::string big(200000, 'x');
    for (size_t i = 0; i < big.size(); i++) big[i] = static_cast<char>(i * 7 + i / 251);
    CHECK(ask(web, "PUT", "/books", "name=New%20one.epub", big).status == 200 && disk.files["New one.epub"] == big);
    CHECK(web.state().added == 1 && web.state().last == "New one.epub" && web.state().newest == books::idOf("New one.epub") && web.state().receiving.empty() && shown == 2);
    CHECK(ask(web, "GET", "/books", "").json.find("\"path\":\"New one.epub\"") != std::string::npos);
    // The same name, whatever the capitals: only with a yes, and it keeps the name there is.
    CHECK(ask(web, "GET", "/check", "name=old.EPUB&bytes=5").status == 409 && ask(web, "PUT", "/books", "name=old.EPUB", "12345").status == 409 && disk.files["Old.epub"] == "old");
    CHECK(ask(web, "PUT", "/books", "name=old.EPUB&replace=1", "12345").status == 200 && disk.files["Old.epub"] == "12345" && !disk.files.count("old.EPUB"));
    CHECK(ask(web, "GET", "/check", "name=a.epub&bytes=104857600").status == 200 && ask(web, "GET", "/check", "name=a.epub&bytes=104857601").status == 413);
    CHECK(ask(web, "GET", "/check", "name=a.md&bytes=4194305").status == 413 && ask(web, "GET", "/check", "name=a.md&bytes=0").status == 400 && ask(web, "GET", "/check", "name=a.md&bytes=-4").status == 400);
    CHECK(ask(web, "GET", "/check", "name=a.pdf&bytes=5").status == 415 && ask(web, "GET", "/check", "bytes=5").status == 415);
    disk.free = 21LL << 20;
    CHECK(ask(web, "GET", "/check", "name=a.md&bytes=1048576").status == 200 && ask(web, "GET", "/check", "name=a.md&bytes=1048577").status == 507);
    disk.free = -1;
    CHECK(ask(web, "GET", "/check", "name=a.md&bytes=5").status == 500);
    disk.free = 1000LL << 20;
    // The connection breaks, or the card fails, at any point: nothing changes.
    const auto before = disk.files;
    for (size_t at = 0; at < big.size(); at += 9973) CHECK(ask(web, "PUT", "/books", "name=Old.epub&replace=1", big, at).status == 400 && disk.files == before && disk.temporary.empty());
    for (int i = 0; i < 9; i++) {
        disk.writes = 0, disk.failAt = i;
        CHECK(ask(web, "PUT", "/books", "name=Old.epub&replace=1", big).status == 500 && disk.files == before && disk.temporary.empty() && !web.state().error.empty() && web.state().receiving.empty());
    }
    disk.failAt = -1;
    // Only books in the list can be deleted.
    CHECK(ask(web, "DELETE", "/books", "id=12345").status == 404 && ask(web, "DELETE", "/books", "").status == 404 && disk.files == before);
    CHECK(ask(web, "DELETE", "/books", "id=" + std::to_string(books::idOf("Deep/in.md"))).status == 200 && !disk.files.count("Deep/in.md") && disk.files.size() == 2);
    CHECK(ask(web, "GET", "/settings", "").status == 404 && ask(web, "POST", "/books", "").status == 404);
    // Ten wrong codes, and even the right one is refused.
    for (int i = 0; i < 10; i++) CHECK(ask(web, "PUT", "/books", "name=z.epub", "12345", SIZE_MAX, i % 2 ? "" : "004218").status == 403);
    CHECK(ask(web, "GET", "/books", "").status == 429 && !disk.files.count("z.epub"));

    // The screens.
    Model m;
    m.sdOk = true, m.wifi = Wifi::Connected, m.address = "192.168.1.5";
    m.shelf = disk.shelf();
    App a;
    a.show(Screen::Books);
    a.onButton({Button::Up, Press::Tap}, m);  // the row below the last book
    CHECK(a.onButton({Button::Middle, Press::Tap}, m) == Action::StartAdding && a.screen() == Screen::AddBooks);
    CHECK(a.onButton({Button::Boot, Press::Hold}, m) == Action::None && a.idleLimitMs(m) == 600000);
    App woke;
    woke.restore(a.place());
    CHECK(woke.screen() == Screen::Books);
    m.adding.web.newest = books::idOf("New one.epub");
    CHECK(a.onButton({Button::Middle, Press::Hold}, m) == Action::StopAdding && a.screen() == Screen::Books);
    CHECK(a.onButton({Button::Middle, Press::Tap}, m) == Action::OpenBook && a.bookRequest().id == books::idOf("New one.epub"));
    a.show(Screen::AddBooks);
    a.onButton({Button::Power, Press::Hold}, m);
    CHECK(a.onButton({Button::Middle, Press::Tap}, m) == Action::StopAdding && a.screen() == Screen::Home);
    m.shelf = nullptr;  // no books yet: it is the only thing to choose
    App none;
    none.show(Screen::Books);
    none.onButton({Button::Down, Press::Tap}, m);
    CHECK(none.onButton({Button::Middle, Press::Tap}, m) == Action::StartAdding);
}

void testBooks() {
    testBookWeb();
    testInflate();
    testHtml();
    testEpub();
    testMarkdownBook();
    testShelf();
    for (int size = 0; size < kTextSizes; size++) {
        readThrough("a.epub", zipped(sampleBook(size & 1)), size);
        readThrough("n.md", "# T\nIntro\n## A\n" + words(3000) + "\n- [ ] x\n\n---\n## B\n### C\n" + words(500), size);
    }
    // The place stays the same when the text size changes.
    Reader reader([](const std::string&) { return memorySource(sampleEpub()); });
    const Reading big = reader.open({1, 1, 2, 4000, -1}, "a.epub", 3), small = reader.open({1, 2, 2, 4000, -1}, "a.epub", 0);
    const auto has = [](const Reading& r) {
        const int page = r.part->pageAt(r.offset);
        return r.part->text.substr(r.part->start(page), r.part->end(page) - r.part->start(page)).find(r.part->text.substr(r.offset, 8)) != std::string::npos;
    };
    CHECK(has(big) && has(small) && big.part->text.substr(4000, 8) == small.part->text.substr(4000, 8));
    // Real books, if there are any: INKPAD_BOOKS=folder
    if (const char* folder = getenv("INKPAD_BOOKS"))
        if (DIR* d = opendir(folder)) {
            while (const dirent* e = readdir(d)) {
                const std::string name = e->d_name;
                if (!books::isBook(name)) continue;
                std::string data;
                FILE* f = fopen((std::string(folder) + "/" + name).c_str(), "rb");
                CHECK(f);
                char b[65536];
                while (const size_t n = fread(b, 1, sizeof b, f)) data.append(b, n);
                fclose(f);
                readThrough(name, data, 1, true);
            }
            closedir(d);
        }
}
