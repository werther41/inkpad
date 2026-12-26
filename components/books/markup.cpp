#include "markup.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include "books/block.h"

namespace {
bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
char low(char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); }
bool letter(char c) { return low(c) >= 'a' && low(c) <= 'z'; }

void put(std::string& out, uint32_t c) {
    if (c < 0x80) out += static_cast<char>(c);
    else if (c < 0x800) out += static_cast<char>(0xC0 | c >> 6), out += static_cast<char>(0x80 | (c & 63));
    else if (c < 0x10000) out += static_cast<char>(0xE0 | c >> 12), out += static_cast<char>(0x80 | (c >> 6 & 63)), out += static_cast<char>(0x80 | (c & 63));
    else out += static_cast<char>(0xF0 | c >> 18), out += static_cast<char>(0x80 | (c >> 12 & 63)), out += static_cast<char>(0x80 | (c >> 6 & 63)), out += static_cast<char>(0x80 | (c & 63));
}

// Windows-1252 differs from Unicode only here.
constexpr uint16_t k1252[32] = {0x20AC, 0, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0, 0x17D, 0,
                                0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0, 0x17E, 0x178};

// Names of the letters 0xA0 to 0xFF, in order.
constexpr const char* kLatin =
    "nbsp iexcl cent pound curren yen brvbar sect uml copy ordf laquo not shy reg macr deg plusmn sup2 sup3 acute micro para middot cedil sup1 ordm raquo "
    "frac14 frac12 frac34 iquest Agrave Aacute Acirc Atilde Auml Aring AElig Ccedil Egrave Eacute Ecirc Euml Igrave Iacute Icirc Iuml ETH Ntilde Ograve "
    "Oacute Ocirc Otilde Ouml times Oslash Ugrave Uacute Ucirc Uuml Yacute THORN szlig agrave aacute acirc atilde auml aring aelig ccedil egrave eacute "
    "ecirc euml igrave iacute icirc iuml eth ntilde ograve oacute ocirc otilde ouml divide oslash ugrave uacute ucirc uuml yacute thorn yuml ";
struct Named {
    const char* name;
    uint16_t code;
};
constexpr Named kNamed[] = {{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"ndash", 0x2013}, {"mdash", 0x2014}, {"horbar", 0x2015},
                            {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"sbquo", 0x201A}, {"ldquo", 0x201C}, {"rdquo", 0x201D}, {"bdquo", 0x201E}, {"dagger", 0x2020},
                            {"Dagger", 0x2021}, {"bull", 0x2022}, {"hellip", 0x2026}, {"prime", 0x2032}, {"Prime", 0x2033}, {"lsaquo", 0x2039}, {"rsaquo", 0x203A},
                            {"euro", 0x20AC}, {"trade", 0x2122}, {"minus", 0x2212}, {"OElig", 0x152}, {"oelig", 0x153}, {"Scaron", 0x160}, {"scaron", 0x161},
                            {"Yuml", 0x178}, {"ensp", 0x2002}, {"emsp", 0x2003}, {"thinsp", 0x2009}, {"zwnj", 0x200C}, {"zwj", 0x200D}, {"larr", 0x2190}, {"rarr", 0x2192},
                            {"hearts", 0x2665}, {"ne", 0x2260}, {"le", 0x2264}, {"ge", 0x2265}, {"frasl", 0x2044}};

uint32_t named(std::string_view n) {
    for (const auto& e : kNamed)
        if (n == e.name) return e.code;
    uint32_t code = 0xA0;
    for (const char* p = kLatin; *p; code++) {
        const char* end = strchr(p, ' ');
        if (n == std::string_view(p, end - p)) return code;
        p = end + 1;
    }
    return 0;
}

