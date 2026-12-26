#include "books/book.h"
#include <algorithm>
#include <map>
#include "markup.h"
#include "notes/library.h"

namespace books {
namespace {
constexpr size_t kLongest = 384 * 1024;     // of one section
constexpr size_t kMaxFile = 32 * 1024 * 1024, kMaxList = 2 * 1024 * 1024, kMaxSections = 5000, kMaxChapters = 3000;
constexpr const char* kDamaged = "This book is damaged, or isn't a book inkpad can read.";
constexpr const char* kProtected = "This book is copy-protected, so inkpad can't open it.";

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return s;
}
bool ends(const std::string& s, const char* with) {
    const std::string w = with;
    return s.size() >= w.size() && lower(s.substr(s.size() - w.size())) == w;
}
std::string folder(const std::string& path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? "" : path.substr(0, slash + 1);
}

// A link inside the book, as seen from a file in it: the file it points to, and the place there.
std::string follow(const std::string& from, std::string link, std::string* anchor = nullptr) {
    if (const size_t hash = link.find('#'); hash != std::string::npos) {
        if (anchor) *anchor = link.substr(hash + 1);
        link.resize(hash);
        if (link.empty()) return from;
    }
    std::string s;
    const auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; };
    for (size_t i = 0; i < link.size(); i++) {
        if (link[i] == '%' && i + 2 < link.size() && hex(link[i + 1]) >= 0 && hex(link[i + 2]) >= 0) s += static_cast<char>(hex(link[i + 1]) * 16 + hex(link[i + 2])), i += 2;
        else s += link[i];
    }
    s = !s.empty() && s[0] == '/' ? s.substr(1) : folder(from) + s;
    std::vector<std::string> parts;
    for (size_t at = 0; at <= s.size();) {
        const size_t end = std::min(s.find('/', at), s.size());
        const std::string p = s.substr(at, end - at);
        if (p == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!p.empty() && p != ".") parts.push_back(p);
        at = end + 1;
    }
    std::string out;
    for (const auto& p : parts) out += (out.empty() ? "" : "/") + p;
    return out;
}

bool load(Source& s, const Zip& z, const std::string& name, std::string& out) {
    const Zip::Entry* e = z.find(name);
    if (!e || e->size > kMaxList || !z.read(s, *e, out)) return false;
    out = toUtf8(std::move(out));
    return true;
}

bool isProtected(Source& s, const Zip& z) {
    std::string x, method;
    if (!load(s, z, "META-INF/encryption.xml", x)) return z.find("META-INF/encryption.xml") != nullptr;
    Markup m(x);
    for (Token t; m.next(t);) {
        if (t.kind != Token::Open) continue;
        if (t.name == "encryptionmethod") method = attribute(t.body, "Algorithm");
        if (t.name != "cipherreference") continue;
        // Scrambled fonts are common and don't matter here.
        if (method == "http://www.idpf.org/2008/embedding" || method == "http://ns.adobe.com/pdf/enc#RC") continue;
        const std::string uri = attribute(t.body, "URI");
        if (ends(uri, "html") || ends(uri, ".htm") || ends(uri, ".xml") || ends(uri, ".opf") || ends(uri, ".ncx")) return true;
    }
    return false;
}

struct Item {
    std::string file, type, properties;
};
struct Package {
    std::string title, author, contents, oldContents;  // the last two are the table of contents, new and old style
    std::vector<std::string> spine;
};

