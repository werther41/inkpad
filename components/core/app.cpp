#include "core/app.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "core/text.h"

namespace {
constexpr int M = 24;  // side margin
constexpr int kRight = kWidth - M;
constexpr uint32_t kMinute = 60 * 1000;

struct HomeRow {
    const char* name;
    Screen screen;
};
constexpr HomeRow kHome[] = {{"Todos", Screen::Todos}, {"Notes", Screen::Notes}, {"Muse", Screen::Muse}, {"Books", Screen::Books}, {"Recordings", Screen::Recordings}, {"Setup", Screen::Setup}};
constexpr HomeRow kTools[] = {{"Stability test", Screen::Soak}, {"Screen test", Screen::NavTest}, {"Device check", Screen::Check}};
constexpr int kHomeRows = 6, kToolRows = 3, kSetupRows = 6, kRecent = 3, kBookRows = 4, kMuseRows = 4, kQuickRows = 4, kRecordedRows = 4, kHomeMuse = 2;
constexpr int64_t kChooseMs = 30 * 1000;
enum RecordedRow { KeepNoteRow, KeepTodoRow, ToMuseRow, DiscardRow };
enum QuickRow { GoHomeRow, SyncRow, AskMuseRow, PowerOffRow };
enum Row { OpenNoteRow, PlayRow, KindRow, TryRow, DeleteRow };

std::string num(long v) { return std::to_string(v); }

std::string duration(uint32_t s) {
    char b[24];
    snprintf(b, sizeof b, "%luh %02lum", static_cast<unsigned long>(s / 3600), static_cast<unsigned long>(s / 60 % 60));
    return b;
}

void battery(Canvas& c, int x, int y, int percent) {
    c.frame(x, y - 8, 31, 17, 2);
    c.fill(x + 32, y - 4, 3, 9);
    if (percent > 0) c.fill(x + 4, y - 4, std::max(1, 23 * std::min(percent, 100) / 100), 9);
}

void wifiIcon(Canvas& c, int cx, int y, Wifi w) {
    for (int dy = -20; dy <= 0; dy++)
        for (int dx = -14; dx <= 14; dx++) {
            const int d2 = dx * dx + dy * dy;
            if (std::abs(dx) > -dy) continue;
            if ((d2 <= 18 * 18 && d2 >= 15 * 15) || (d2 <= 11 * 11 && d2 >= 8 * 8) || d2 <= 9) c.set(cx + dx, y + 8 + dy, true);
        }
    if (w == Wifi::Connected) return;
    c.line(cx - 14, y - 11, cx + 14, y + 11, 8, false);
    c.line(cx - 14, y - 11, cx + 14, y + 11, 3);
}

void statusBar(Canvas& c, const Model& m) {
    const int y = 24;
    c.text(M, y, m.time.empty() ? "--:--" : m.time, fonts::b24);
    const std::string pct = m.battery < 0 ? "--" : num(m.battery) + "%";
    const int w = c.text(kRight, y, pct, fonts::r24, Align::Right);
    int x = kRight - w - 44;
    battery(c, x, y, m.battery);
    x -= 28;
    wifiIcon(c, x, y, m.wifi);
    x -= 26;
    std::string last = m.sync.last;
    if (const size_t space = last.find(' '); space != std::string::npos) last.resize(space);
    const std::string note = m.sync.state == Sync::Running ? "Syncing"
                           : m.sync.waiting                ? num(m.sync.waiting) + " waiting"
                           : m.sync.state == Sync::Failed  ? "Not synced"
                           : !last.empty()                 ? "Synced " + last
                           : m.wifi == Wifi::Connecting    ? "Connecting"
                                                           : "";
    c.text(x, y, note, fonts::r24, Align::Right);
    c.fill(0, 46, kWidth, 2);
}

void title(Canvas& c, const std::string& t, const std::string& right = "") {
    c.text(M, 86, t, fonts::b42);
    c.text(kRight, 90, right, fonts::r24, Align::Right);
}

void hints(Canvas& c, std::initializer_list<const char*> items) {
    c.fill(0, kHeight - 49, kWidth, 2);
    int total = 0;
    for (auto s : items) total += textWidth(s, fonts::r22);
    const int gap = items.size() > 1 ? (kWidth - 2 * M - total) / static_cast<int>(items.size() - 1) : 0;
    int x = M;
    for (auto s : items) x += c.text(x, kHeight - 23, s, fonts::r22) + gap;
}

void menuRow(Canvas& c, int y, const std::string& name, const std::string& right, bool on) {
    if (on) c.fill(12, y - 31, kWidth - 24, 62);
    c.text(M + 4, y, name, fonts::b34, Align::Left, !on);
    c.text(kRight - 4, y, right, fonts::r24, Align::Right, !on);
}

int paragraph(Canvas& c, int y, const std::string& s, const Font& f = fonts::r26, int step = 34) {
    for (const auto& l : wrapText(s, f, kWidth - 2 * M)) {
        c.text(M, y, l, f);
        y += step;
    }
    return y;
}

void fact(Canvas& c, int y, const std::string& name, const std::string& value) {
    const int w = c.text(M, y, name, fonts::r26);
    c.text(kRight, y, ellipsize(value, fonts::b26, kWidth - 2 * M - w - 20), fonts::b26, Align::Right);
}

const char* wifiText(Wifi w) {
    switch (w) {
        case Wifi::NotSetUp: return "Not set up";
        case Wifi::Off: return "Off";
        case Wifi::Connecting: return "Connecting";
        case Wifi::Connected: return "Connected";
        case Wifi::Failed: return "Can't connect";
    }
    return "";
}

std::string soakSummary(const SoakRecord& r) {
    switch (soakVerdict(r)) {
        case SoakVerdict::NotRun: return "Not run yet";
        case SoakVerdict::Running: return "Running";
        case SoakVerdict::Passed: return "Passed";
        case SoakVerdict::Failed: return "Problem found";
        case SoakVerdict::Stopped: return "Stopped early";
    }
    return "";
}

const char* const kSizeNames[] = {"Small", "Medium", "Large", "Extra large"};

// "2:05 PM", "Yesterday", "Dec 22" or "Dec 22, 2025"
std::string when(int64_t ms, time_t now) {
    const time_t t = static_cast<time_t>(ms / 1000);
    struct tm a, b;
    localtime_r(&t, &a);
    localtime_r(&now, &b);
    char s[32];
    const auto same = [&] { return a.tm_year == b.tm_year && a.tm_yday == b.tm_yday; };
    if (now && same()) {
        strftime(s, sizeof s, "%I:%M %p", &a);
        return s[0] == '0' ? s + 1 : s;
    }
    b.tm_mday--;
    b.tm_hour = 12;
    b.tm_isdst = -1;
    mktime(&b);
    if (now && same()) return "Yesterday";
    localtime_r(&now, &b);
    char month[8];
    strftime(month, sizeof month, "%b", &a);
    std::string out = std::string(month) + " " + num(a.tm_mday);
    if (!now || a.tm_year != b.tm_year) out += ", " + num(a.tm_year + 1900);
    return out;
}

// Splits a list into screenfuls and returns the one with `sel` in it.
struct Range {
    int begin, end;
};
Range screenful(const std::vector<int>& heights, int sel, int room) {
    Range r = {0, 0};
    for (int i = 0, used = 0; i < static_cast<int>(heights.size()); i++) {
        if (used + heights[i] > room && i > r.begin) {
            if (sel < i) break;
            r.begin = i;
            used = 0;
        }
        used += heights[i];
        r.end = i + 1;
    }
    return r;
}

void more(Canvas& c, Range r, int total) {
    if (r.end - r.begin < total) c.text(kWidth / 2, kHeight - 66, num(r.begin + 1) + " to " + num(r.end) + " of " + num(total), fonts::r22, Align::Center);
}

void section(Canvas& c, int y, const std::string& name) {
    c.text(M, y, ellipsize(name, fonts::b24, kWidth - 2 * M), fonts::b24);
    c.fill(M, y + 19, kWidth - 2 * M, 1);
}

std::string folderName(const std::string& path) { return path.empty() ? "Not in a folder" : path; }

void noteRow(Canvas& c, int y, const notes::Note& n, const std::string& below, time_t now, bool on) {
    if (on) c.fill(12, y - 26, kWidth - 24, 78);
    const int w = c.text(kRight - 4, y, when(n.changed, now), fonts::r22, Align::Right, !on);
    c.text(M + 4, y, ellipsize(notes::titleOf(n.path), fonts::b30, kWidth - 2 * M - w - 24), fonts::b30, Align::Left, !on);
    c.text(M + 4, y + 34, ellipsize(below, fonts::r22, kWidth - 2 * M - 8), fonts::r22, Align::Left, !on);
}

// Why there is nothing to show yet.
void drawEmpty(Canvas& c, int y, const Model& m, const char* none) {
    if (m.sync.state == Sync::NotSetUp) y = paragraph(c, y, "Add your notes server first. Go to Setup and open the setup page.");
    else if (!m.sdOk) y = paragraph(c, y, "No SD card found. Turn inkpad off, insert one, then turn it on.");
    else if (!m.library) y = paragraph(c, y, "Reading the SD card…");
    else if (m.sync.state == Sync::Running) y = paragraph(c, y, "Getting your notes…");
    else y = paragraph(c, y, none);
    if (m.sync.state == Sync::Failed) paragraph(c, y + 12, m.sync.error, fonts::b26);
}

// "Walden, 34%": the book read last
std::string lastBook(const Model& m) {
    if (!m.shelf || m.shelf->list.empty()) return "";
    const auto& e = m.shelf->list[0];
    if (!e.here || !e.opened) return "";
    const std::string percent = ", " + num(e.percent) + "%";
    return ellipsize(e.title.substr(0, e.title.find_first_of(":;,(")), fonts::r24, 270 - textWidth(percent, fonts::r24)) + percent;
}

void drawHome(Canvas& c, const Model& m, int sel) {
    c.text(M, 86, m.shortDate.empty() ? "inkpad" : m.shortDate, m.shortDate.empty() ? fonts::b42 : fonts::b34);
    if (m.climate.ok) c.text(kRight, 88, num(std::lround(m.climate.celsius)) + " °C, " + num(std::lround(m.climate.humidity)) + "% RH", fonts::r26, Align::Right);
    int open = 0;
    int y = 212;
    if (m.todos)
        for (const auto& t : *m.todos) {
            if (t.done) continue;
            if (open++ >= 3) continue;
            checkbox(c, M + 4, y, 28, false);
            c.text(M + 46, y, ellipsize(t.text, fonts::r30, kWidth - 2 * M - 50), fonts::r30);
            y += 46;
        }
    if (!open) {
        if (m.sync.state == Sync::NotSetUp || !m.todos || !m.library) drawEmpty(c, 208, m, "");
        else c.text(M + 4, 212, "No open todos", fonts::r30);
    }
    c.fill(M, 336, kWidth - 2 * M, 2);
    const int total = m.library ? static_cast<int>(m.library->notes.size()) : 0;
    const std::string right[] = {open ? num(open) + " open" : "", total ? num(total) + (total == 1 ? " note" : " notes") : "",
                                 m.muse.waiting ? "Waiting" : m.muse.unseen ? "New answer" : "", lastBook(m),
                                 m.recordings && m.recordings->waiting() ? num(m.recordings->waiting()) + " waiting" : "",
                                 m.crashReports ? num(m.crashReports) + (m.crashReports == 1 ? " crash report" : " crash reports") : ""};
    // The todos above belong to the first row.
    for (int i = 0; i < kHomeRows; i++) menuRow(c, i ? 312 + 64 * i : 153, kHome[i].name, right[i], i == sel);
    if (!m.sync.notice.empty()) paragraph(c, 702, ellipsize(m.sync.notice, fonts::r24, 2 * (kWidth - 2 * M) - 80), fonts::r24, 29);
    hints(c, {"Up/Down: move", "Press: open"});
}

void drawNotes(Canvas& c, const Model& m, int sel) {
    const int total = m.library ? static_cast<int>(m.library->notes.size()) : 0;
    title(c, "Notes", total ? num(total) + (total == 1 ? " note" : " notes") : "");
    if (!total) {
        drawEmpty(c, 146, m, "No notes in the folders you chose.");
        hints(c, {"Hold middle button: back"});
        return;
    }
    const auto folders = m.library->folders();
    const int recent = std::min(total, kRecent), count = recent + static_cast<int>(folders.size());
    std::vector<int> heights;
    for (int i = 0; i < count; i++) heights.push_back((i < recent ? 82 : 48) + (i == 0 ? 50 : i == recent ? 56 : 0));
    const Range r = screenful(heights, sel, kHeight - 80 - 118);
    int y = 118;
    for (int i = r.begin; i < r.end; i++) {
        if (i == 0) section(c, y + 22, "Recent"), y += 50;
        if (i == recent) section(c, y + 32, "Folders"), y += 56;
        if (i < recent) {
            const auto& n = m.library->notes[i];
            noteRow(c, y + 28, n, folderName(notes::folderOf(n.path)), m.now, i == sel);
            y += 82;
        } else {
            const auto& f = folders[i - recent];
            const bool on = i == sel;
            if (on) c.fill(12, y, kWidth - 24, 48);
            const int w = c.text(kRight - 4, y + 24, num(f.count), fonts::r24, Align::Right, !on);
            c.text(M + 4, y + 24, ellipsize(folderName(f.path), fonts::r30, kWidth - 2 * M - w - 24), fonts::r30, Align::Left, !on);
            y += 48;
        }
    }
    more(c, r, count);
    hints(c, {"Up/Down: move", "Press: open", "Hold: back"});
}

std::vector<const notes::Note*> inFolder(const Model& m, const std::string& folder) {
    std::vector<const notes::Note*> out;
    if (m.library)
        for (const auto& n : m.library->notes)
            if (notes::folderOf(n.path) == folder) out.push_back(&n);
    return out;
}

void drawFolder(Canvas& c, const Model& m, const std::string& folder, int sel) {
    const auto list = inFolder(m, folder);
    const int count = static_cast<int>(list.size());
    const std::string right = num(count) + (count == 1 ? " note" : " notes");
    const int room = kWidth - 2 * M - textWidth(right, fonts::r24) - 20;
    const std::string name = folderName(folder);
    c.text(M, 86, ellipsize(name, textWidth(name, fonts::b42) <= room ? fonts::b42 : fonts::b30, room), textWidth(name, fonts::b42) <= room ? fonts::b42 : fonts::b30);
    c.text(kRight, 90, right, fonts::r24, Align::Right);
    c.fill(M, 116, kWidth - 2 * M, 1);
    sel = std::clamp(sel, 0, std::max(0, count - 1));
    const Range r = screenful(std::vector<int>(count, 84), sel, kHeight - 80 - 126);
    for (int i = r.begin, y = 154; i < r.end; i++, y += 84) noteRow(c, y, *list[i], list[i]->excerpt, m.now, i == sel);
    more(c, r, count);
    hints(c, {"Up/Down: move", "Press: open", "Hold: back"});
}

void drawTools(Canvas& c, const Model& m, int sel) {
    title(c, "Tests and checks");
    int y = 160;
    const std::string right[] = {soakSummary(m.soak), m.nav.running ? "Running" : "", m.crashReports ? num(m.crashReports) + " crash reports" : ""};
    for (int i = 0; i < kToolRows; i++, y += 66) menuRow(c, y, kTools[i].name, right[i], i == sel);
    c.text(M, 690, "Hold PWR for Quick actions", fonts::r24);
    c.text(M, 724, "Version " + m.version, fonts::r22);
    hints(c, {"Up/Down: move", "Press: open", "Hold: back"});
}

void drawNavTest(Canvas& c, const Model& m) {
    const NavTest& t = m.nav;
    title(c, "Screen test");
    if (!t.presses) {
        int y = paragraph(c, 142, "Opens and closes the screens thousands of times, also while syncing, to find any that stop responding.");
        y = paragraph(c, y + 16, "It takes about an hour. Keep it plugged in. Your todos and notes are only read, never changed.");
        paragraph(c, y + 16, "Press any button to stop it.", fonts::b26);
        hints(c, {"Press: start", "Hold: back"});
        return;
    }
    c.fill(M, 126, kWidth - 2 * M, 72, true);
    c.text(kWidth / 2, 162, t.running ? "Running" : t.stuck ? "Problem found" : t.presses >= t.target ? "Passed" : "Stopped early", fonts::b34, Align::Center, false);
    fact(c, 240, "Button presses", num(t.presses) + " of " + num(t.target));
    fact(c, 282, "Slowest answer", num(t.slowestMs) + " ms");
    fact(c, 324, "Stopped responding", t.stuck ? num(t.stuck) + "x" : "Never");
    if (t.stuck) fact(c, 366, "Last time on", t.stuckOn);
    fact(c, t.stuck ? 408 : 366, "Syncs meanwhile", num(t.syncs));
    hints(c, {"Press: start again", "Hold: back"});
}

void drawSoak(Canvas& c, const Model& m) {
    const SoakRecord& r = m.soak;
    const SoakVerdict v = soakVerdict(r);
    title(c, "Stability test");
    if (v == SoakVerdict::NotRun) {
        int y = paragraph(c, 142, "Repeats screen, SD card, Wi-Fi, clock and sleep tests for 24 hours, and records any crash.");
        y = paragraph(c, y + 16, "Keep it plugged in. The screen will change about once a minute and go still while it sleeps.");
        if (m.wifi == Wifi::NotSetUp) y = paragraph(c, y + 16, "Set up Wi-Fi first, so that can be tested too.", fonts::b26);
        if (!m.sdOk) paragraph(c, y + 16, "No SD card found. Insert one first.", fonts::b26);
    } else {
        c.fill(M, 126, kWidth - 2 * M, 72, true);
        c.text(kWidth / 2, 162, soakSummary(r), fonts::b34, Align::Center, false);
        const std::string problem = soakProblem(r);
        c.text(M, 226, problem.empty() ? "No problems so far" : problem, fonts::b26);
        int y = 272;
        const auto row = [&](const char* n, const std::string& val) {
            fact(c, y, n, val);
            y += 40;
        };
        row("Time", duration(r.elapsed) + " of 24h");
        row("Rounds", num(r.rounds));
        row("Sleep and wake", num(r.sleeps));
        row("Crashes", num(r.crashes));
        row("SD card errors", num(r.sdErrors));
        row("Wi-Fi errors", num(r.wifiErrors));
        row("Screen errors", num(r.screenErrors));
        row("Chip errors", num(r.chipErrors));
        row("Lowest free memory", num(r.minFreeInternal / 1024) + " KB");
        row("Memory lost", num(r.worstLeak) + " bytes");
        row("Tightest task stack", num(r.lowestStack) + " bytes");
    }
    if (r.running) hints(c, {"Hold middle button: stop the test"});
    else hints(c, {v == SoakVerdict::NotRun ? "Press: start" : "Press: start again", "Hold: back"});
}

void drawCheck(Canvas& c, const Model& m, const int* presses, bool bootHeld) {
    title(c, "Device check");
    int y = 142;
    const auto row = [&](const char* n, const std::string& v) {
        fact(c, y, n, v);
        y += 42;
    };
    char sd[48];
    snprintf(sd, sizeof sd, "%.1f of %.1f GB free", m.sdFreeMb / 1024.0, m.sdTotalMb / 1024.0);
    row("SD card", m.sdOk ? sd : "Not found");
    row("Clock", m.clockOk ? "OK" : "Not set");
    row("Power chip", m.powerChipOk ? "OK" : "Not answering");
    row("Battery", m.battery < 0 ? "Unknown" : num(m.battery) + "%, " + num(m.batteryMv) + " mV");
    row("USB power", m.usb ? (m.charging ? "Yes, charging" : "Yes") : "No");
    row("Wi-Fi", wifiText(m.wifi));
    if (m.wifi == Wifi::Connected) row("Address", m.address);
    char air[32];
    snprintf(air, sizeof air, "%.1f °C, %.0f%%", m.climate.celsius, m.climate.humidity);
    row("Temperature sensor", m.climate.ok ? air : "Not answering");
    row("Crash reports", num(m.crashReports));
    y += 6;
    c.fill(M, y, kWidth - 2 * M, 1);
    y += 34;
    c.text(M, y, "Press each button to count it.", fonts::r24);
    y += 42;
    const char* names[] = {"Up", "Down", "Middle", "BOOT", "PWR"};
    for (int i = 0; i < 5; i++) {
        const int x = M + i * 88;
        c.frame(x, y - 18, 80, 82, i == 3 && bootHeld ? 6 : 2);
        c.text(x + 40, y + 4, names[i], fonts::r22, Align::Center);
        c.text(x + 40, y + 40, num(presses[i]), fonts::b30, Align::Center);
    }
    hints(c, {"Hold middle button: back"});
}

void drawSizes(Canvas& c, int size) {
    title(c, "Text size", kSizeNames[size]);
    const Font& f = *kBodyFonts[size];
    const int step = (f.ascent + f.descent) * 23 / 20;
    int y = 146;
    const std::string sample =
        "I went to the woods because I wished to live deliberately, to front only the essential facts of life, and see if I "
        "could not learn what it had to teach, and not, when I came to die, discover that I had not lived. Il1 O0 — “café”, "
        "naïve. I did not wish to live what was not life, living is so dear; nor did I wish to practise resignation, unless "
        "it was quite necessary.";
    for (const auto& l : wrapText(sample, f, kWidth - 2 * M)) {
        if (y > kHeight - 80) break;
        c.text(M, y, l, f);
        y += step;
    }
    hints(c, {"Up/Down: change size", "Hold: save, back"});
}

void drawSetup(Canvas& c, const Model& m, int sel) {
    title(c, "Setup");
    if (m.portal == Portal::Opening) {
        paragraph(c, 142, "Starting the setup page…");
        hints(c, {"Hold middle button: cancel"});
        return;
    }
    if (m.portal == Portal::Open) {
        int y = paragraph(c, 142, "1. On your phone or Mac, join this Wi-Fi:");
        c.text(M, y + 10, m.portalName, fonts::b34);
        y = paragraph(c, y + 62, "2. Enter this password:");
        c.text(M, y + 12, m.portalPassword, fonts::b42);
        y = paragraph(c, y + 72, "3. Open this address in a browser:");
        c.text(M, y + 10, "http://192.168.4.1", fonts::b34);
        y = paragraph(c, y + 70, "Your phone may say this Wi-Fi has no internet. Stay connected to it.");
        paragraph(c, y + 12, "It closes after 10 minutes.");
        hints(c, {"Hold middle button: cancel"});
        return;
    }
    const SyncInfo& s = m.sync;
    const std::string right[] = {
        s.state == Sync::Running ? (s.total ? num(s.done) + " of " + num(s.total) : "Syncing") : s.state == Sync::NotSetUp ? "Not set up" : s.last,
        m.wifi == Wifi::Connected ? ellipsize(m.wifiName, fonts::r24, 180) : wifiText(m.wifi), "", kSizeNames[std::clamp(m.textSize, 0, 3)], m.beeps ? "On" : "Off", ""};
    const char* names[] = {"Sync now", m.wifiOn ? "Turn Wi-Fi off" : "Turn Wi-Fi on", m.wifi == Wifi::NotSetUp ? "Set up Wi-Fi" : "Open setup page", "Text size", "Recording beeps", "Tests and checks"};
    int y = 150;
    for (int i = 0; i < kSetupRows; i++, y += 66) menuRow(c, y, names[i], right[i], i == sel);
    c.fill(M, y - 20, kWidth - 2 * M, 2);
    y += 18;
    if (m.portal == Portal::Failed) y = paragraph(c, y, "The setup page couldn't start. Turn inkpad off and on, then try again.", fonts::b26);
    else if (!m.wifiOn) y = paragraph(c, y, "Wi-Fi is off, and stays off until you turn it on here. Ticked todos and recordings wait on the SD card.");
    else if (m.wifi == Wifi::Failed) y = paragraph(c, y, "Couldn't connect. Check the password, and that the network is 2.4 GHz.", fonts::b26);
    else if (m.wifi == Wifi::NotSetUp) y = paragraph(c, y, "Choose your Wi-Fi from your phone or Mac.");
    else if (s.state == Sync::NotSetUp) y = paragraph(c, y, "Add your notes server on the setup page.");
    else if (!m.gemini) y = paragraph(c, y, "Add a Gemini key on the setup page to transcribe recordings.");
    if (s.state == Sync::Failed) y = paragraph(c, y, s.error, fonts::b26);
    if (!s.notice.empty()) paragraph(c, y, s.notice, fonts::b26);
    hints(c, {"Up/Down: move", "Press: select", "Hold: back"});
}

void drawMuseMenu(Canvas& c, const Model& m, int sel, bool sure) {
    title(c, "Muse");
    const std::string right[] = {"", kSizeNames[std::clamp(m.textSize, 0, 3)], "", ""};
    const char* const names[] = {m.muse.failed ? "Try again" : "Back to the chat", "Text size", sure && sel == 2 ? "Press again to clear" : "Clear this chat", "Pair again"};
    int y = 150;
    for (int i = 0; i < kMuseRows; i++, y += 66) menuRow(c, y, names[i], right[i], i == sel);
    y += 6;
    if (sel == 2) paragraph(c, y, "Clears it on inkpad only. Your Muse app keeps everything.");
    if (sel == 3) paragraph(c, y, "Only needed if you removed inkpad in the Muse app, or want to use another account.");
    hints(c, {"Up/Down: move", "Press: select", "Hold: back"});
}

// Why a quick action can't be used now, or null.
const char* quickBlocked(const Model& m, int row) {
    if (row == PowerOffRow) return nullptr;
    if (m.soak.running) return "Test is running";
    if (row != SyncRow) return nullptr;
    if (m.portal == Portal::Open || m.portal == Portal::Opening) return "Setup page is open";
    if (m.sync.state == Sync::NotSetUp || m.wifi == Wifi::NotSetUp) return "Not set up";
    return m.wifiOn ? nullptr : "Wi-Fi is off";
}

void drawQuick(Canvas& c, const Model& m, int sel, bool sure) {
    title(c, "Quick actions");
    const char* const names[] = {"Home", "Sync now", "Ask Muse", sure && sel == PowerOffRow ? "Press again to power off" : "Power off"};
    const std::string right[] = {"", m.sync.state == Sync::Running ? "Syncing" : m.sync.state == Sync::Failed ? "Not synced" : m.sync.last.empty() ? "" : "Synced " + m.sync.last,
                                 m.muse.waiting ? "Waiting" : m.muse.unseen ? "New answer" : "", ""};
    int y = 160;
    for (int i = 0; i < kQuickRows; i++, y += 66) {
        const char* why = quickBlocked(m, i);
        menuRow(c, y, names[i], why ? why : right[i], i == sel);
    }
    if (sel == PowerOffRow) {
        y = paragraph(c, y + 16, "Use this for travel or storage. For everyday use, press PWR to sleep.");
        if (m.soak.running) y = paragraph(c, y + 12, "This stops the stability test.", fonts::b26);
        if (m.usb) paragraph(c, y + 12, "It may stay on until you unplug USB.", fonts::b26);
    }
    hints(c, {"Up/Down: move", "Press: select", "Hold: close"});
}

void centered(Canvas& c, const char* top, const std::string& big, const std::string& below) {
    const int x = kWidth / 2;
    c.text(x, 270, top, fonts::r44, Align::Center);
    c.text(x, 350, big, textWidth(big, fonts::b64) <= kWidth - 2 * M ? fonts::b64 : fonts::b42, Align::Center);
    c.fill(x - 40, 408, 80, 3);
    c.text(x, 470, below, fonts::r30, Align::Center);
}

void drawStandby(Canvas& c, const Model& m) {
    if (m.time.empty()) centered(c, "", "inkpad", "");
    else centered(c, m.day.c_str(), m.date, "");
    if (m.battery >= 0) {
        const std::string pct = num(m.battery) + "%";
        const int left = kWidth / 2 - (48 + textWidth(pct, fonts::r30)) / 2;
        battery(c, left, 470, m.battery);
        c.text(left + 48, 470, pct, fonts::r30);
    }
    if (!m.sync.last.empty()) c.text(kWidth / 2, 520, "Last synced " + m.sync.last, fonts::r26, Align::Center);
    c.text(kWidth / 2, 750, "Press PWR to wake", fonts::r24, Align::Center);
}
}  // namespace