// Letter plus a separate accent, as some books are written, to the one letter the fonts have.
uint32_t compose(uint32_t base, uint32_t accent) {
    static constexpr struct { uint16_t accent; const char* from; const char16_t* to; } k[] = {
        {0x300, "AEIOUaeiou", u"ÀÈÌÒÙàèìòù"}, {0x301, "AEIOUYaeiouyCcNnSsZz", u"ÁÉÍÓÚÝáéíóúýĆćŃńŚśŹź"}, {0x302, "AEIOUaeiou", u"ÂÊÎÔÛâêîôû"},
        {0x303, "ANOano", u"ÃÑÕãñõ"},          {0x304, "AEIOUaeiou", u"ĀĒĪŌŪāēīōū"},                       {0x308, "AEIOUaeiouy", u"ÄËÏÖÜäëïöüÿ"},
        {0x30A, "Aa", u"Åå"},                  {0x30C, "CcSsZzEeRr", u"ČčŠšŽžĚěŘř"},                       {0x327, "CcSs", u"ÇçŞş"}};
    if (base < 0x80)
        for (const auto& e : k)
            if (e.accent == accent)
                if (const char* p = strchr(e.from, static_cast<int>(base)); p && *p) return e.to[p - e.from];
    return 0;
}

// What to show for a letter the fonts don't have. "" means nothing.
const char* instead(uint32_t c) {
    if ((c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000 || c == 0xA0 || c == 0x2028 || c == 0x2029) return " ";
    if (c == 0xAD || (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x2064) || c == 0xFEFF || (c >= 0x300 && c <= 0x36F) ||
        (c >= 0xFE00 && c <= 0xFE0F) || c < 0x20 || (c >= 0x7F && c < 0xA0))
        return "";
    switch (c) {
        case 0x2010: case 0x2011: return "-";
        case 0x2012: return "–";
        case 0x2015: case 0x2E3A: return "—";
        case 0x201B: return "‘";
        case 0x2032: return "'";
        case 0x2033: return "\"";
        case 0x2021: return "††";
        case 0x2039: return "<";
        case 0x203A: return ">";
        case 0x2044: return "/";
        case 0x2190: return "<-";
        case 0x2192: return "->";
        case 0x2260: return "!=";
        case 0x2264: return "<=";
        case 0x2265: return ">=";
        case 0x192: return "f";
        case 0xFB00: return "ff";
        case 0xFB01: return "fi";
        case 0xFB02: return "fl";
        case 0xFB03: return "ffi";
        case 0xFB04: return "ffl";
        case 0x2042: return "***";
        case 0x2217: case 0x2605: case 0x2606: case 0x2731: case 0x273B: return "*";
        case 0x25A0: case 0x25AA: case 0x25CF: case 0x25E6: case 0x2043: case 0x2219: case 0x2666: case 0x2767: return "•";
        default: return nullptr;
    }
}

uint32_t take(std::string_view s, size_t& pos) {  // like nextChar in core
    const uint8_t b = static_cast<uint8_t>(s[pos++]);
    if (b < 0x80) return b;
    int extra = b >= 0xF0 && b < 0xF8 ? 3 : b >= 0xE0 && b < 0xF0 ? 2 : b >= 0xC2 && b < 0xE0 ? 1 : 0;
    if (!extra) return 0xFFFD;
    uint32_t c = b & (0x3F >> extra);
    while (extra--) {
        if (pos >= s.size() || (static_cast<uint8_t>(s[pos]) & 0xC0) != 0x80) return 0xFFFD;
        c = c << 6 | (static_cast<uint8_t>(s[pos++]) & 0x3F);
    }
    return c;
}

// Adds text to a line: single spaces, and only letters that can be shown.
void addText(std::string& out, std::string_view s, bool exact) {
    for (size_t i = 0; i < s.size();) {
        if (space(s[i])) {
            if (exact) out += s[i] == '\n' ? '\n' : ' ';
            else if (!out.empty() && out.back() != ' ' && out.back() != '\n') out += ' ';
            i++;
            continue;
        }
        const uint32_t c = take(s, i);
        if (c < 0x7F && c >= 0x20) {
            out += static_cast<char>(c);
            continue;
        }
        if (c >= 0x300 && c <= 0x36F && !out.empty())
            if (const uint32_t one = compose(static_cast<uint8_t>(out.back()), c)) {
                out.pop_back();
                put(out, one);
                continue;
            }
        const char* p = instead(c);
        if (!p) put(out, c);
        else if (*p == ' ') {
            if (!out.empty() && out.back() != ' ' && out.back() != '\n') out += ' ';
        } else out += p;
    }
}
void trimEnd(std::string& s) {
    while (!s.empty() && space(s.back())) s.pop_back();
}
}  // namespace

