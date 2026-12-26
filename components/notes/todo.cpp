#include "notes/todo.h"
#include <algorithm>
#include <unordered_map>
#include "notes/library.h"

namespace notes {
namespace {
// Where the character between [ and ] is; npos if this isn't a checkbox line.
size_t boxAt(const std::string& l) {
    size_t i = l.find_first_not_of(" \t");
    if (i == std::string::npos) return i;
    const bool bare = l[i] == '[';  // "[ ] text": not a task to Obsidian, but clearly meant as one in a todo file
    if (l[i] == '-' || l[i] == '*' || l[i] == '+') i++;
    else if (!bare) {
        const size_t digits = i;
        while (i < l.size() && isdigit(static_cast<unsigned char>(l[i]))) i++;
        if (i == digits || i >= l.size() || (l[i] != '.' && l[i] != ')')) return std::string::npos;
        i++;
    }
    const size_t gap = i;
    while (i < l.size() && (l[i] == ' ' || l[i] == '\t')) i++;
    if ((i == gap && !bare) || i + 3 >= l.size() || l[i] != '[' || l[i + 2] != ']' || (l[i + 3] != ' ' && l[i + 3] != '\t')) return std::string::npos;
    return i + 1;
}

struct Line {
    size_t from, size, next;  // size leaves out the line ending
};
std::vector<Line> linesOf(const std::string& s) {
    std::vector<Line> out;
    for (size_t from = 0; from < s.size();) {
        size_t end = s.find('\n', from);
        const size_t next = end == std::string::npos ? s.size() : end + 1;
        if (end == std::string::npos) end = s.size();
        if (end > from && s[end - 1] == '\r') end--;
        out.push_back({from, end - from, next});
        from = next;
    }
    return out;
}
int count(const std::string& s, const std::string& line, const std::vector<Line>& lines, size_t* at = nullptr) {
    int n = 0;
    for (size_t i = 0; i < lines.size(); i++)
        if (lines[i].size == line.size() && s.compare(lines[i].from, line.size(), line) == 0) {
            if (!n && at) *at = i;
            n++;
        }
    return n;
}
int occurrences(const std::string& s, const std::string& what) {  // overlapping ones too
    int n = 0;
    for (size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + 1)) n++;
    return n;
}
}  // namespace

std::vector<Todo> parseTodos(const std::string& s) {
    std::vector<Todo> out;
    std::string heading;
    bool code = false;
    const size_t body = bodyStart(s);
    const auto lines = linesOf(s);
    for (const auto& l : lines) {
        if (l.from < body) continue;
        const std::string line = s.substr(l.from, l.size);
        const size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        if (line.compare(first, 3, "```") == 0) code = !code;
        if (code) continue;
        if (line[0] == '#') {
            const size_t end = line.find_first_not_of('#');
            if (end != std::string::npos && end <= 6 && line[end] == ' ') heading = plain(line.substr(line.find_first_not_of(' ', end) == std::string::npos ? end : line.find_first_not_of(' ', end)));
            continue;
        }
        const size_t box = boxAt(line);
        if (box == std::string::npos) continue;
        Todo t;
        t.line = line;
        t.heading = heading;
        t.done = line[box] != ' ';
        for (size_t i = 0; i < first; i++) t.indent += line[i] == '\t' ? 4 : 1;
        t.indent = std::min(t.indent / 2, 3);
        const size_t text = line.find_first_not_of(" \t", box + 2);
        if (text == std::string::npos) continue;  // an empty checkbox
        t.text = plain(line.substr(text));
        out.push_back(std::move(t));
    }
    std::unordered_map<std::string, int> copies;
    for (const auto& l : lines) copies[s.substr(l.from, l.size)]++;
    for (auto& t : out) t.twice = copies[t.line] > 1;
    return out;
}

std::string toggled(const std::string& line) {
    const size_t box = boxAt(line);
    if (box == std::string::npos) return "";
    std::string s = line;
    if (s[box] == ' ') s[box] = 'x';
    else if (s[box] == 'x' || s[box] == 'X') s[box] = ' ';
    else return "";  // a mark from an Obsidian plugin
    return s;
}

std::string TodoFile::shown() const {
    std::string s = base;
    for (const auto& e : edits) {
        const auto lines = linesOf(s);
        size_t at;
        if (count(s, e.from, lines, &at) == 1) s.replace(lines[at].from, lines[at].size, e.to);
    }
    return s;
}

bool TodoFile::toggle(const std::string& line) {
    const std::string to = toggled(line), now = shown();
    const auto lines = linesOf(now);
    if (to.empty() || count(now, line, lines) != 1) return false;
    for (Edit& e : edits)
        if (e.to == line && e.from == to) {
            // Not simply forgotten: it may have reached the server without us hearing back.
            std::swap(e.from, e.to);
            return true;
        }
    if (count(now, to, lines)) return false;  // would make two lines alike
    edits.push_back({line, to});
    return true;
}

void TodoFile::accepted(const Edit& sent, const std::string& content) {
    base = content;
    const auto it = std::find(edits.begin(), edits.end(), sent);
    if (it != edits.end()) edits.erase(it);  // otherwise it was undone on its way, and the opposite is waiting
}

void TodoFile::rejected(const Edit& e) {
    const auto it = std::find(edits.begin(), edits.end(), e);
    if (it != edits.end()) edits.erase(it);
}

std::string TodoFile::packEdits() const {
    std::string s;
    for (const auto& e : edits) s += e.from + '\n' + e.to + '\n';
    return s;
}

void TodoFile::unpackEdits(const std::string& s) {
    edits.clear();
    for (size_t from = 0;;) {
        const size_t a = s.find('\n', from), b = a == std::string::npos ? a : s.find('\n', a + 1);
        if (b == std::string::npos) return;
        const Edit e{s.substr(from, a - from), s.substr(a + 1, b - a - 1)};
        if (toggled(e.from).size() == e.to.size() && boxAt(e.to) != std::string::npos) edits.push_back(e);
        from = b + 1;
    }
}

Match prepare(const std::string& s, const Edit& e, std::string& find, std::string& replace) {
    const auto lines = linesOf(s);
    size_t at = 0;
    const int n = count(s, e.from, lines, &at);
    if (n > 1) return Match::Twice;
    if (!n) return count(s, e.to, lines) == 1 ? Match::AlreadyDone : Match::Gone;
    // Start with the line and its line endings, then take in neighbours until it is unmistakable.
    size_t first = at, last = at;
    while (true) {
        const size_t from = lines[first].from ? lines[first].from - 1 : 0, to = lines[last].next;
        find = s.substr(from, to - from);
        if (occurrences(s, find) == 1) {
            replace = find;
            replace.replace(lines[at].from - from, lines[at].size, e.to);
            return Match::Ready;
        }
        if (!first && last + 1 >= lines.size()) return Match::Twice;
        if (last + 1 < lines.size()) last++;
        else first--;
    }
}
}  // namespace notes