std::string package(Source& s, const Zip& z, Package& p, bool all) {
    std::string x, file;
    if (!load(s, z, "META-INF/container.xml", x)) return kDamaged;
    {
        Markup m(x);
        for (Token t; file.empty() && m.next(t);)
            if (t.kind == Token::Open && t.name == "rootfile") file = follow("", attribute(t.body, "full-path"));
    }
    if (isProtected(s, z)) return kProtected;
    if (!load(s, z, file, x)) return kDamaged;
    std::map<std::string, Item> items;
    std::string ncx, inside;
    bool authorKnown = false;
    Markup m(x);
    for (Token t; m.next(t);) {
        if (t.kind == Token::Open) {
            inside = t.empty ? "" : t.name;
            if (t.name == "creator") {
                // Only the first author, unless a later one is marked as the author and the first wasn't.
                const bool marked = attribute(t.body, "role") == "aut";
                if (!p.author.empty() && (authorKnown || !marked)) inside.clear();
                else p.author.clear(), authorKnown = marked;
            } else if (t.name == "title" && !p.title.empty()) inside.clear();
            else if (t.name == "manifest" && !all) break;
            else if (t.name == "item") {
                Item i = {follow(file, attribute(t.body, "href")), lower(attribute(t.body, "media-type")), attribute(t.body, "properties")};
                if ((" " + i.properties + " ").find(" nav ") != std::string::npos) p.contents = i.file;
                if (i.type == "application/x-dtbncx+xml") p.oldContents = i.file;
                items[attribute(t.body, "id")] = std::move(i);
            } else if (t.name == "spine") ncx = attribute(t.body, "toc");
            else if (t.name == "itemref" && p.spine.size() < kMaxSections) {
                const auto it = items.find(attribute(t.body, "idref"));
                if (it == items.end()) continue;
                const Item& i = it->second;
                if (i.type.find("html") != std::string::npos || i.type == "text/x-oeb1-document" || ends(i.file, "html") || ends(i.file, ".htm")) p.spine.push_back(i.file);
            }
        } else if (t.kind == Token::Close) {
            inside.clear();
        } else if (inside == "title") p.title += plainText(t);
        else if (inside == "creator") p.author += plainText(t);
    }
    if (const auto it = items.find(ncx); it != items.end() && !ncx.empty()) p.oldContents = it->second.file;
    p.title = tidy(p.title), p.author = tidy(p.author);
    return "";
}

struct Link {
    std::string title, file, anchor;
    int depth;
};

std::vector<Link> newContents(const std::string& x, const std::string& file) {
    std::vector<Link> out;
    Markup m(x);
    int depth = -1, inside = 0;
    bool link = false;
    for (Token t; m.next(t);) {
        if (t.name == "nav") {
            if (t.kind == Token::Close && inside) break;
            if (t.kind == Token::Open && (" " + attribute(t.body, "type") + " ").find(" toc ") != std::string::npos) inside = 1;
        }
        if (!inside) continue;
        if (t.name == "ol") depth += t.kind == Token::Open ? 1 : -1;
        if (t.name == "a") {
            link = t.kind == Token::Open && !t.empty;
            if (link) {
                Link l{"", "", "", std::max(0, depth)};
                l.file = follow(file, attribute(t.body, "href"), &l.anchor);
                out.push_back(std::move(l));
            }
        }
        if (t.kind == Token::Text && link) out.back().title += plainText(t);
        if (out.size() > kMaxChapters) break;
    }
    return out;
}

std::vector<Link> oldContents(const std::string& x, const std::string& file) {
    std::vector<Link> out;
    std::vector<size_t> open;  // points that are open now
    Markup m(x);
    bool map = false, title = false;
    for (Token t; m.next(t);) {
        if (t.name == "navmap") map = t.kind == Token::Open;
        if (!map) continue;
        if (t.name == "navpoint") {
            if (t.kind == Token::Close) {
                if (!open.empty()) open.pop_back();
            } else if (!t.empty) {
                if (out.size() >= kMaxChapters) break;
                out.push_back({"", "", "", static_cast<int>(open.size())});
                open.push_back(out.size() - 1);
            }
        }
        if (t.name == "text") title = t.kind == Token::Open && !t.empty;
        if (open.empty()) continue;
        if (t.name == "content" && t.kind == Token::Open) out[open.back()].file = follow(file, attribute(t.body, "src"), &out[open.back()].anchor);
        if (t.kind == Token::Text && title) out[open.back()].title += plainText(t);
    }
    return out;
}

// Where to cut a long file: before a paragraph or heading, so nothing is split.
size_t boundary(const std::string& s, size_t from, bool markdown) {
    for (size_t i = from; i + 3 < s.size(); i++) {
        if (markdown ? s[i] == '\n' && s[i + 1] == '\n' : s[i] == '<' && ((s[i + 1] | 32) == 'p' || (s[i + 1] | 32) == 'h' || (s[i + 1] | 32) == 'd') &&
                                                              (s[i + 2] == ' ' || s[i + 2] == '>' || (s[i + 2] >= '1' && s[i + 2] <= '6') || (s[i + 2] | 32) == 'i'))
            return i;
    }
    return std::string::npos;
}

