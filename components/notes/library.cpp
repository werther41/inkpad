#include "notes/library.h"
#include <algorithm>
#include <cstdlib>
#include <map>

namespace notes {
namespace {
constexpr const char* kHeader = "inkpad-index 1\n";
std::string oneLine(std::string s) {
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 0x20) c = ' ';
    return s;
}
std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
bool lowerLess(const std::string& a, const std::string& b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) {
        return (x < 128 ? tolower(x) : x) < (y < 128 ? tolower(y) : y);
    });
}
}  // namespace

void Library::sort() {
    std::sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.changed != b.changed ? a.changed > b.changed : a.id > b.id; });
}

const Note* Library::find(int64_t id) const {
    for (const auto& n : notes)
        if (n.id == id) return &n;
    return nullptr;
}

std::vector<Folder> Library::folders() const {
    std::map<std::string, int> counts;
    for (const auto& n : notes) counts[folderOf(n.path)]++;
    std::vector<Folder> out;
    for (const auto& [path, count] : counts) out.push_back({path, count});
    std::sort(out.begin(), out.end(), [](const Folder& a, const Folder& b) { return lowerLess(a.path, b.path); });
    return out;
}

std::string Library::pack() const {
    std::string s = kHeader;
    for (const auto& n : notes)
        s += std::to_string(n.id) + '\t' + std::to_string(n.changed) + '\t' + std::to_string(n.stamp) + '\t' + std::to_string(n.version) + '\t' +
             oneLine(n.path) + '\t' + oneLine(n.excerpt) + '\n';
    return s + "end " + std::to_string(notes.size()) + '\n';
}

bool Library::unpack(const std::string& s, Library& out) {
    const std::string header = kHeader;
    if (s.compare(0, header.size(), header) != 0) return false;
    Library l;
    for (size_t from = header.size(), end; (end = s.find('\n', from)) != std::string::npos; from = end + 1) {
        if (s.compare(from, 4, "end ") == 0) {
            if (strtoull(s.c_str() + from + 4, nullptr, 10) != l.notes.size() || end + 1 != s.size()) return false;
            out = std::move(l);
            return true;
        }
        std::string field[6];
        size_t at = from;
        for (int i = 0; i < 6; i++) {
            size_t stop = i < 5 ? s.find('\t', at) : end;
            if (stop == std::string::npos || stop > end) return false;
            field[i] = s.substr(at, stop - at);
            at = stop + 1;
        }
        Note n{strtoll(field[0].c_str(), nullptr, 10), field[4], strtoll(field[1].c_str(), nullptr, 10), strtoll(field[2].c_str(), nullptr, 10),
               strtoll(field[3].c_str(), nullptr, 10), field[5]};
        if (n.id <= 0 || n.path.empty()) return false;
        l.notes.push_back(std::move(n));
    }
    return false;  // cut short
}

std::string titleOf(const std::string& path) {
    const size_t slash = path.rfind('/');
    std::string s = slash == std::string::npos ? path : path.substr(slash + 1);
    if (isMarkdown(s)) s.resize(s.size() - 3);
    return s;
}

std::string folderOf(const std::string& path) {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? "" : path.substr(0, slash);
}

bool isMarkdown(const std::string& p) {
    return p.size() > 3 && p[p.size() - 3] == '.' && tolower(p[p.size() - 2]) == 'm' && tolower(p[p.size() - 1]) == 'd';
}

std::vector<std::string> splitFolders(const std::string& setting) {
    std::vector<std::string> out;
    for (size_t from = 0; from <= setting.size();) {
        size_t end = setting.find(',', from);
        if (end == std::string::npos) end = setting.size();
        std::string f = trim(setting.substr(from, end - from));
        while (!f.empty() && f.back() == '/') f.pop_back();
        while (!f.empty() && f.front() == '/') f.erase(0, 1);
        if (!f.empty()) out.push_back(f);
        from = end + 1;
    }
    return out;
}

bool inFolders(const std::string& path, const std::vector<std::string>& folders) {
    return folders.empty() ||
           std::any_of(folders.begin(), folders.end(), [&](const std::string& f) { return path.compare(0, f.size() + 1, f + "/") == 0; });
}

std::string cutUtf8(const std::string& s, size_t bytes) {
    if (s.size() <= bytes) return s;
    while (bytes && (static_cast<unsigned char>(s[bytes]) & 0xC0) == 0x80) bytes--;
    return s.substr(0, bytes);
}

