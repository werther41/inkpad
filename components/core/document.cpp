#include "core/document.h"
#include <algorithm>
#include "core/text.h"
#include "notes/library.h"

namespace {
constexpr int M = 24, kTop = 86, kBottom = kHeight - 62, kMaxPages = 2000;
int stepOf(const Font& f) { return (f.ascent + f.descent) * 21 / 20; }
const Font* const kHeadFonts[kTextSizes] = {&fonts::b26, &fonts::b30, &fonts::b34, &fonts::b42};

class Layout {
public:
    explicit Layout(Document& d) : d_(d) { d_.pages.emplace_back(); }
    void gap(int px) {
        if (!d_.pages.back().empty()) y_ += px;
    }
    // Keeps `together` pixels on one page, so a heading isn't left alone at the bottom.
    void add(const std::string& text, const Font& f, int indent = 0, DocLine::Mark mark = DocLine::None, bool quote = false, int together = 0) {
        const int step = stepOf(f), x = M + indent;
        if (y_ + step + together > kBottom) page();
        for (const auto& l : wrapText(text, f, kWidth - M - x)) {
            if (y_ + step > kBottom) page();
            if (full_) return;
            DocLine line;
            line.x = static_cast<int16_t>(x);
            line.y = static_cast<int16_t>(y_ + step / 2);
            line.font = &f;
            line.text = l;
            line.mark = mark;
            line.quote = quote;
            line.step = static_cast<int16_t>(step);
            d_.pages.back().push_back(std::move(line));
            mark = DocLine::None;
            y_ += step;
        }
    }
    void rule() {
        if (y_ + 24 > kBottom) page();
        if (full_) return;
        DocLine line;
        line.x = M;
        line.y = static_cast<int16_t>(y_ + 12);
        line.font = &fonts::r26;
        line.mark = DocLine::Rule;
        d_.pages.back().push_back(line);
        y_ += 24;
    }
    bool full() const { return full_; }

private:
    void page() {
        if (d_.pages.back().empty()) return;
        if (static_cast<int>(d_.pages.size()) >= kMaxPages) {
            full_ = true;
            return;
        }
        d_.pages.emplace_back();
        y_ = kTop - 22;
    }
    Document& d_;
    int y_ = kTop - 22;
    bool full_ = false;
};

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
bool isRule(const std::string& s) {
    if (s.size() < 3 || (s[0] != '-' && s[0] != '*' && s[0] != '_')) return false;
    int n = 0;
    for (char c : s) {
        if (c != s[0] && c != ' ') return false;
        n += c == s[0];
    }
    return n >= 3;
}
}  // namespace

const Font* const kBodyFonts[kTextSizes] = {&fonts::r26, &fonts::r30, &fonts::r34, &fonts::r38};