bool Markup::next(Token& t) {
    t = {};
    while (at_ < s_.size()) {
        if (s_[at_] != '<' || at_ + 1 >= s_.size() || !(letter(s_[at_ + 1]) || strchr("/!?", s_[at_ + 1]))) {
            size_t end = at_ + 1;
            while (end < s_.size() && !(s_[end] == '<' && end + 1 < s_.size() && (letter(s_[end + 1]) || strchr("/!?", s_[end + 1])))) end++;
            t.kind = Token::Text;
            t.body = s_.substr(at_, end - at_);
            at_ = end;
            return true;
        }
        const std::string_view rest = s_.substr(at_);
        if (rest.substr(0, 4) == "<!--") {
            const size_t end = rest.find("-->", 4);
            at_ = end == std::string_view::npos ? s_.size() : at_ + end + 3;
            continue;
        }
        if (rest.substr(0, 9) == "<![CDATA[") {
            const size_t end = rest.find("]]>", 9);
            t.kind = Token::Text;
            t.exact = true;
            t.body = rest.substr(9, end == std::string_view::npos ? end : end - 9);
            at_ = end == std::string_view::npos ? s_.size() : at_ + end + 3;
            return true;
        }
        const bool other = rest[1] == '!' || rest[1] == '?', close = rest[1] == '/';
        size_t i = close ? 2 : 1;
        const size_t name = i;
        while (i < rest.size() && !space(rest[i]) && rest[i] != '>' && rest[i] != '/') i++;
        const size_t nameEnd = i;
        char quote = 0;
        int inside = 0;  // <!DOCTYPE x [ <!ENTITY ...> ]>
        for (; i < rest.size(); i++) {
            const char c = rest[i];
            if (quote) quote = c == quote ? 0 : quote;
            else if (!close && (c == '"' || c == '\'')) quote = c;
            else if (other && c == '[') inside++;
            else if (other && c == ']') inside--;
            else if (c == '>' && inside <= 0) break;
        }
        if (i >= rest.size() && !other) {  // never closed: a stray quote. End it at the first '>' instead.
            i = std::min(rest.find('>', nameEnd), rest.size());
        }
        at_ += std::min(i + 1, rest.size());
        if (other) continue;
        std::string_view n = rest.substr(name, nameEnd - name);
        if (const size_t colon = n.rfind(':'); colon != std::string_view::npos) n = n.substr(colon + 1);
        for (char c : n.substr(0, 40)) t.name += low(c);
        t.kind = close ? Token::Close : Token::Open;
        t.body = rest.substr(nameEnd, i - nameEnd);
        if (!close && !t.body.empty() && t.body.back() == '/') t.empty = true, t.body.remove_suffix(1);
        return true;
    }
    return false;
}

void Markup::skipTo(const std::string& name) {
    while (at_ < s_.size()) {
        const size_t i = s_.find("</", at_);
        if (i == std::string_view::npos) break;
        at_ = i + 2;
        size_t k = 0;
        while (k < name.size() && at_ + k < s_.size() && low(s_[at_ + k]) == name[k]) k++;
        if (k < name.size()) continue;
        const size_t end = s_.find('>', at_);
        at_ = end == std::string_view::npos ? s_.size() : end + 1;
        return;
    }
    at_ = s_.size();
}

