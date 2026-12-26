#include "core/text.h"
#include <algorithm>

const Glyph* Font::find(uint32_t code) const {
    const Glyph* end = glyphs + count;
    const Glyph* g = std::lower_bound(glyphs, end, code, [](const Glyph& a, uint32_t c) { return a.code < c; });
    if (g != end && g->code == code) return g;
    return code == '?' ? nullptr : find('?');
}

uint32_t nextChar(const std::string& s, size_t& pos) {
    const uint8_t b = s[pos++];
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

int textWidth(const std::string& s, const Font& f) {
    int w = 0;
    for (size_t pos = 0; pos < s.size();)
        if (const Glyph* g = f.find(nextChar(s, pos))) w += g->advance;
    return w;
}

std::vector<std::string> wrapText(const std::string& s, const Font& f, int width) {
    std::vector<std::string> lines;
    std::string line;
    int used = 0;
    const int space = textWidth(" ", f);
    const auto finish = [&] {
        lines.push_back(line);
        line.clear();
        used = 0;
    };
    for (size_t pos = 0; pos < s.size();) {
        if (s[pos] == '\n') {
            finish();
            pos++;
            continue;
        }
        if (s[pos] == ' ') {
            pos++;
            continue;
        }
        // Measure the word only as far as a line can hold, so a huge one costs no more than a normal one.
        const size_t start = pos;
        int w = 0;
        while (pos < s.size() && s[pos] != ' ' && s[pos] != '\n') {
            size_t next = pos;
            const Glyph* g = f.find(nextChar(s, next));
            const int a = g ? g->advance : 0;
            if (pos > start && w + a > width) break;  // too wide for any line: split here
            w += a;
            pos = next;
        }
        if (!line.empty() && used + space + w > width) finish();
        if (!line.empty()) {
            line += ' ';
            used += space;
        }
        line.append(s, start, pos - start);
        used += w;
        if (pos < s.size() && s[pos] != ' ' && s[pos] != '\n') finish();  // the rest of a split word
    }
    if (!line.empty() || lines.empty()) lines.push_back(line);
    return lines;
}

std::string ellipsize(const std::string& s, const Font& f, int width) {
    if (textWidth(s, f) <= width) return s;
    std::string out;
    for (size_t pos = 0; pos < s.size();) {
        size_t from = pos;
        nextChar(s, pos);
        if (textWidth(out + s.substr(from, pos - from) + "…", f) > width) break;
        out += s.substr(from, pos - from);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + "…";
}