bool get(Source& s, const Book& b, const Section& at, std::string& out) {
    if (!b.markdown) {
        const Zip::Entry* e = b.zip.find(at.file);
        return e && b.zip.read(s, *e, out, at.from, at.to);
    }
    out.assign(at.to - at.from, 0);
    if (s.read(at.from, out.data(), out.size()) == out.size()) return true;
    out.clear();
    return false;
}

// Adds sections for from..to, which are one piece if short enough.
void split(Source& s, Book& b, const std::string& file, size_t from, size_t to) {
    while (to - from > kLongest + kLongest / 4) {
        std::string near;
        const size_t want = from + kLongest;
        size_t cut = std::string::npos;
        if (get(s, b, {file, static_cast<uint32_t>(want), static_cast<uint32_t>(std::min(want + 65536, to))}, near)) cut = boundary(near, 0, b.markdown);
        cut = cut == std::string::npos ? want : want + cut;
        if (cut >= to) break;
        b.sections.push_back({file, static_cast<uint32_t>(from), static_cast<uint32_t>(cut)});
        from = cut;
    }
    b.sections.push_back({file, static_cast<uint32_t>(from), static_cast<uint32_t>(to)});
}

std::string nameOf(const std::string& path) {
    std::string s = path.substr(path.rfind('/') + 1);
    return s.substr(0, s.rfind('.'));
}

std::string openMarkdown(Source& s, const std::string& path, Book& b) {
    const int64_t size = s.size();
    if (size < 0) return kDamaged;
    if (size > 4 * 1024 * 1024) return "This Markdown file is larger than 4 MB, which is too much for inkpad.";
    b.markdown = true;
    b.title = nameOf(path);
    std::string text(static_cast<size_t>(size), 0);
    if (s.read(0, text.data(), text.size()) != text.size()) return kDamaged;
    struct Head {
        size_t at;
        int level;
        std::string title;
    };
    std::vector<Head> heads;
    bool code = false;
    const size_t start = notes::bodyStart(text);
    for (size_t from = start; from < text.size();) {
        const size_t end = std::min(text.find('\n', from), text.size());
        size_t a = from;
        while (a < end && (text[a] == ' ' || text[a] == '\t')) a++;
        if (text.compare(a, 3, "```") == 0 || text.compare(a, 3, "~~~") == 0) code = !code;
        size_t t = a;
        while (t < end && text[t] == '#') t++;
        if (!code && t > a && t - a <= 3 && t < end && text[t] == ' ' && heads.size() < kMaxChapters)
            heads.push_back({from, static_cast<int>(t - a), tidy(notes::plain(text.substr(t, std::min<size_t>(end - t, 300))))});
        from = end + 1;
    }
    const auto count = [&](int level) { return std::count_if(heads.begin(), heads.end(), [&](const Head& h) { return h.level == level; }); };
    // A single first-level heading is the title of the book.
    const bool titled = !heads.empty() && heads[0].level == 1 && count(1) == 1;
    if (titled && !heads[0].title.empty()) b.title = heads[0].title;
    if (titled && heads.size() > 1) heads.erase(heads.begin());
    int top = 3;
    for (const auto& h : heads) top = std::min(top, h.level);
    heads.erase(std::remove_if(heads.begin(), heads.end(), [&](const Head& h) { return h.level > top + 1; }), heads.end());
    size_t from = start;
    for (size_t i = 0; i <= heads.size(); i++) {
        const size_t to = i < heads.size() ? heads[i].at : text.size();
        // A heading straight below another stays with it, and nothing but space before the first isn't a section.
        const size_t content = text.find_first_not_of(" \t\r\n", from);
        if (to > from && content < to) split(s, b, "", from, to);
        else if (i < heads.size() && i > 0) b.sections.push_back({"", static_cast<uint32_t>(from), static_cast<uint32_t>(to)});
        if (i < heads.size()) b.chapters.push_back({heads[i].title, "", static_cast<int>(b.sections.size()), heads[i].level - top});
        from = to;
    }
    if (b.sections.empty()) b.sections.push_back({"", 0, static_cast<uint32_t>(text.size())});
    for (auto& c : b.chapters) c.section = std::min<int>(c.section, b.sections.size() - 1);
    return "";
}
}  // namespace