std::string attribute(std::string_view a, std::string_view name) {
    for (size_t i = 0; i < a.size();) {
        while (i < a.size() && (space(a[i]) || a[i] == '/')) i++;
        const size_t from = i;
        while (i < a.size() && !space(a[i]) && a[i] != '=') i++;
        std::string_view n = a.substr(from, i - from);
        while (i < a.size() && space(a[i])) i++;
        std::string_view v;
        if (i < a.size() && a[i] == '=') {
            i++;
            while (i < a.size() && space(a[i])) i++;
            const char q = i < a.size() && (a[i] == '"' || a[i] == '\'') ? a[i++] : 0;
            const size_t start = i;
            while (i < a.size() && (q ? a[i] != q : !space(a[i]))) i++;
            v = a.substr(start, i - start);
            if (q && i < a.size()) i++;
        } else if (n.empty()) {
            i++;
        }
        if (n.size() > name.size() && n[n.size() - name.size() - 1] == ':') n = n.substr(n.size() - name.size());
        if (n.size() == name.size() && std::equal(n.begin(), n.end(), name.begin(), [](char x, char y) { return low(x) == low(y); })) {
            std::string out;
            decodeText(v, out);
            return out;
        }
    }
    return "";
}

void decodeText(std::string_view s, std::string& out) {
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        const size_t end = s.substr(i, 12).find(';');
        uint32_t c = 0;
        if (end != std::string_view::npos && end > 1) {
            const std::string n(s.substr(i + 1, end - 1));
            if (n[0] == '#') c = static_cast<uint32_t>(low(n[1]) == 'x' ? strtoul(n.c_str() + 2, nullptr, 16) : strtoul(n.c_str() + 1, nullptr, 10));
            else c = named(n);
            if (c >= 0x80 && c < 0xA0) c = k1252[c - 0x80];
            if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) c = 0xFFFD;
        }
        if (!c) {
            out += '&';
            continue;
        }
        put(out, c);
        i += end;
    }
}

std::string plainText(const Token& t) {
    std::string s;
    if (t.exact) s = std::string(t.body);
    else decodeText(t.body, s);
    return s;
}

std::string tidy(const std::string& s) {
    std::string out;
    addText(out, s, false);
    trimEnd(out);
    return out;
}

std::string toUtf8(std::string s) {
    const auto at = [&](size_t i) { return static_cast<uint8_t>(s[i]); };
    if (s.size() >= 2 && ((at(0) == 0xFF && at(1) == 0xFE) || (at(0) == 0xFE && at(1) == 0xFF))) {
        const int hi = at(0) == 0xFF ? 1 : 0;
        std::string out;
        out.reserve(s.size() / 2 + 16);
        for (size_t i = 2; i + 1 < s.size(); i += 2) {
            uint32_t c = at(i + hi) << 8 | at(i + 1 - hi);
            if (c >= 0xD800 && c < 0xDC00 && i + 3 < s.size()) {
                const uint32_t d = at(i + 2 + hi) << 8 | at(i + 3 - hi);
                if (d >= 0xDC00 && d < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00), i += 2;
            }
            put(out, c >= 0xD800 && c < 0xE000 ? 0xFFFD : c);
        }
        return out;
    }
    std::string head = s.substr(0, 200);
    for (char& c : head) c = low(c);
    head.resize(std::min(head.find("?>"), head.size()));
    if (head.find("iso-8859-1") == std::string::npos && head.find("windows-1252") == std::string::npos) return s;
    std::string out;
    out.reserve(s.size() + s.size() / 16);
    for (char ch : s) {
        const uint8_t c = static_cast<uint8_t>(ch);
        put(out, c >= 0x80 && c < 0xA0 ? k1252[c - 0x80] ? k1252[c - 0x80] : 0xFFFD : c);
    }
    return out;
}