const char* screenName(Screen s) {
    static const char* const names[] = {"Home", "Todos", "Notes", "Folder", "Note", "Recordings", "Recording details", "Books", "Reading", "Book menu", "Contents", "Muse", "Muse menu", "Setup", "Tests", "Stability test", "Screen test",
                                        "Device check", "Text size", "Add books", "Recording", "Recording saved", "Quick actions", "Standby", "Powered off", "Battery empty"};
    return names[static_cast<int>(s)];
}

static std::string keyOf(const notes::Todo& t) { return t.heading + "\n" + t.text; }

std::vector<int> App::visibleTodos(const Model& m) const {
    std::vector<int> out;
    if (m.todos)
        for (int i = 0; i < static_cast<int>(m.todos->size()); i++) {
            const auto& t = (*m.todos)[i];
            if (!t.done || std::find(kept_.begin(), kept_.end(), keyOf(t)) != kept_.end()) out.push_back(i);
        }
    return out;
}

// Which visible todo is selected: the same one as before, even if it moved.
int App::todoIndex(const Model& m, const std::vector<int>& visible) const {
    if (visible.empty()) return -1;
    const int at = std::clamp(sel_, 0, static_cast<int>(visible.size()) - 1);
    if (todoKey_.empty() || keyOf((*m.todos)[visible[at]]) == todoKey_) return at;
    for (int i = 0; i < static_cast<int>(visible.size()); i++)
        if (keyOf((*m.todos)[visible[i]]) == todoKey_) return i;
    return at;
}