uint64_t Book::before(int n) const {
    uint64_t sum = 0;
    for (int i = 0; i < n && i < static_cast<int>(sections.size()); i++) sum += sections[i].to - sections[i].from;
    return sum;
}

bool isBook(const std::string& p) {
    const std::string name = p.substr(p.rfind('/') + 1);
    return !name.empty() && name[0] != '.' && name[0] != '_' && (ends(p, ".epub") || ends(p, ".md") || ends(p, ".markdown"));
}

std::string details(Source& s, const std::string& path, std::string& title, std::string& author) {
    title = nameOf(path);
    author.clear();
    if (!ends(path, ".epub")) {
        Book b;
        const std::string error = openMarkdown(s, path, b);
        title = b.title.empty() ? title : b.title;
        return error;
    }
    Zip z;
    if (!z.open(s)) return kDamaged;
    Package p;
    const std::string error = package(s, z, p, false);
    if (!p.title.empty()) title = p.title;
    author = p.author;
    return error;
}

std::string open(Source& s, const std::string& path, Book& b) {
    b.sections.clear(), b.chapters.clear();
    if (!ends(path, ".epub")) return openMarkdown(s, path, b);
    b.markdown = false;
    if (!b.zip.open(s)) return kDamaged;
    Package p;
    if (const std::string error = package(s, b.zip, p, true); !error.empty()) return error;
    b.title = p.title.empty() ? nameOf(path) : p.title;
    b.author = p.author;
    std::map<std::string, int> first;  // section where each file begins
    bool cut = false;
    for (const auto& f : p.spine) {
        const Zip::Entry* e = b.zip.find(f);
        if (!e || e->size > kMaxFile || first.count(f)) continue;
        const int at = static_cast<int>(b.sections.size());
        first[f] = at;
        split(s, b, f, 0, e->size);
        cut |= static_cast<int>(b.sections.size()) > at + 1;
    }
    if (b.sections.empty()) return kDamaged;

    std::string x;
    std::vector<Link> links;
    if (!p.contents.empty() && load(s, b.zip, p.contents, x)) links = newContents(x, p.contents);
    if (links.empty() && !p.oldContents.empty() && load(s, b.zip, p.oldContents, x)) links = oldContents(x, p.oldContents);
    x.clear();
    for (auto& l : links) {
        const auto it = first.find(l.file);
        const std::string title = tidy(l.title);
        if (it == first.end() || title.empty()) continue;
        b.chapters.push_back({title, l.anchor, it->second, l.depth});
    }
    if (cut) {  // find out in which piece of a long file each chapter begins
        std::map<std::pair<std::string, std::string>, int> places;
        for (int i = 0; i < static_cast<int>(b.sections.size()); i++) {
            const Section& sec = b.sections[i];
            const Zip::Entry* e = b.zip.find(sec.file);
            if (!e || (sec.from == 0 && sec.to == e->size)) continue;
            Blocks blocks;
            if (!read(s, b, i, blocks).empty()) continue;
            for (auto& a : blocks.anchors) places.insert({{sec.file, std::move(a.first)}, i});
        }
        for (auto& c : b.chapters)
            if (const auto it = places.find({b.sections[c.section].file, c.anchor}); it != places.end()) c.section = it->second;
    }
    std::stable_sort(b.chapters.begin(), b.chapters.end(), [](const Chapter& a, const Chapter& c) { return a.section < c.section; });
    return "";
}

std::string read(Source& s, const Book& b, int section, Blocks& out) {
    out = {};
    if (section < 0 || section >= static_cast<int>(b.sections.size())) return kDamaged;
    std::string x;
    if (!get(s, b, b.sections[section], x)) return "This part of the book is damaged.";
    if (b.markdown) {
        out = markdownBlocks(x);
        for (auto& k : out.list) {
            if (k.kind == Block::Code) continue;
            const bool numbered = k.kind == Block::Item;
            std::string t = tidy(k.text);
            if (!t.empty() || numbered) k.text = std::move(t);
        }
        return "";
    }
    out = htmlBlocks(toUtf8(std::move(x)));
    return "";
}
}  // namespace books