namespace {
bool oneOf(const std::string& n, std::initializer_list<const char*> list) {
    return std::any_of(list.begin(), list.end(), [&](const char* s) { return n == s; });
}

class Html {
public:
    explicit Html(const std::string& s) : in_(s) {}
    Blocks run() {
        Token t;
        while (in_.next(t)) {
            if (t.kind == Token::Text) text(t);
            else if (t.kind == Token::Open) open(t);
            else close(t.name);
        }
        finish();
        return std::move(out_);
    }

private:
    void text(const Token& t) {
        if (hidden_) return;
        const std::string s = plainText(t);
        if (up_) up_->append(s);
        else addText(b_.text, s, pre_ > 0);
    }
    // Ends the paragraph, if there is one.
    void finish() {
        if (up_) up_.reset();
        if (pre_) while (!b_.text.empty() && b_.text.back() == '\n') b_.text.pop_back();
        else trimEnd(b_.text);
        if (b_.text.find_first_not_of(" \n") != std::string::npos) {
            b_.quote = quote_ > 0;
            const bool item = b_.kind == Block::Item || b_.kind == Block::More;
            b_.after = b_.kind == Block::Row || b_.kind == Block::Heading || item ? Block::Small : Block::Half;
            const bool wasItem = item;
            out_.list.push_back(std::move(b_));
            b_ = {};
            // The rest of an item, after its first paragraph
            if (wasItem && lists_) b_.kind = Block::More;
        } else {
            b_.text.clear();
        }
        if (b_.kind == Block::Heading) b_ = {};
        if (pre_) b_.kind = Block::Code;
    }
    void spaceBelow() {
        if (!out_.list.empty()) out_.list.back().after |= Block::Half;
    }
    void open(const Token& t) {
        const std::string& n = t.name;
        if (hidden_) {
            if (!t.empty && !oneOf(n, {"br", "img", "hr", "input", "col", "meta", "link", "wbr"})) hidden_++;
            return;
        }
        if (oneOf(n, {"script", "style", "title"}) && !t.empty) return in_.skipTo(n);
        if (n == "br") {
            if (!b_.text.empty()) trimSpaces(), b_.text += '\n';
            return;
        }
        if (n == "img" || n == "image") {
            const std::string alt = tidy(attribute(t.body, "alt"));
            anchor(t);
            // Decorations have no description, or just say what they are.
            if (b_.text.empty() || !alt.empty()) addText(b_.text, alt.empty() || alt.size() > 300 ? "[Picture]" : "[Picture: " + alt + "]", false);
            return;
        }
        const bool block = oneOf(n, {"p", "div", "h1", "h2", "h3", "h4", "h5", "h6", "li", "blockquote", "pre", "hr", "tr", "section", "article", "figure", "figcaption", "caption", "dt", "dd",
                                     "dl", "table", "ul", "ol", "nav", "header", "footer", "aside", "body", "center", "address", "details", "summary", "main", "svg", "form"});
        if (block && !(b_.kind == Block::Item && b_.text.size() <= start_)) finish();  // keep the mark for the item's first paragraph
        if (!t.empty && n != "hr" && (hiddenBy(t) || oneOf(n, {"rt", "rp"}))) {
            hidden_ = 1;
            return;
        }
        anchor(t);
        if (n == "hr") {
            Block r;
            r.kind = Block::Rule;
            if (!out_.list.empty() && out_.list.back().kind != Block::Rule) out_.list.push_back(r);
            return;
        }
        if (t.empty) return;
        if (n[0] == 'h' && n.size() == 2 && n[1] >= '1' && n[1] <= '6') {
            b_ = {};
            b_.kind = Block::Heading;
            b_.level = static_cast<uint8_t>(n[1] - '0');
        } else if (n == "blockquote") quote_++;
        else if (n == "pre") pre_++, b_.kind = Block::Code;
        else if (n == "tr") b_ = {}, b_.kind = Block::Row;
        else if (n == "td" || n == "th") {
            if (!b_.text.empty()) trimSpaces(), b_.text += " · ";
        } else if (n == "ul" || n == "ol") {
            if (lists_ < kDeep) number_[lists_] = n == "ol" ? std::max(1, atoi(("0" + attribute(t.body, "start")).c_str())) : 0;
            lists_++;
        } else if (n == "li") {
            b_ = {};
            b_.kind = Block::Item;
            const int at = std::min(lists_, kDeep) - 1;
            b_.level = static_cast<uint8_t>(std::max(0, at));
            if (at >= 0 && number_[at]) b_.text = std::to_string(number_[at]++) + ". ";
            else b_.mark = Block::Bullet;
            start_ = b_.text.size();
        } else if (n == "dd") b_.kind = Block::More;
        else if (n == "a") link_++;
        else if (n == "sup") up_ = std::make_unique<std::string>();
    }
    void close(const std::string& n) {
        if (hidden_) return void(hidden_--);
        if (n == "sup" && up_) {
            const std::string s = tidy(*up_);
            up_.reset();
            const bool digits = !s.empty() && s.find_first_not_of("0123456789") == std::string::npos;
            // A footnote mark must not look like part of the word, nor a power like part of the number.
            const bool bracketed = !s.empty() && (s[0] == '[' || s[0] == '(' || s[0] == '*');
            addText(b_.text, link_ || noted_ ? (bracketed ? s : s.empty() ? s : "[" + s + "]") : digits ? "^" + s : s, false);
            noted_ = false;
            return;
        }
        if (n == "a") {
            if (link_) link_--;
            noted_ = up_ != nullptr;
            return;
        }
        if (oneOf(n, {"p", "div", "h1", "h2", "h3", "h4", "h5", "h6", "li", "blockquote", "pre", "tr", "section", "article", "figure", "figcaption", "caption", "dt", "dd", "dl", "table",
                      "ul", "ol", "nav", "header", "footer", "aside", "body", "center", "address", "svg", "main"})) {
            // An item that begins with its paragraph: keep the mark for the text still to come.
            if (b_.kind == Block::Item && b_.text.size() <= start_ && n != "li") return;
            finish();
        }
        if (n == "blockquote" && quote_) quote_--;
        else if (n == "pre" && pre_) pre_--, b_ = {};
        else if (n == "table") b_ = {}, spaceBelow();
        else if (n == "tr") b_ = {};
        else if (n == "li" || n == "dd") b_ = {};
        else if ((n == "ul" || n == "ol") && lists_) {
            b_ = {};
            if (!--lists_) spaceBelow();
            else b_.kind = Block::More;
        }
    }
    void trimSpaces() {
        while (!b_.text.empty() && b_.text.back() == ' ') b_.text.pop_back();
    }
    static bool hiddenBy(const Token& t) {
        if (t.body.empty()) return false;
        const std::string type = attribute(t.body, "type"), style = attribute(t.body, "style");
        if (type == "pagebreak" || attribute(t.body, "role") == "doc-pagebreak") return true;  // numbers of the paper pages
        const size_t d = style.find("display");
        return d != std::string::npos && style.find("none", d) != std::string::npos && style.find("none", d) < d + 14;
    }
    void anchor(const Token& t) {
        if (t.body.empty()) return;
        std::string id = attribute(t.body, "id");
        if (id.empty() && t.name == "a") id = attribute(t.body, "name");
        if (!id.empty()) out_.anchors.push_back({std::move(id), out_.list.size()});
    }
    static constexpr int kDeep = 5;
    Markup in_;
    Blocks out_;
    Block b_;
    size_t start_ = 0;  // length of an item's number
    int hidden_ = 0, quote_ = 0, pre_ = 0, lists_ = 0, link_ = 0;
    int number_[kDeep] = {};
    bool noted_ = false;
    std::unique_ptr<std::string> up_;  // inside <sup>
};
}  // namespace

Blocks htmlBlocks(const std::string& s) { return Html(s).run(); }