void App::drawTodos(Canvas& c, const Model& m) const {
    const auto visible = visibleTodos(m);
    int open = 0;
    for (int i : visible) open += !(*m.todos)[i].done;
    title(c, "Todos", visible.empty() ? "" : num(open) + " open");
    if (visible.empty()) {
        if (!m.todos || !m.library || m.sync.state == Sync::NotSetUp) drawEmpty(c, 146, m, "");
        else paragraph(c, 146, m.sync.notice.empty() ? "No open todos." : m.sync.notice);
        hints(c, {"Hold middle button: back"});
        return;
    }
    const int sel = todoIndex(m, visible);
    std::vector<std::vector<std::string>> lines;
    std::vector<int> heights;
    std::vector<bool> headed;
    for (size_t i = 0; i < visible.size(); i++) {
        const auto& t = (*m.todos)[visible[i]];
        auto l = wrapText(t.text, fonts::r30, kWidth - 2 * M - 46 - t.indent * 24);
        if (l.size() > 4) l.resize(4), l[3] = ellipsize(l[3] + " …", fonts::r30, kWidth - 2 * M - 46 - t.indent * 24);
        headed.push_back(!t.heading.empty() && (!i || t.heading != (*m.todos)[visible[i - 1]].heading));
        heights.push_back(20 + 36 * static_cast<int>(l.size()) + (headed.back() ? 50 : 0));
        lines.push_back(std::move(l));
    }
    const Range r = screenful(heights, sel, kHeight - 84 - 118);
    int y = 118;
    for (int i = r.begin; i < r.end; i++) {
        const auto& t = (*m.todos)[visible[i]];
        if (headed[i]) section(c, y + 24, t.heading), y += 50;
        const bool on = i == sel;
        const int h = 20 + 36 * static_cast<int>(lines[i].size()), x = M + t.indent * 24;
        if (on) c.fill(12, y, kWidth - 24, h);
        checkbox(c, x, y + 28, 28, t.done, !on);
        for (size_t k = 0; k < lines[i].size(); k++) {
            const int w = c.text(x + 42, y + 28 + 36 * static_cast<int>(k), lines[i][k], fonts::r30, Align::Left, !on);
            if (t.done) c.fill(x + 42, y + 29 + 36 * static_cast<int>(k), w, 2, !on);
        }
        y += h;
    }
    if (!message_.empty()) {
        const auto text = wrapText(message_, fonts::b24, kWidth - 2 * M - 24);
        const int h = 24 + 32 * static_cast<int>(text.size());
        c.fill(M, kHeight - 58 - h, kWidth - 2 * M, h, false);
        c.frame(M, kHeight - 58 - h, kWidth - 2 * M, h, 3);
        for (size_t k = 0; k < text.size(); k++) c.text(M + 12, kHeight - 58 - h + 28 + 32 * static_cast<int>(k), text[k], fonts::b24);
    } else {
        more(c, r, static_cast<int>(visible.size()));
    }
    hints(c, {"Up/Down: move", "Press: tick", "Hold: back"});
}

