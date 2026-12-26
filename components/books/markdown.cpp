#include <algorithm>
#include <cctype>
#include "books/block.h"
#include "notes/library.h"

namespace {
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

Blocks markdownBlocks(const std::string& s) {
    Blocks out;
    const auto add = [&](Block::Kind k, std::string text, uint8_t after = 0) -> Block& {
        Block b;
        b.kind = k;
        b.text = std::move(text);
        b.after = after;
        out.list.push_back(std::move(b));
        return out.list.back();
    };
    const auto half = [&] {
        if (!out.list.empty()) out.list.back().after = static_cast<uint8_t>(std::min(out.list.back().after + Block::Half, 200));
    };
    std::string para;
    bool code = false, quoted = false, inList = false;
    const auto flush = [&] {
        if (para.empty()) return;
        add(Block::Text, notes::plain(para), Block::Half).quote = quoted;
        para.clear();
    };
    for (size_t from = notes::bodyStart(s); from < s.size();) {
        size_t end = s.find('\n', from);
        if (end == std::string::npos) end = s.size();
        const std::string raw = s.substr(from, end - from), l = trimmed(raw);
        from = end + 1;
        if (l.compare(0, 3, "```") == 0 || l.compare(0, 3, "~~~") == 0) {
            flush();
            code = !code;
            if (!code) half();
            continue;
        }
        if (code) {
            add(Block::Code, l.empty() ? " " : raw);
            continue;
        }
        if (l.empty()) {
            flush();
            if (inList) half();
            inList = false;
            continue;
        }
        if (l[0] == '#') {
            const size_t t = l.find_first_not_of('#');
            if (t != std::string::npos && t <= 6 && l[t] == ' ') {
                flush();
                add(Block::Heading, notes::plain(trimmed(l.substr(t))), Block::Small).level = static_cast<uint8_t>(t);
                inList = false;
                continue;
            }
        }
        if (isRule(l)) {
            flush();
            add(Block::Rule, "");
            continue;
        }
        if (l[0] == '|') {  // a table: one line per row
            flush();
            std::string row = l.substr(1);
            if (!row.empty() && row.back() == '|') row.pop_back();
            if (row.find_first_not_of(" -:|") == std::string::npos) continue;
            std::string shown;
            for (char c : notes::plain(row)) shown += c == '|' ? "·" : std::string(1, c);
            add(Block::Row, trimmed(shown));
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
            std::string item = trimmed(l.substr(t));
            Block::Mark m = number.empty() ? Block::Bullet : Block::None;
            if (item.size() >= 3 && item[0] == '[' && item[2] == ']' && (item.size() == 3 || item[3] == ' ')) {
                m = item[1] == ' ' ? Block::Open : Block::Done;
                item = trimmed(item.substr(3));
                number.clear();
            }
            Block& b = add(Block::Item, number + notes::plain(item), Block::Small);
            b.level = static_cast<uint8_t>(std::min(depth / 2, 4));
            b.mark = m;
            inList = true;
            continue;
        }
        if (inList && (raw[0] == ' ' || raw[0] == '\t')) {  // more of the item above
            add(Block::More, notes::plain(l)).level = 0;
            continue;
        }
        inList = false;
        para += (para.empty() ? "" : " ") + l;
        if (raw.size() > 1 && raw[raw.size() - 1] == ' ' && raw[raw.size() - 2] == ' ') para += "\n";
        if (para.size() > 16 * 1024) flush();
    }
    flush();
    return out;
}