std::shared_ptr<const Document> layoutNote(int64_t id, const std::string& path, const std::string& changed, const std::string& s, int size) {
    auto d = std::make_shared<Document>();
    size = std::clamp(size, 0, kTextSizes - 1);
    d->id = id;
    d->size = size;
    d->title = notes::titleOf(path);
    d->folder = notes::folderOf(path);
    const Font &body = *kBodyFonts[size], &head = *kHeadFonts[size];
    const int half = stepOf(body) / 2, mark = body.ascent + 10;
    Layout out(*d);
    out.add(d->title, fonts::b42);
    if (!changed.empty()) out.add(changed, fonts::r22);
    out.gap(12);

    std::string para;
    bool code = false, quoted = false;
    const auto flush = [&] {
        if (para.empty()) return;
        out.add(notes::plain(para), body, quoted ? 22 : 0, DocLine::None, quoted);
        out.gap(half);
        para.clear();
    };
    bool inList = false;
    for (size_t from = notes::bodyStart(s); from < s.size() && !out.full();) {
        size_t end = s.find('\n', from);
        if (end == std::string::npos) end = s.size();
        const std::string raw = s.substr(from, end - from), l = trimmed(raw);
        from = end + 1;
        if (l.compare(0, 3, "```") == 0 || l.compare(0, 3, "~~~") == 0) {
            flush();
            code = !code;
            if (!code) out.gap(half);
            continue;
        }
        if (code) {
            out.add(l.empty() ? " " : raw, fonts::r26, 12);
            continue;
        }
        if (l.empty()) {
            flush();
            if (inList) out.gap(half);
            inList = false;
            continue;
        }
        if (l[0] == '#') {
            const size_t t = l.find_first_not_of('#');
            if (t != std::string::npos && t <= 6 && l[t] == ' ') {
                flush();
                out.gap(half / 2);
                const Font& f = t <= 2 ? head : *(size ? kHeadFonts[size - 1] : &fonts::b24);
                out.add(notes::plain(trimmed(l.substr(t))), f, 0, DocLine::None, false, stepOf(body));
                out.gap(4);
                inList = false;
                continue;
            }
        }
        if (isRule(l)) {
            flush();
            out.rule();
            continue;
        }
        if (l[0] == '|') {  // a table: one line per row
            flush();
            std::string row = l.substr(1);
            if (!row.empty() && row.back() == '|') row.pop_back();
            if (row.find_first_not_of(" -:|") == std::string::npos) continue;
            std::string shown;
            for (char c : notes::plain(row)) shown += c == '|' ? "·" : std::string(1, c);
            out.add(trimmed(shown), body);
            continue;
        }
        const bool quote = l[0] == '>';
        if (quote != quoted) flush();
        quoted = quote;
        if (quote) {
            const std::string q = trimmed(l.substr(1));
            if (q.empty()) flush();
            else para += (para.empty() ? "" : " ") + q;
            continue;
        }
        // Lists
        size_t t = 0;
        std::string number;
        if (l.size() > 1 && (l[0] == '-' || l[0] == '*' || l[0] == '+') && (l[1] == ' ' || l[1] == '\t')) t = 2;
        else {
            size_t n = 0;
            while (n < l.size() && n < 9 && isdigit(static_cast<unsigned char>(l[n]))) n++;
            if (n && n + 1 < l.size() && (l[n] == '.' || l[n] == ')') && l[n + 1] == ' ') {
                number = l.substr(0, n + 1) + " ";
                t = n + 2;
            }
        }
        if (t) {
            flush();
            int depth = 0;
            for (char c : raw) {
                if (c == '\t') depth += 4;
                else if (c == ' ') depth++;
                else break;
            }
            depth = std::min(depth / 2, 4);
            std::string item = trimmed(l.substr(t));
            DocLine::Mark m = number.empty() ? DocLine::Bullet : DocLine::None;
            if (item.size() >= 3 && item[0] == '[' && item[2] == ']' && (item.size() == 3 || item[3] == ' ')) {
                m = item[1] == ' ' ? DocLine::Open : DocLine::Done;
                item = trimmed(item.substr(3));
                number.clear();
            }
            out.add(number + notes::plain(item), body, depth * 24 + (m == DocLine::None ? 0 : m == DocLine::Bullet ? 28 : mark + 6), m);
            out.gap(4);
            inList = true;
            continue;
        }
        if (inList && (raw[0] == ' ' || raw[0] == '\t')) {  // more of the item above
            out.add(notes::plain(l), body, 28);
            continue;
        }
        inList = false;
        para += (para.empty() ? "" : " ") + l;
        if (raw.size() > 1 && raw[raw.size() - 1] == ' ' && raw[raw.size() - 2] == ' ') para += "\n";
        if (para.size() > 16 * 1024) flush();
    }
    flush();
    if (out.full()) d->pages.back().clear(), d->pages.back().push_back({M, kTop, &fonts::r26, "This note is too long to show the rest."});
    if (d->pages.size() > 1 && d->pages.back().empty()) d->pages.pop_back();
    return d;
}

void checkbox(Canvas& c, int x, int y, int side, bool done, bool black) {
    const int top = y - side / 2;
    c.fill(x, top, side, side, black);
    c.fill(x + 3, top + 3, side - 6, side - 6, !black);
    if (!done) return;
    c.line(x + side / 5 + 1, y + 1, x + side * 2 / 5 + 1, y + side / 4, 3, black);
    c.line(x + side * 2 / 5 + 1, y + side / 4, x + side - side / 5 - 1, y - side / 4, 3, black);
}

void drawPage(Canvas& c, const std::vector<DocLine>& page) {
    for (const auto& l : page) {
        const int side = l.font->ascent + 2;
        switch (l.mark) {
            case DocLine::Bullet: c.fill(l.x - 20, l.y - 3, 8, 8); break;
            case DocLine::Open:
            case DocLine::Done: checkbox(c, l.x - side - 12, l.y, side, l.mark == DocLine::Done); break;
            case DocLine::Rule: c.fill(M, l.y, kWidth - 2 * M, 2); break;
            case DocLine::None: break;
        }
        if (l.quote) c.fill(M, l.y - l.step / 2, 6, l.step);
        c.text(l.x, l.y, l.text, *l.font);
    }
}