void App::drawNote(Canvas& c, const Model& m) const {
    if (!m.doc || m.doc->id != note_ || m.docFailed == note_) {
        const notes::Note* n = m.library ? m.library->find(note_) : nullptr;
        if (n) c.text(M, 24, ellipsize(folderName(notes::folderOf(n->path)), fonts::r22, kWidth - 2 * M), fonts::r22);
        c.fill(0, 46, kWidth, 2);
        if (n) c.text(M, 86, ellipsize(notes::titleOf(n->path), fonts::b42, kWidth - 2 * M), fonts::b42);
        paragraph(c, 146, m.docFailed == note_ ? "This note couldn't be opened. Sync, then try again." : "Opening…");
        hints(c, {"Hold middle button: back"});
        return;
    }
    const int pages = m.doc->count(), page = std::clamp(page_, 0, pages - 1);
    const int w = c.text(kRight, 24, "Page " + num(page + 1) + " of " + num(pages), fonts::r22, Align::Right);
    c.text(M, 24, ellipsize(folderName(m.doc->folder), fonts::r22, kWidth - 2 * M - w - 20), fonts::r22);
    c.fill(0, 46, kWidth, 2);
    drawPage(c, *m.doc, page);
    hints(c, {"Up/Down: page", "Hold: back"});
}

// ---- Muse ----

namespace {
// A recording on its way to Muse.
const voice::Recording* toMuse(const Model& m) {
    if (m.recordings)
        for (const auto& r : m.recordings->list)
            if (r.kind == voice::Kind::Muse && r.stage != voice::Stage::Saved && !r.failed) return &r;
    return nullptr;
}

// Why a recording can't be sent to Muse now, or null.
const char* museBlocked(const Model& m, int seconds) {
    if (!m.muse.paired()) return "Connect to Muse first";
    if (m.muse.pairing()) return "Muse is being connected";
    if (m.muse.waiting || toMuse(m)) return "Muse is still busy with a question";
    if (!m.wifiOn) return "Wi-Fi is off";
    if (seconds >= voice::kMaxTalkSeconds && !m.gemini) return "Over 20 seconds needs a Gemini key";
    return nullptr;
}
}  // namespace

bool App::withMuse() const {
    const auto muse = [](Screen s) { return s == Screen::Muse || s == Screen::MuseMenu; };
    return muse(screen_) || (screen_ == Screen::Recording && muse(recFrom_)) || (screen_ == Screen::TextSizes && muse(sizeFrom_)) || (screen_ == Screen::PowerMenu && muse(before_));
}

int App::talkIndex(const Model& m) const {
    const int count = static_cast<int>(m.muse.talk.size());
    for (int i = 0; i < count && talk_; i++)
        if (m.muse.talk[i]->id == talk_) return i;
    return count - 1;
}

void App::drawMuse(Canvas& c, const Model& m) const {
    const MuseState& u = m.muse;
    int y = 142;
    if (u.phase == MusePhase::Confirm) {
        title(c, "Muse");
        y = paragraph(c, y, "A phone wants to connect inkpad to your Muse account.");
        y = paragraph(c, y + 16, "Only continue if you just asked for this in the Muse app.", fonts::b26);
        menuRow(c, y + 44, "Press to connect", "", true);
        hints(c, {"Press: connect", "Hold: cancel"});
        return;
    }
    if (u.pairing()) {
        title(c, "Muse");
        c.text(M, y + 4, u.phase == MusePhase::Pairing ? "Waiting for your phone" : u.phase == MusePhase::Saving ? "Connecting to Muse" : "Stopping", fonts::b34);
        y = paragraph(c, y + 58, u.note);
        if (u.phase == MusePhase::Pairing) paragraph(c, y + 16, "Keep the phone close by. Wi-Fi is off until this is done.");
        if (u.phase == MusePhase::Stopping) hints(c, {"Please wait"});
        else hints(c, {"Hold middle button: cancel"});
        return;
    }
    if (u.phase == MusePhase::NoToken) {
        title(c, "Muse");
        y = paragraph(c, y, "First add your Muse gadget token. It starts with mgst_");
        paragraph(c, y + 16, "Go to Setup, open the setup page, and paste it there. You can leave the Wi-Fi password empty to keep it.");
        hints(c, {"Hold middle button: back"});
        return;
    }
    if (u.phase == MusePhase::NotPaired) {
        title(c, "Muse");
        if (!u.note.empty()) y = paragraph(c, y, u.note, fonts::b26) + 8;
        y = paragraph(c, y, "Open the Muse app on your phone, choose to add a device, then start here.");
        menuRow(c, y + 48, "Connect to Muse", "", true);
        hints(c, {"Press: start", "Hold: back"});
        return;
    }
    const int at = talkIndex(m);
    if (at < 0) {
        title(c, "Muse");
        y = paragraph(c, y, "Ask Muse anything. Its answers appear here, and in the Muse app too.");
        paragraph(c, y + 16, "Muse can't see your notes, and can't control inkpad.");
    } else {
        const Document& d = *u.talk[at];
        const int page = std::clamp(talkPage_, 0, d.count() - 1), count = static_cast<int>(u.talk.size());
        const std::string place = (d.count() > 1 ? "Page " + num(page + 1) + " of " + num(d.count()) : "") +
                                  (at + 1 < count ? std::string(d.count() > 1 ? ", " : "") + num(count - 1 - at) + " newer" : "");
        title(c, "Muse", place);
        drawPage(c, d, page);
    }
    // What is going on, or what to do.
    const bool offline = m.wifi == Wifi::Failed || m.wifi == Wifi::NotSetUp;
    // Gemini gave up on the newest recording, a moment ago.
    const voice::Recording* newest = m.recordings && !m.recordings->list.empty() ? &m.recordings->list[0] : nullptr;
    const bool lost = newest && newest->kind == voice::Kind::Muse && newest->failed && newest->when && m.now - newest->when < 600;
    const voice::Recording* coming = u.waiting ? nullptr : toMuse(m);
    const std::string now = !m.wifiOn ? "Wi-Fi is off. Turn it on in Setup."
                          : coming && !coming->error.empty() ? coming->error
                          : coming                         ? coming->audioForMuse() || coming->stage != voice::Stage::Waiting ? "Sending…" : "Writing down what you said…"
                          : u.phase == MusePhase::Waking   ? u.note.empty() ? "Waking Muse…" : u.note
                          : u.phase == MusePhase::Sending  ? "Sending…"
                          : u.phase == MusePhase::Thinking ? "Muse is thinking…"
                          : u.waiting                      ? "Connecting…"
                          : !u.note.empty()                ? u.note
                          : lost                           ? "That couldn't be written down. Look in Recordings."
                          : offline                        ? "No Wi-Fi connection."
                                                           : "Hold BOOT to talk to Muse";
    const int top = kHeight - 126;
    c.frame(M, top, kWidth - 2 * M, 66, 3);
    if (textWidth(now, fonts::b30) <= kWidth - 2 * M - 30) c.text(kWidth / 2, top + 33, now, fonts::b30, Align::Center);
    else {
        auto lines = wrapText(now, fonts::b24, kWidth - 2 * M - 24);
        if (lines.size() > 2) lines.resize(2), lines[1] = ellipsize(lines[1] + " …", fonts::b24, kWidth - 2 * M - 24);
        for (size_t i = 0; i < lines.size(); i++) c.text(kWidth / 2, top + (lines.size() == 1 ? 33 : 20 + 27 * static_cast<int>(i)), lines[i], fonts::b24, Align::Center);
    }
    hints(c, {"Up/Down: page", "Press: menu", "Hold: back"});
}

// ---- Books ----

// The books that are on the card come first in the list. After them comes "Add books", with the number of books as its index.
int App::shelfIndex(const Model& m) const {
    const int count = m.shelf ? m.shelf->count() : 0;
    if (!count || addRow_) return count;
    if (shelfKey_)
        for (int i = 0; i < count; i++)
            if (m.shelf->list[i].id == shelfKey_) return i;
    return std::clamp(shelfSel_, 0, count - 1);
}

App::Here App::here(const Model& m) const {
    const BookPart* p = m.reading.part.get();
    if (!p || !m.reading.book || p->id != book_) return {nullptr, 0};
    if (asking_ && m.reading.request == want_.number) return {p, m.reading.offset};
    return p->section == section_ ? Here{p, offset_} : Here{nullptr, 0};
}

Action App::ask(int section, uint32_t offset, int chapter) {
    want_ = {book_, want_.number + 1, section, offset, chapter};
    asking_ = true;
    return Action::OpenBook;
}

// Follows the answer to the last request. Until it is there, the page before stays on the screen.
void App::adopt(const Model& m) {
    if (!asking_ || m.reading.request != want_.number) return;
    asking_ = false;
    if (!m.reading.part) return;
    section_ = m.reading.part->section;
    offset_ = m.reading.offset;
    moved_ = true;
    if (screen_ == Screen::Contents && jump_ >= 0) show(Screen::Reading);
}

namespace {
struct ChapterPages {
    int chapter = -1, first = 0, last = 0;
};
ChapterPages chapterAt(const books::Book& b, const BookPart& p, int page) {
    ChapterPages r;
    r.last = p.count() - 1;
    for (int i = 0; i < static_cast<int>(b.chapters.size()) && b.chapters[i].section < p.section; i++) r.chapter = i;
    const uint32_t end = std::max<uint32_t>(p.end(page), 1);
    for (const auto& [chapter, offset] : p.chapters) {
        if (offset < end) {
            r.chapter = chapter;
            r.first = p.pageAt(offset);
        } else {
            r.last = std::max(page, p.pageAt(offset) - 1);
            break;
        }
    }
    return r;
}
int percentAt(const books::Book& b, const BookPart& p, int page) {
    const int count = static_cast<int>(b.sections.size());
    if (p.section == count - 1 && page == p.count() - 1) return 100;
    const uint64_t all = std::max<uint64_t>(1, b.before(count)), size = b.before(p.section + 1) - b.before(p.section);
    const uint64_t done = b.before(p.section) + size * p.end(page) / std::max<size_t>(1, p.text.size());
    return static_cast<int>(std::min<uint64_t>(99, done * 100 / all));
}
}  // namespace

void App::turn(int step, const Model& m) {
    const Here h = here(m);
    if (!h.part || asking_) return;
    const int page = h.part->pageAt(h.offset) + step;
    if (page < 0 || page >= h.part->count()) return;
    offset_ = h.part->start(page);
    moved_ = true;
}

void App::drawBooks(Canvas& c, const Model& m) const {
    const int count = m.shelf ? m.shelf->count() : 0;
    title(c, "Books", count ? num(count) + (count == 1 ? " book" : " books") : "");
    if (!count) {
        if (!m.sdOk) paragraph(c, 146, "No SD card found. Turn inkpad off, insert one, then turn it on.");
        else if (!m.shelf || m.lookingForBooks) paragraph(c, 146, "Looking for books…");
        else {
            paragraph(c, 146, "No books yet. Add EPUB or Markdown files from your phone or computer.");
        }
    }
    const int sel = shelfIndex(m);
    c.fill(M, 678, kWidth - 2 * M, 1);
    menuRow(c, 715, "Add books", "", sel == count);
    hints(c, {"Up/Down: move", sel == count ? "Press: open" : "Press: read", "Hold: back"});
    if (!count) return;
    c.fill(M, 116, kWidth - 2 * M, 1);
    const Range r = screenful(std::vector<int>(count, 82), std::min(sel, count - 1), 680 - 126);
    for (int i = r.begin, y = 154; i < r.end; i++, y += 82) {
        const auto& e = m.shelf->list[i];
        const bool on = i == sel;
        if (on) c.fill(12, y - 26, kWidth - 24, 78);
        const int w = c.text(kRight - 4, y, !e.opened ? "" : e.percent >= 100 ? "Finished" : num(e.percent) + "%", fonts::r22, Align::Right, !on);
        c.text(M + 4, y, ellipsize(e.title, fonts::b30, kWidth - 2 * M - w - 24), fonts::b30, Align::Left, !on);
        const std::string below = !e.error.empty() ? "Can't be opened" : !e.known ? "" : !e.author.empty() ? e.author : notes::folderOf(e.path);
        c.text(M + 4, y + 34, ellipsize(below, fonts::r22, kWidth - 2 * M - 8), fonts::r22, Align::Left, !on);
    }
    if (r.end - r.begin < count) c.text(kWidth / 2, 654, num(r.begin + 1) + " to " + num(r.end) + " of " + num(count), fonts::r22, Align::Center);
}