size_t bodyStart(const std::string& s) {
    if (s.compare(0, 4, "---\n") != 0 && s.compare(0, 5, "---\r\n") != 0) return 0;
    for (size_t from = s.find('\n') + 1; from < s.size();) {
        size_t end = s.find('\n', from);
        if (end == std::string::npos) end = s.size();
        if (trim(s.substr(from, std::min<size_t>(end - from, 8))) == "---" && end - from <= 5) return std::min(end + 1, s.size());
        from = end + 1;
    }
    return 0;  // never closed, so it isn't one
}

std::string plain(const std::string& s) {
    std::string out;
    const auto word = [](char c) { return isalnum(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) >= 128; };
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '\\' && i + 1 < s.size() && ispunct(static_cast<unsigned char>(s[i + 1]))) {
            out += s[i + 1];
            i += 2;
            continue;
        }
        if (c == '`') {  // code is kept exactly
            const size_t end = s.find('`', i + 1);
            if (end != std::string::npos) {
                out += s.substr(i + 1, end - i - 1);
                i = end + 1;
                continue;
            }
        }
        const bool image = c == '!' && i + 1 < s.size() && s[i + 1] == '[';
        const size_t open = image ? i + 1 : i;
        if (s[open] == '[') {
            if (open + 1 < s.size() && s[open + 1] == '[') {  // [[Note|shown]]
                const size_t end = s.find("]]", open + 2);
                if (end != std::string::npos) {
                    const std::string inside = s.substr(open + 2, end - open - 2);
                    const size_t bar = inside.find('|');
                    out += image ? "[" + titleOf(inside.substr(0, bar)) + "]" : bar == std::string::npos ? inside : inside.substr(bar + 1);
                    i = end + 2;
                    continue;
                }
            }
            const size_t mid = s.find("](", open);
            const size_t end = mid == std::string::npos ? mid : s.find(')', mid);
            if (end != std::string::npos && s.find('[', open + 1) > mid) {
                const std::string shown = s.substr(open + 1, mid - open - 1);
                out += image ? "[" + (shown.empty() ? "image" : shown) + "]" : plain(shown);
                i = end + 1;
                continue;
            }
        }
        if ((c == '*' || c == '~' || c == '=' || c == '_') && i + 1 < s.size() && s[i + 1] == c) {
            const size_t end = s.find(std::string(2, c), i + 2);
            if (end != std::string::npos && end > i + 2 && s[i + 2] != ' ') {
                out += plain(s.substr(i + 2, end - i - 2));
                i = end + 2;
                continue;
            }
        }
        if ((c == '*' || c == '_') && i + 1 < s.size() && s[i + 1] != ' ' && s[i + 1] != c && (c == '*' || i == 0 || !word(s[i - 1]))) {
            const size_t end = s.find(c, i + 1);
            if (end != std::string::npos && s[end - 1] != ' ' && (c == '*' || end + 1 == s.size() || !word(s[end + 1]))) {
                out += plain(s.substr(i + 1, end - i - 1));
                i = end + 1;
                continue;
            }
        }
        out += c == '\t' ? ' ' : c;
        i++;
    }
    return out;
}

std::string excerptOf(const std::string& s) {
    bool code = false;
    for (size_t from = bodyStart(s), lines = 0; from < s.size() && lines < 200; lines++) {
        size_t end = s.find('\n', from);
        if (end == std::string::npos) end = s.size();
        std::string l = trim(cutUtf8(s.substr(from, std::min<size_t>(end - from, 400)), 399));
        from = end + 1;
        if (l.compare(0, 3, "```") == 0) code = !code;
        if (code || l.empty() || l[0] == '#' || l[0] == '`' || l[0] == '|' || l.compare(0, 3, "---") == 0 || l.compare(0, 2, "![") == 0) continue;
        while (!l.empty() && (l[0] == '>' || l[0] == ' ')) l.erase(0, 1);
        if (l.size() > 1 && (l[0] == '-' || l[0] == '*' || l[0] == '+') && l[1] == ' ') l.erase(0, 2);
        if (l.size() > 3 && l[0] == '[' && l[2] == ']' && l[3] == ' ') l.erase(0, 4);
        l = trim(oneLine(plain(l)));
        if (!l.empty()) return cutUtf8(l, 90);
    }
    return "";
}
}  // namespace notes