void App::drawAddBooks(Canvas& c, const Model& m) const {
    title(c, "Add books");
    hints(c, {"Hold middle button: close"});
    const Adding& a = m.adding;
    if (a.phase == Adding::Failed) {
        paragraph(c, 146, "The page couldn't start. Hold the middle button, then try again.", fonts::b26);
        return;
    }
    if (!m.sdOk) {
        paragraph(c, 146, "No SD card found. Turn inkpad off, insert one, then turn it on.");
        return;
    }
    if (m.wifi != Wifi::Connected || m.address.empty()) {
        paragraph(c, 146, m.wifi == Wifi::NotSetUp ? "Set up Wi-Fi first: Setup, Set up Wi-Fi."
                          : !m.wifiOn              ? "Wi-Fi is off. Turn it on in Setup."
                          : m.wifi == Wifi::Failed ? "Couldn't connect to Wi-Fi. inkpad tries again every minute."
                                                   : "Connecting to Wi-Fi…");
        return;
    }
    if (a.phase != Adding::Open) {
        paragraph(c, 146, "Starting…");
        return;
    }
    int y = paragraph(c, 146, "1. On a phone or computer on the same Wi-Fi, open this address:");
    c.text(M, y + 12, "http://" + m.address, fonts::b34);
    y = paragraph(c, y + 72, "2. Type this code there:");
    c.text(M, y + 18, a.code.substr(0, 3) + " " + a.code.substr(3), fonts::b64);
    y += 86;
    c.fill(M, y, kWidth - 2 * M, 1);
    y += 34;
    const BookWeb::State& w = a.web;
    const auto line = [&](const std::string& s, const Font& f) { c.text(M, y, ellipsize(s, f, kWidth - 2 * M), f), y += 38; };
    if (!w.receiving.empty()) line("Receiving", fonts::b26), line(w.receiving, fonts::r26);
    else if (!w.error.empty()) paragraph(c, y, w.error, fonts::b26);
    else if (w.added && !w.last.empty()) line(num(w.added) + (w.added == 1 ? " book added" : " books added"), fonts::b26), line(w.last, fonts::r26);
    else paragraph(c, y, "You can also delete books there. The page closes when you leave this screen, or after 10 minutes without use.");
}

void App::drawReading(Canvas& c, const Model& m) const {
    const Here h = here(m);
    const books::Entry* e = m.shelf ? m.shelf->find(book_) : nullptr;
    if (failed(m) || !h.part) {
        const std::string name = e ? e->title : "Book";
        const Font& f = textWidth(name, fonts::b42) > kWidth - 2 * M ? fonts::b30 : fonts::b42;
        c.text(M, 86, ellipsize(name, f, kWidth - 2 * M), f);
        paragraph(c, 146, failed(m) ? m.reading.error : "Opening…");
        hints(c, {"Hold middle button: back"});
        return;
    }
    const books::Book& b = *m.reading.book;
    const int page = h.part->pageAt(h.offset);
    const ChapterPages at = chapterAt(b, *h.part, page);
    const int room = kWidth - 2 * M - 24;
    if (at.chapter >= 0) {
        const std::string chapter = ellipsize(b.chapters[at.chapter].title, fonts::r22, std::max(room / 2, room - textWidth(b.title, fonts::r22)));
        const int w = c.text(kRight, 28, chapter, fonts::r22, Align::Right);
        c.text(M, 28, ellipsize(b.title, fonts::r22, room - w), fonts::r22);
    } else {
        c.text(M, 28, ellipsize(b.title, fonts::r22, kWidth - 2 * M), fonts::r22);
    }
    drawPage(c, *h.part, page);
    const int percent = percentAt(b, *h.part, page);
    c.frame(M, 754, kWidth - 2 * M, 5, 1);
    c.fill(M, 754, (kWidth - 2 * M) * percent / 100, 5);
    c.text(M, 779, "Page " + num(page - at.first + 1) + " of " + num(at.last - at.first + 1) + (at.chapter >= 0 ? " in chapter" : ""), fonts::r22);
    c.text(kRight, 779, num(percent) + "%", fonts::r22, Align::Right);
}

void App::drawBookMenu(Canvas& c, const Model& m) const {
    const books::Entry* e = m.shelf ? m.shelf->find(book_) : nullptr;
    const books::Book* b = m.reading.book && m.reading.book->id == book_ ? m.reading.book.get() : nullptr;
    int y = 86;
    auto lines = wrapText(b ? b->title : e ? e->title : "Book", fonts::b34, kWidth - 2 * M);
    if (lines.size() > 3) lines.resize(3), lines[2] = ellipsize(lines[2] + " …", fonts::b34, kWidth - 2 * M);
    for (const auto& l : lines) c.text(M, y, l, fonts::b34), y += 42;
    if (b && !b->author.empty()) c.text(M, y, ellipsize(b->author, fonts::r26, kWidth - 2 * M), fonts::r26), y += 36;
    y += 30;
    const std::string right[] = {num(percent_) + "%", b && b->chapters.empty() ? "None" : "", kSizeNames[std::clamp(m.textSize, 0, 3)], ""};
    const char* const names[] = {"Keep reading", "Contents", "Text size", "Close book"};
    for (int i = 0; i < kBookRows; i++, y += 66) menuRow(c, y, names[i], right[i], i == sel_);
    hints(c, {"Up/Down: move", "Press: select", "Hold: back"});
}

void App::drawContents(Canvas& c, const Model& m) const {
    title(c, "Contents");
    c.fill(M, 116, kWidth - 2 * M, 1);
    const books::Book* b = m.reading.book && m.reading.book->id == book_ ? m.reading.book.get() : nullptr;
    if (!b || b->chapters.empty()) {
        paragraph(c, 146, b ? "This book has no table of contents." : "Opening…");
        hints(c, {"Hold middle button: back"});
        return;
    }
    const int count = static_cast<int>(b->chapters.size()), sel = std::clamp(sel_, 0, count - 1);
    const Range r = screenful(std::vector<int>(count, 52), sel, kHeight - 80 - 122);
    for (int i = r.begin, y = 122; i < r.end; i++, y += 52) {
        const auto& ch = b->chapters[i];
        const bool on = i == sel;
        const int x = M + 4 + std::min(ch.depth, 3) * 22;
        if (on) c.fill(12, y, kWidth - 24, 52);
        c.text(x, y + 26, ellipsize(ch.title, fonts::r30, kRight - 4 - x), fonts::r30, Align::Left, !on);
    }
    more(c, r, count);
    hints(c, {"Up/Down: move", "Press: open", "Hold: back"});
}

int shownSeconds(int s) { return s < 10 ? s : s / 5 * 5; }

static std::string clockText(int s) {
    char b[16];
    snprintf(b, sizeof b, "%d:%02d", s / 60, s % 60);
    return b;
}
static std::string recordedAt(const voice::Recording& r, time_t now) {
    if (!r.when) return "Recording " + num(r.id);
    const time_t t = static_cast<time_t>(r.when);
    struct tm tm;
    localtime_r(&t, &tm);
    char b[16];
    strftime(b, sizeof b, "%I:%M %p", &tm);
    const std::string time = b[0] == '0' ? b + 1 : b, day = when(r.when * 1000, now);
    return (day == time ? "Today" : day) + ", " + time;
}
static std::string recordingStatus(const Model& m, const voice::Recording& r) {
    using voice::Kind, voice::Stage;
    const bool note = r.kind == Kind::Note, muse = r.kind == Kind::Muse;
    if (muse && r.stage == Stage::Saved) return "Sent to Muse";
    if (r.stage == Stage::Saved) return note ? "Saved to Inbox" : num(r.items.size()) + (r.items.size() == 1 ? " todo on your list" : " todos on your list");
    if (r.id == m.transcribing) return "Transcribing now";
    if (r.failed) return "Needs your attention";
    if (muse && r.forMuse() && !m.muse.paired()) return "Connect to Muse first";
    if (r.stage == Stage::Waiting && !m.gemini && !r.audioForMuse()) return "Needs a Gemini key";
    if (!muse && m.sync.state == Sync::NotSetUp && r.stage == Stage::Ready) return "Needs your notes server";
    if (!m.wifiOn) return "Wi-Fi is off";
    if (m.wifi != Wifi::Connected) return "Waiting for Wi-Fi";
    if (!r.error.empty()) return "Will try again";
    return r.stage == Stage::Ready ? "Waiting to be sent" : "Waiting";
}

void App::drawRecording(Canvas& c, const Model& m) const {
    const RecorderState& r = m.rec;
    if (r.phase == RecorderState::Failed) {
        title(c, "Not recorded");
        paragraph(c, 146, r.error);
        hints(c, {"Press: back"});
        return;
    }
    c.fill(M, 190, kWidth - 2 * M, 280);
    for (int dy = -17; dy <= 17; dy++)
        for (int dx = -17; dx <= 17; dx++)
            if (dx * dx + dy * dy <= 17 * 17) c.set(kWidth / 2 + dx, 250 + dy, false);
    const bool muse = recFrom_ == Screen::Muse;
    c.text(kWidth / 2, 322, r.phase == RecorderState::Saving ? "Saving" : muse ? "Talk to Muse" : "Recording", fonts::b42, Align::Center, false);
    c.text(kWidth / 2, 402, clockText(shownSeconds(r.seconds)), fonts::r44, Align::Center, false);
    c.text(kWidth / 2, 540, muse ? "Release BOOT to send" : "Release BOOT to stop", fonts::b30, Align::Center);
    c.text(kWidth / 2, 590, muse ? "20 second limit" : "5 minute limit", fonts::r26, Align::Center);
}

void App::drawRecorded(Canvas& c, const Model& m) const {
    title(c, "Recording saved");
    c.text(M, 137, clockText(m.rec.seconds) + " long, kept on the SD card", fonts::r26);
    const char* why = museBlocked(m, m.rec.seconds);
    const char* const rows[][2] = {{"Note", "Transcribe to a new note in Inbox"}, {"Todo", "Add to your todo list"},
                                   {"Send to Muse", why ? why : m.rec.seconds >= voice::kMaxTalkSeconds ? "Over 20 seconds, so sent as text" : "Ask it, and go to the chat"},
                                   {"Discard", "Delete this recording"}};
    for (int i = 0, y = 176; i < kRecordedRows; i++, y += 112) {
        const bool on = i == sel_;
        if (on) c.fill(M, y, kWidth - 2 * M, 98);
        else c.frame(M, y, kWidth - 2 * M, 98, 3);
        c.text(M + 22, y + 33, rows[i][0], fonts::b34, Align::Left, !on);
        c.text(M + 22, y + 71, rows[i][1], fonts::r24, Align::Left, !on);
    }
    paragraph(c, 660, "If you don't choose, it becomes a note after 30 seconds.");
    hints(c, {"Up/Down: move", "Press: choose"});
}

void App::drawRecordings(Canvas& c, const Model& m) const {
    const int count = m.recordings ? static_cast<int>(m.recordings->list.size()) : 0;
    title(c, "Recordings", count ? num(count) + " saved" : "");
    if (!count) {
        if (!m.sdOk) paragraph(c, 146, "No SD card found. Turn inkpad off, insert one, then turn it on.");
        else paragraph(c, 146, m.recordings ? "Hold BOOT and talk to record a note or a todo." : "Reading the SD card…");
        hints(c, {"Hold middle button: back"});
        return;
    }
    c.fill(M, 116, kWidth - 2 * M, 1);
    int top = 126;
    const int waiting = m.recordings->waiting();
    const char* why = !waiting ? "" : !m.gemini ? "Add a Gemini key on the setup page" : !m.wifiOn ? "Wi-Fi is off" : m.wifi != Wifi::Connected ? "No Wi-Fi" : "";
    if (*why) {
        c.frame(M, 130, kWidth - 2 * M, 76, 2);
        c.text(M + 16, 154, why, fonts::b24);
        c.text(M + 16, 185, num(waiting) + " waiting. The audio is safe.", fonts::r22);
        top = 218;
    }
    const int sel = std::clamp(sel_, 0, count - 1);
    const Range r = screenful(std::vector<int>(count, 82), sel, kHeight - 80 - top);
    for (int i = r.begin, y = top + 28; i < r.end; i++, y += 82) {
        const auto& x = m.recordings->list[i];
        const bool on = i == sel;
        if (on) c.fill(12, y - 26, kWidth - 24, 78);
        const int w = c.text(kRight - 4, y, clockText(x.seconds), fonts::r22, Align::Right, !on);
        const std::string name = x.name();
        c.text(M + 4, y, ellipsize(name.empty() ? recordedAt(x, m.now) : name, fonts::b30, kWidth - 2 * M - w - 24), fonts::b30, Align::Left, !on);
        c.text(M + 4, y + 34, (x.kind == voice::Kind::Note ? "Note: " : x.kind == voice::Kind::Todo ? "Todo: " : "Muse: ") + recordingStatus(m, x), fonts::r22, Align::Left, !on);
    }
    more(c, r, count);
    hints(c, {"Up/Down: move", "Press: open", "Hold: back"});
}

std::vector<int> App::recordingRows(const Model& m, const voice::Recording& r) const {
    std::vector<int> rows;
    if (r.stage == voice::Stage::Saved) {
        if (r.kind == voice::Kind::Note && m.library)
            for (const auto& n : m.library->notes)
                if (n.path == r.path) {
                    rows.push_back(OpenNoteRow);
                    break;
                }
    } else if (r.failed) {
        rows.push_back(TryRow);
    }
    rows.push_back(PlayRow);
    if (r.stage == voice::Stage::Waiting && r.id != m.transcribing) rows.push_back(KindRow);
    if (r.stage != voice::Stage::Saved && !r.failed) rows.push_back(TryRow);
    rows.push_back(DeleteRow);
    return rows;
}

void App::drawOneRecording(Canvas& c, const Model& m) const {
    const voice::Recording* r = m.recordings ? m.recordings->find(recording_) : nullptr;
    if (!r) {
        title(c, "Recording");
        paragraph(c, 146, m.recordings ? "This recording has been deleted." : "Reading the SD card…");
        hints(c, {"Hold middle button: back"});
        return;
    }
    const bool saved = r->stage == voice::Stage::Saved, note = r->kind != voice::Kind::Todo, muse = r->kind == voice::Kind::Muse;
    const std::string at = recordedAt(*r, m.now), name = note && !r->title.empty() ? r->title : note || r->items.empty() ? at : "Todos";
    c.text(M, 86, ellipsize(name, textWidth(name, fonts::b42) > kWidth - 2 * M ? fonts::b30 : fonts::b42, kWidth - 2 * M), textWidth(name, fonts::b42) > kWidth - 2 * M ? fonts::b30 : fonts::b42);
    c.text(M, 126, (name == at ? "" : at + ", ") + clockText(r->seconds) + " long", fonts::r24);
    c.text(M, 160, recordingStatus(m, *r), fonts::b24);
    c.fill(M, 186, kWidth - 2 * M, 1);
    const auto rows = recordingRows(m, *r);
    int y = kHeight - 52 - static_cast<int>(rows.size()) * 56;
    const int bottom = y - (saved ? 44 : 12);
    std::string text = r->text;
    for (const auto& i : r->items) text += "• " + i + "\n";
    if (r->stage == voice::Stage::Waiting) {
        text = r->id == m.transcribing ? "Gemini is listening to it." : !r->error.empty() ? r->error : r->audioForMuse() ? "It will be sent to Muse soon." : !m.gemini ? "Add a Gemini key on the setup page to have it transcribed."
             : m.wifi != Wifi::Connected ? "It will be transcribed next time inkpad is awake and has Wi-Fi." : "It will be transcribed soon.";
        text += "\n\nThe audio is safe on the SD card.";
    } else if (!saved && !r->error.empty()) {
        text = r->error + "\n\n" + text;
    }
    std::vector<std::string> lines;
    for (size_t from = 0; from < text.size() && lines.size() < 30;) {
        const size_t end = std::min(text.find('\n', from), text.size());
        if (end > from)
            for (auto& l : wrapText(text.substr(from, end - from), fonts::r30, kWidth - 2 * M)) lines.push_back(std::move(l));
        else lines.push_back("");
        from = end + 1;
    }
    int line = 222;
    for (size_t i = 0; i < lines.size(); i++) {
        const int step = lines[i].empty() ? 16 : 38;
        const bool cut = line + 38 + 20 > bottom && i + 1 < lines.size();
        c.text(M, line, cut ? ellipsize(lines[i] + " …", fonts::r30, kWidth - 2 * M) : lines[i], fonts::r30);
        if (cut) break;
        line += step;
    }
    c.fill(M, bottom, kWidth - 2 * M, 1);
    if (saved && r->when) {
        const time_t gone = static_cast<time_t>(r->when) + 30 * 24 * 3600;
        struct tm tm;
        localtime_r(&gone, &tm);
        char b[40];
        strftime(b, sizeof b, "Audio is deleted on %b ", &tm);
        c.text(M, y - 20, b + num(tm.tm_mday), fonts::r22);
    }
    const int sel = std::clamp<int>(sel_, 0, rows.size() - 1);
    for (int i = 0; i < static_cast<int>(rows.size()); i++, y += 56) {
        const bool on = i == sel;
        std::string left, right;
        switch (rows[i]) {
            case OpenNoteRow: left = "Open note"; break;
            case PlayRow: left = m.playing == r->id ? "Stop playing" : "Play audio", right = clockText(r->seconds); break;
            case KindRow: left = "Save as", right = muse ? "Muse" : note ? "Note" : "Todo"; break;
            case TryRow: left = r->failed ? "Try again" : "Try now", right = m.wifi == Wifi::Connected ? "" : "no Wi-Fi"; break;
            default:
                left = sure_ && on ? "Press again to delete" : saved ? "Delete audio" : "Delete recording";
                right = saved ? (muse ? "chat is kept" : note ? "note is kept" : "todos are kept") : "";
        }
        if (on) c.fill(12, y, kWidth - 24, 54);
        c.text(M + 4, y + 27, left, fonts::b30, Align::Left, !on);
        c.text(kRight - 4, y + 27, right, fonts::r22, Align::Right, !on);
    }
    hints(c, {"Up/Down: move", "Press: select", "Hold: back"});
}

void App::show(Screen s) {
    if (s != Screen::Todos) kept_.clear();
    screen_ = s;
    message_.clear();
    todoKey_.clear();
    sel_ = s == Screen::Home ? homeSel_ : s == Screen::Setup ? setupSel_ : s == Screen::Tools ? toolsSel_ : s == Screen::Notes ? listSel_ : s == Screen::Folder ? folderSel_ : s == Screen::Recordings ? recSel_ : s == Screen::Books ? shelfSel_ : 0;
    sure_ = false;
    jump_ = -1;
}

Place App::place() const {
    Place p;
    const auto shown = [&](Screen x) { return x == Screen::Recording || x == Screen::Recorded ? recFrom_ : x; };
    Screen s = shown(screen_ == Screen::PowerMenu ? before_ : screen_);
    if (s == Screen::MuseMenu || (s == Screen::TextSizes && sizeFrom_ == Screen::MuseMenu)) s = Screen::Muse;
    if (s == Screen::BookMenu || s == Screen::Contents || (s == Screen::TextSizes && sizeFrom_ == Screen::Reading)) s = Screen::Reading;
    if (s == Screen::AddBooks) s = Screen::Books;
    p.screen = static_cast<uint8_t>(s);
    p.from = static_cast<uint8_t>(from_);
    p.home = homeSel_, p.setup = setupSel_, p.tools = toolsSel_, p.list = listSel_, p.folderSel = folderSel_, p.page = page_;
    p.note = note_, p.recording = recording_;
    p.book = book_, p.section = section_, p.offset = offset_;
    if (folder_.size() < sizeof p.folder) std::copy(folder_.begin(), folder_.end(), p.folder);
    else if (s == Screen::Folder || (s == Screen::Note && from_ == Screen::Folder)) p.screen = static_cast<uint8_t>(Screen::Notes);
    return p;
}

void App::restore(const Place& p) {
    const Screen s = static_cast<Screen>(p.screen), from = static_cast<Screen>(p.from);
    if (s > Screen::TextSizes || (from != Screen::Notes && from != Screen::Folder && from != Screen::OneRecording) || p.page < 0 || p.section < 0) return;
    const auto row = [](int v, int count) { return v >= 0 && v < count ? v : 0; };
    homeSel_ = row(p.home, kHomeRows);
    setupSel_ = row(p.setup, kSetupRows);
    toolsSel_ = row(p.tools, kToolRows);
    listSel_ = row(p.list, 10000);
    folderSel_ = row(p.folderSel, 10000);
    folder_.assign(p.folder, std::find(p.folder, p.folder + sizeof p.folder, '\0'));
    from_ = from;
    note_ = p.note, recording_ = p.recording;
    book_ = p.book, section_ = p.section, offset_ = p.offset;  // tick() opens it
    show(s == Screen::Reading && !book_ ? Screen::Books : s == Screen::BookMenu || s == Screen::Contents ? Screen::Reading : s == Screen::MuseMenu ? Screen::Muse : s);
    page_ = p.page;
}

uint32_t App::idleLimitMs(const Model& m) const {
    if (m.soak.running || m.nav.running || m.rec.busy() || m.playing) return 0;
    if (m.portal == Portal::Open || m.portal == Portal::Opening || m.muse.pairing() || screen_ == Screen::AddBooks) return 10 * kMinute;
    if (m.muse.waiting) return 12 * kMinute;  // Muse can work for a while
    if (m.sync.state == Sync::Running || m.transcribing) return 45 * kMinute;  // the first sync can take a while
    return (screen_ == Screen::Note || screen_ == Screen::Reading ? 15 : 5) * kMinute;
}

Action App::open(int64_t id, Screen from) {
    note_ = id;
    from_ = from;
    page_ = 0;
    show(Screen::Note);
    return Action::OpenNote;
}

Action App::record(const Model& m) {
    // Not where the microphone, the memory or the button itself is needed for something else.
    if (screen_ == Screen::Check || screen_ == Screen::PowerMenu || screen_ == Screen::MuseMenu || screen_ == Screen::AddBooks || m.muse.pairing() || m.soak.running || m.nav.running ||
        m.portal == Portal::Open || m.portal == Portal::Opening || m.rec.busy())
        return Action::None;
    const bool talk = screen_ == Screen::Muse || (screen_ == Screen::Recording && recFrom_ == Screen::Muse);  // or trying again after a failure
    if (talk && (!m.muse.paired() || m.muse.waiting || toMuse(m) || !m.wifiOn)) return Action::None;
    if (screen_ != Screen::Recording && screen_ != Screen::Recorded) recFrom_ = screen_, recFromSel_ = sel_;
    show(Screen::Recording);
    return recFrom_ == Screen::Muse ? Action::StartTalking : Action::StartRecording;
}

Action App::keep(voice::Kind k) {
    kind_ = k;
    leaveRecorder();
    if (k == voice::Kind::Muse) {
        homeSel_ = kHomeMuse, talk_ = 0, talkPage_ = 0;
        show(Screen::Muse);
    }
    return Action::KeepRecording;
}

// From Quick actions, straight to another screen. Whatever going back step by step would have done is done here too.
Action App::jumpTo(Screen to, const Model& m) {
    const Screen was = before_;
    recSel_ = setupSel_ = 0;
    if (to == Screen::Muse) homeSel_ = kHomeMuse, talk_ = 0, talkPage_ = 0;
    show(to);
    switch (was) {
        case Screen::Recorded: kind_ = voice::Kind::Note; return Action::KeepRecording;
        case Screen::TextSizes: return Action::SaveTextSize;
        case Screen::AddBooks: return Action::StopAdding;
        case Screen::OneRecording: return m.playing ? Action::StopPlaying : Action::None;
        case Screen::Setup: return m.portal == Portal::Open || m.portal == Portal::Opening ? Action::StopPortal : Action::None;
        case Screen::Muse: return to != Screen::Muse && m.muse.pairing() && m.muse.phase != MusePhase::Stopping ? Action::MuseCancel : Action::None;
        default: return Action::None;
    }
}

void App::closeQuick() {
    screen_ = before_;
    sel_ = beforeSel_;
    sure_ = false;
}

void App::leaveRecorder() {
    show(recFrom_);
    sel_ = recFromSel_;
}

Action App::tick(const Model& m) {
    adopt(m);
    if (screen_ == Screen::Reading || screen_ == Screen::BookMenu || screen_ == Screen::Contents) {
        const Here h = here(m);
        // After waking, or when the text size has changed.
        if (!asking_ && !failed(m) && (!h.part || h.part->size != m.textSize)) return ask(section_, offset_);
    }
    if (moved_) {
        moved_ = false;
        if (const Here h = here(m); h.part) {
            percent_ = percentAt(*m.reading.book, *h.part, h.part->pageAt(h.offset));
            return Action::BookMoved;
        }
    }
    if (screen_ == Screen::Recording && m.rec.phase == RecorderState::Done && recFrom_ == Screen::Muse) {
        leaveRecorder();
        talk_ = 0, talkPage_ = 0;
        return Action::AskMuse;
    }
    if (screen_ == Screen::Recording && m.rec.phase == RecorderState::Done) {
        recording_ = m.rec.id;
        askedAt_ = m.up;
        show(Screen::Recorded);
    } else if (screen_ == Screen::Recording && m.rec.phase == RecorderState::Off) {
        leaveRecorder();
    } else if (screen_ == Screen::Recorded && m.up - askedAt_ >= kChooseMs) {
        return keep(voice::Kind::Note);
    }
    return Action::None;
}

Action App::select(const Model& m) {
    switch (screen_) {
        case Screen::Home:
            homeSel_ = sel_;
            if (kHome[sel_].screen == Screen::Notes) listSel_ = 0;
            if (kHome[sel_].screen == Screen::Muse) talk_ = 0, talkPage_ = 0;
            if (kHome[sel_].screen == Screen::Books) shelfSel_ = 0, shelfKey_ = 0, addRow_ = false;
            show(kHome[homeSel_].screen);
            return screen_ == Screen::Books ? Action::ListBooks : Action::None;
        case Screen::Todos: {
            const auto visible = visibleTodos(m);
            const int at = todoIndex(m, visible);
            if (at < 0) return Action::None;
            const auto& t = (*m.todos)[visible[at]];
            sel_ = at;
            todoKey_ = keyOf(t);
            if (t.twice) {
                message_ = "This todo is in your file twice, so inkpad can't tell which one to tick. Change one of them in Obsidian.";
                return Action::None;
            }
            if (notes::toggled(t.line).empty()) {
                message_ = "This todo has a special mark. Change it in Obsidian.";
                return Action::None;
            }
            if (std::find(kept_.begin(), kept_.end(), todoKey_) == kept_.end()) kept_.push_back(todoKey_);
            tick_ = t.line;
            return Action::TickTodo;
        }
        case Screen::Notes: {
            if (!m.library || m.library->notes.empty()) return Action::None;
            const int recent = std::min<int>(m.library->notes.size(), kRecent);
            const auto folders = m.library->folders();
            listSel_ = sel_ = std::clamp(sel_, 0, recent + static_cast<int>(folders.size()) - 1);
            if (sel_ < recent) return open(m.library->notes[sel_].id, Screen::Notes);
            folder_ = folders[sel_ - recent].path;
            folderSel_ = 0;
            show(Screen::Folder);
            return Action::None;
        }
        case Screen::Folder: {
            const auto list = inFolder(m, folder_);
            if (list.empty()) return Action::None;
            folderSel_ = std::clamp<int>(sel_, 0, list.size() - 1);
            return open(list[folderSel_]->id, Screen::Folder);
        }
        case Screen::Recordings: {
            if (!m.recordings || m.recordings->list.empty()) return Action::None;
            recSel_ = std::clamp<int>(sel_, 0, m.recordings->list.size() - 1);
            recording_ = m.recordings->list[recSel_].id;
            show(Screen::OneRecording);
            return Action::None;
        }
        case Screen::OneRecording: {
            const voice::Recording* r = m.recordings ? m.recordings->find(recording_) : nullptr;
            if (!r) return Action::None;
            const auto rows = recordingRows(m, *r);
            const int row = rows[std::clamp<int>(sel_, 0, rows.size() - 1)];
            if (row != DeleteRow) sure_ = false;
            switch (row) {
                case OpenNoteRow:
                    for (const auto& n : m.library->notes)
                        if (n.path == r->path) return open(n.id, Screen::OneRecording);
                    return Action::None;
                case PlayRow: return m.playing ? Action::StopPlaying : Action::Play;
                case KindRow: kind_ = r->kind == voice::Kind::Note ? voice::Kind::Todo : voice::Kind::Note; return Action::SetKind;
                case TryRow: return Action::RetryRecording;
                default:
                    if (r->stage != voice::Stage::Saved && !sure_) return sure_ = true, Action::None;
                    show(Screen::Recordings);
                    return Action::DeleteRecording;
            }
        }
        case Screen::Books: {
            const int at = shelfIndex(m);
            if (at == (m.shelf ? m.shelf->count() : 0)) {
                if (m.soak.running || m.muse.pairing()) return Action::None;
                show(Screen::AddBooks);
                return Action::StartAdding;
            }
            const auto& e = m.shelf->list[at];
            shelfSel_ = at, shelfKey_ = e.id;
            if (e.id != book_) moved_ = false;
            book_ = e.id, section_ = e.section, offset_ = e.offset, percent_ = e.percent;
            show(Screen::Reading);
            return ask(section_, offset_);
        }
        case Screen::Reading:
            if (here(m).part && !failed(m)) show(Screen::BookMenu);
            return Action::None;
        case Screen::BookMenu:
            if (sel_ == 1) {
                int at = -1;
                if (const Here h = here(m); h.part) at = chapterAt(*m.reading.book, *h.part, h.part->pageAt(h.offset)).chapter;
                show(Screen::Contents);
                sel_ = std::max(0, at);
            } else if (sel_ == 2) {
                size_ = std::clamp(m.textSize, 0, kTextSizes - 1);
                sizeFrom_ = Screen::Reading;
                show(Screen::TextSizes);
            } else show(sel_ == 0 ? Screen::Reading : Screen::Books);
            return Action::None;
        case Screen::Contents: {
            const books::Book* b = m.reading.book && m.reading.book->id == book_ ? m.reading.book.get() : nullptr;
            if (!b || b->chapters.empty() || asking_) return Action::None;
            jump_ = std::clamp<int>(sel_, 0, b->chapters.size() - 1);  // stays here until the chapter is ready
            return ask(b->chapters[jump_].section, 0, jump_);
        }
        case Screen::Recorded:
            if (sel_ == ToMuseRow) return museBlocked(m, m.rec.seconds) ? Action::None : keep(voice::Kind::Muse);
            if (sel_ != DiscardRow) return keep(sel_ == KeepTodoRow ? voice::Kind::Todo : voice::Kind::Note);
            leaveRecorder();
            return Action::DeleteRecording;
        case Screen::Recording:
            if (!m.rec.busy()) leaveRecorder();
            return Action::None;
        case Screen::Setup:
            if (m.portal == Portal::Open || m.portal == Portal::Opening) return Action::None;
            setupSel_ = sel_;
            if (sel_ == 0) return m.sync.state == Sync::NotSetUp || !m.wifiOn ? Action::None : Action::SyncNow;
            if (sel_ == 1) return m.wifi == Wifi::NotSetUp ? Action::None : Action::SwitchWifi;
            if (sel_ == 2) return Action::StartPortal;
            if (sel_ == 3) size_ = std::clamp(m.textSize, 0, kTextSizes - 1), sizeFrom_ = Screen::Setup;
            if (sel_ == 4) return Action::SwitchBeeps;
            show(sel_ == 3 ? Screen::TextSizes : Screen::Tools);
            return Action::None;
        case Screen::Tools:
            toolsSel_ = sel_;
            show(kTools[sel_].screen);
            return screen_ == Screen::Check ? Action::RefreshCheck : Action::None;
        case Screen::Soak: return m.soak.running || !m.sdOk ? Action::None : Action::StartSoak;
        case Screen::NavTest: return m.nav.running || m.soak.running ? Action::None : Action::StartNavTest;
        case Screen::Muse:
            if (m.muse.phase == MusePhase::Confirm) return Action::MuseConfirm;
            if (m.muse.phase == MusePhase::NotPaired) return Action::MusePair;
            if (m.muse.paired() && !m.muse.pairing()) show(Screen::MuseMenu);
            return Action::None;
        case Screen::MuseMenu:
            if (sel_ == 1) {
                size_ = std::clamp(m.textSize, 0, kTextSizes - 1);
                sizeFrom_ = Screen::MuseMenu;
                show(Screen::TextSizes);
                return Action::None;
            }
            if (sel_ == 2) {
                if (m.muse.waiting) return Action::None;
                if (!sure_) {
                    sure_ = true;
                    return Action::None;
                }
                show(Screen::Muse);
                return Action::MuseClear;
            }
            if (sel_ == 3 && !m.wifiOn) {
                show(Screen::Muse);  // which says why
                return Action::None;
            }
            {
                const bool pair = sel_ == 3;
                show(Screen::Muse);
                if (!pair && m.muse.failed) talk_ = 0, talkPage_ = 0;
                return pair ? Action::MusePair : m.muse.failed ? Action::MuseRetry : Action::None;
            }
        case Screen::PowerMenu:
            if (sel_ == PowerOffRow) {
                if (sure_) return Action::PowerOff;
                sure_ = true;
                return Action::None;
            }
            if (quickBlocked(m, sel_)) return Action::None;
            if (sel_ != SyncRow) return jumpTo(sel_ == GoHomeRow ? Screen::Home : Screen::Muse, m);
            closeQuick();
            return Action::SyncNow;
        default: return Action::None;
    }
}

Action App::back(const Model& m) {
    switch (screen_) {
        case Screen::Soak:
            if (m.soak.running) return Action::StopSoak;
            show(Screen::Tools);
            return Action::None;
        case Screen::NavTest:
        case Screen::Check: show(Screen::Tools); return Action::None;
        case Screen::Tools: show(Screen::Setup); return Action::None;
        case Screen::TextSizes: show(sizeFrom_); return Action::SaveTextSize;
        case Screen::Reading: show(Screen::Books); return Action::None;
        case Screen::AddBooks:
            if (m.adding.web.newest) shelfKey_ = m.adding.web.newest, addRow_ = false;  // ready to be opened
            show(Screen::Books);
            return Action::StopAdding;
        case Screen::BookMenu:
        case Screen::Contents: show(Screen::Reading); return Action::None;
        case Screen::Folder: show(Screen::Notes); return Action::None;
        case Screen::MuseMenu: show(Screen::Muse); return Action::None;
        case Screen::OneRecording: show(Screen::Recordings); return m.playing ? Action::StopPlaying : Action::None;
        case Screen::Recordings: recSel_ = 0; break;
        case Screen::Recorded: return keep(voice::Kind::Note);
        case Screen::Recording:
            if (!m.rec.busy()) leaveRecorder();
            return Action::None;
        case Screen::Note: show(from_); return Action::None;
        case Screen::Setup:
            if (m.portal == Portal::Open || m.portal == Portal::Opening) return Action::StopPortal;
            setupSel_ = 0;
            break;
        case Screen::Muse:
            if (m.muse.pairing()) return m.muse.phase == MusePhase::Stopping ? Action::None : Action::MuseCancel;
            break;
        case Screen::PowerMenu: closeQuick(); return Action::None;
        case Screen::Home: return Action::None;
        default: break;
    }
    show(Screen::Home);
    return Action::None;
}

// Lists go round: past the last comes the first. A button that is held down stops at the end, so it can't overshoot.
void App::move(int step, bool round, const Model& m) {
    const auto next = [&](int at, int count) {
        const int last = std::max(0, count - 1), to = std::clamp(at, 0, last) + step;
        return to < 0 ? (round ? last : 0) : to > last ? (round ? 0 : last) : to;
    };
    const auto within = [&](int count) { sel_ = next(sel_, count); };
    switch (screen_) {
        case Screen::Home: within(kHomeRows); homeSel_ = sel_; break;
        case Screen::Tools: within(kToolRows); toolsSel_ = sel_; break;
        case Screen::PowerMenu:
            sure_ = false;
            within(kQuickRows);
            break;
        case Screen::Recorded: within(kRecordedRows); break;
        case Screen::BookMenu: within(kBookRows); break;
        case Screen::Contents:
            if (m.reading.book && m.reading.book->id == book_ && jump_ < 0) within(static_cast<int>(m.reading.book->chapters.size()));
            break;
        case Screen::Books:
            {
                const int count = m.shelf ? m.shelf->count() : 0;
                sel_ = shelfIndex(m);
                within(count + 1);
                addRow_ = sel_ == count;
                if (!addRow_) shelfSel_ = sel_, shelfKey_ = m.shelf->list[sel_].id;
            }
            break;
        case Screen::Reading: turn(step, m); break;
        case Screen::Recordings:
            if (m.recordings) within(static_cast<int>(m.recordings->list.size()));
            recSel_ = sel_;
            break;
        case Screen::OneRecording:
            sure_ = false;
            if (const auto* r = m.recordings ? m.recordings->find(recording_) : nullptr) within(static_cast<int>(recordingRows(m, *r).size()));
            break;
        case Screen::Setup:
            if (m.portal == Portal::Off || m.portal == Portal::Failed) within(kSetupRows), setupSel_ = sel_;
            break;
        case Screen::Muse:
            if (const int at = talkIndex(m); at >= 0 && !m.muse.pairing()) {  // past the last page comes the next question, and back
                const int pages = m.muse.talk[at]->count(), page = std::clamp(talkPage_, 0, pages - 1) + step, next = at + step;
                if (page >= 0 && page < pages) talkPage_ = page;
                else if (next >= 0 && next < static_cast<int>(m.muse.talk.size())) {
                    talk_ = next + 1 == static_cast<int>(m.muse.talk.size()) ? 0 : m.muse.talk[next]->id;
                    talkPage_ = step > 0 ? 0 : m.muse.talk[next]->count() - 1;
                }
            }
            break;
        case Screen::MuseMenu:
            sure_ = false;
            within(kMuseRows);
            break;
        case Screen::TextSizes: size_ = next(size_, kTextSizes); break;
        case Screen::Todos: {
            const auto visible = visibleTodos(m);
            const int at = todoIndex(m, visible);
            if (at < 0) break;
            sel_ = at;
            within(static_cast<int>(visible.size()));
            todoKey_ = keyOf((*m.todos)[visible[sel_]]);
            break;
        }
        case Screen::Notes:
            if (m.library) within(std::min<int>(m.library->notes.size(), kRecent) + static_cast<int>(m.library->folders().size()));
            listSel_ = sel_;
            break;
        case Screen::Folder:
            within(static_cast<int>(inFolder(m, folder_).size()));
            folderSel_ = sel_;
            break;
        case Screen::Note:
            if (m.doc && m.doc->id == note_) {
                const int last = m.doc->count() - 1;
                page_ = std::clamp(std::min(page_, last) + step, 0, last);
            }
            break;
        default: break;
    }
}

Action App::page(int step, bool round, const Model& m) {
    if (const Here h = here(m); screen_ == Screen::Reading && h.part && !asking_) {  // on to the next part of the book, or back
        const int page = h.part->pageAt(h.offset) + step, next = section_ + step;
        if ((page < 0 || page >= h.part->count()) && next >= 0 && next < static_cast<int>(m.reading.book->sections.size())) return ask(next, step > 0 ? 0 : kEnd);
    }
    move(step, round, m);
    return Action::None;
}

Action App::onButton(const ButtonEvent& e, const Model& m) {
    if (screen_ == Screen::Check) {
        if (e.press != Press::Release) presses_[static_cast<int>(e.button)]++;
        if (e.button == Button::Boot) bootHeld_ = e.press == Press::Hold;
    }
    if (e.press == Press::Release) return Action::None;
    message_.clear();
    adopt(m);
    if (screen_ == Screen::Recording && m.rec.busy()) return Action::None;  // letting go of BOOT ends it
    switch (e.button) {
        case Button::Boot:
            if (e.press == Press::Hold) return record(m);
            return screen_ == Screen::Reading ? page(1, true, m) : Action::None;  // the other hand can turn pages too
        case Button::Power:
            if (e.press == Press::Hold && screen_ != Screen::PowerMenu) {
                before_ = screen_;
                beforeSel_ = sel_;
                screen_ = Screen::PowerMenu;
                sel_ = 0;
                sure_ = false;
            }
            // On the check screen a press only counts, and the test runs its own sleeps.
            if (e.press == Press::Tap && screen_ != Screen::Check && !m.soak.running) return Action::Sleep;
            return Action::None;
        case Button::Up:
        case Button::Down: return page(e.button == Button::Down ? 1 : -1, e.press == Press::Tap, m);
        case Button::Middle: return e.press == Press::Tap ? select(m) : back(m);
        default: return Action::None;
    }
}

void App::render(Canvas& c, const Model& m) const {
    c.clear();
    switch (screen_) {
        case Screen::Standby: drawStandby(c, m); return;
        case Screen::PoweredOff:
            centered(c, "", "Powered off", m.usb ? "Unplug USB to finish" : "Hold PWR to turn on");
            return;
        case Screen::BatteryEmpty: centered(c, "", "Battery empty", "Please charge"); return;
        case Screen::Note: drawNote(c, m); return;
        case Screen::Reading:
            if (here(m).part && !failed(m)) return drawReading(c, m);
            break;
        default: break;
    }
    statusBar(c, m);
    switch (screen_) {
        case Screen::Home: drawHome(c, m, sel_); break;
        case Screen::Todos: drawTodos(c, m); break;
        case Screen::Notes: {
            const int count = m.library ? std::min<int>(m.library->notes.size(), kRecent) + static_cast<int>(m.library->folders().size()) : 0;
            drawNotes(c, m, std::clamp(sel_, 0, std::max(0, count - 1)));
            break;
        }
        case Screen::Folder: drawFolder(c, m, folder_, sel_); break;
        case Screen::Recordings: drawRecordings(c, m); break;
        case Screen::Books: drawBooks(c, m); break;
        case Screen::AddBooks: drawAddBooks(c, m); break;
        case Screen::Reading: drawReading(c, m); break;
        case Screen::BookMenu: drawBookMenu(c, m); break;
        case Screen::Contents: drawContents(c, m); break;
        case Screen::OneRecording: drawOneRecording(c, m); break;
        case Screen::Recording: drawRecording(c, m); break;
        case Screen::Recorded: drawRecorded(c, m); break;
        case Screen::Soak: drawSoak(c, m); break;
        case Screen::NavTest: drawNavTest(c, m); break;
        case Screen::Check: drawCheck(c, m, presses_, bootHeld_); break;
        case Screen::TextSizes: drawSizes(c, size_); break;
        case Screen::Muse: drawMuse(c, m); break;
        case Screen::MuseMenu: drawMuseMenu(c, m, sel_, sure_); break;
        case Screen::Setup: drawSetup(c, m, sel_); break;
        case Screen::Tools: drawTools(c, m, sel_); break;
        case Screen::PowerMenu: drawQuick(c, m, sel_, sure_); break;
        default: break;
    }
}

std::string changedText(int64_t ms, time_t now) {
    if (ms <= 0) return "";
    const std::string w = when(ms, now);
    if (w.find(':') != std::string::npos) return "Changed today, " + w;
    return "Changed " + (w == "Yesterday" ? std::string("yesterday") : w);
}
