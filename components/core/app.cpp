#include "core/app.h"
#include <algorithm>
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
constexpr HomeRow kHome[] = {
    {"Stability test", Screen::Soak},
    {"Device check", Screen::Check},
    {"Text sizes", Screen::TextSizes},
    {"Muse test", Screen::Muse},
    {"Setup", Screen::Setup},
};
constexpr int kHomeRows = sizeof(kHome) / sizeof(kHome[0]);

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
    const char* note = m.charging ? "Charging" : m.usb ? "Plugged in" : m.wifi == Wifi::Connecting ? "Connecting" : "";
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

const Font* const kSizes[] = {&fonts::r26, &fonts::r30, &fonts::r34, &fonts::r38};
const char* const kSizeNames[] = {"Small", "Medium", "Large", "Extra large"};

void drawHome(Canvas& c, const Model& m, int sel) {
    c.text(M, 90, m.shortDate.empty() ? "inkpad" : m.shortDate, m.shortDate.empty() ? fonts::b42 : fonts::b34);
    int y = paragraph(c, 142, "This first version only tests the hardware. Notes and todos come next.");
    y += 8;
    c.fill(M, y, kWidth - 2 * M, 2);
    y += 48;
    const std::string right[] = {soakSummary(m.soak), m.crashReports ? num(m.crashReports) + " crash reports" : "", "", "",
                                 m.wifi == Wifi::Connected ? "" : wifiText(m.wifi)};
    for (int i = 0; i < kHomeRows; i++, y += 66) menuRow(c, y, kHome[i].name, right[i], i == sel);
    c.text(M, 690, "Hold PWR for the power-off menu", fonts::r24);
    c.text(M, 724, "Version " + m.version, fonts::r22);
    hints(c, {"Up/Down: move", "Press: open"});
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
    title(c, "Text sizes", kSizeNames[size]);
    const Font& f = *kSizes[size];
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
    hints(c, {"Up/Down: change size", "Hold: back"});
}

void drawSetup(Canvas& c, const Model& m) {
    title(c, "Setup");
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
    fact(c, 142, "Wi-Fi", wifiText(m.wifi));
    if (!m.wifiName.empty()) fact(c, 184, "Network", m.wifiName);
    int y = 246;
    if (m.portal == Portal::Failed) y = paragraph(c, y, "The setup page couldn't start. Turn inkpad off and on, then try again.", fonts::b26);
    else if (m.wifi == Wifi::Failed) y = paragraph(c, y, "Couldn't connect. Check the password, and that the network is 2.4 GHz.", fonts::b26);
    else if (m.wifi == Wifi::NotSetUp) y = paragraph(c, y, "Choose your Wi-Fi from your phone or Mac.");
    menuRow(c, y + 40, m.wifi == Wifi::NotSetUp ? "Set up Wi-Fi" : "Open setup page", "", true);
    hints(c, {"Press: open", "Hold: back"});
}

void drawMuse(Canvas& c, const Model& m, int sel) {
    const MuseState& u = m.muse;
    title(c, "Muse test");
    int y = 142;
    if (u.phase == MusePhase::Confirm) {
        y = paragraph(c, y, "A phone wants to connect inkpad to your Muse account.");
        y = paragraph(c, y + 16, "Only continue if you just asked for this in the Muse app.", fonts::b26);
        menuRow(c, y + 44, "Press to connect", "", true);
        hints(c, {"Press: connect", "Hold: cancel"});
        return;
    }
    if (u.busy()) {
        const char* what = u.phase == MusePhase::Pairing ? "Waiting for your phone" : u.phase == MusePhase::Saving ? "Connecting to Muse"
                         : u.phase == MusePhase::Stopping ? "Stopping" : "Asking Muse";
        c.text(M, y + 4, what, fonts::b34);
        y = paragraph(c, y + 58, u.note);
        if (u.phase == MusePhase::Pairing)
            paragraph(c, y + 16, "Keep the phone close by. Wi-Fi is off until this is done.");
        if (u.phase == MusePhase::Stopping) hints(c, {"Please wait"});
        else hints(c, {"Hold middle button: cancel"});
        return;
    }
    if (u.phase == MusePhase::NoToken) {
        y = paragraph(c, y, "First add your Muse gadget token. It starts with mgst_");
        paragraph(c, y + 16, "Go to Setup, open the setup page, and paste it there. You can leave the Wi-Fi password empty to keep it.");
        hints(c, {"Hold middle button: back"});
        return;
    }
    if (!u.note.empty()) y = paragraph(c, y, u.note, fonts::b26) + 8;
    if (u.phase == MusePhase::Answered) {
        const int bottom = 470;  // the facts and the menu need the rest
        const auto lines = wrapText(u.reply, fonts::r30, kWidth - 2 * M);
        for (size_t i = 0; i < lines.size(); i++, y += 38) {
            const bool cut = y + 38 > bottom && i + 1 < lines.size();
            c.text(M, y, cut ? ellipsize(lines[i] + " …", fonts::r30, kWidth - 2 * M) : lines[i], fonts::r30);
            if (cut) break;
        }
        y = 520;
        fact(c, y, "Answer took", num(u.seconds) + " s");
        fact(c, y + 38, "Memory before", num(u.freeBeforeKb) + " KB");
        fact(c, y + 76, "Lowest during", num(u.freeLowKb) + " KB");
        y += 98;
    } else if (u.phase == MusePhase::NotPaired) {
        y = paragraph(c, y, "Open the Muse app on your phone, choose to add a device, then start here.");
    } else {
        y = paragraph(c, y, "Connected to your account. The test sends one short message, which will also show in your Muse chat.");
    }
    if (u.phase == MusePhase::NotPaired) {
        menuRow(c, y + 48, "Connect to Muse", "", true);
        hints(c, {"Press: start", "Hold: back"});
    } else {
        menuRow(c, y + 40, "Send test message", "", sel == 0);
        menuRow(c, y + 104, "Connect again", "", sel == 1);
        hints(c, {"Up/Down: move", "Press: select", "Hold: back"});
    }
}

void drawPowerMenu(Canvas& c, const Model& m, int sel) {
    title(c, "Power off?");
    int y = paragraph(c, 146, "Use this for travel or storage. For everyday use, press PWR to sleep.");
    if (m.soak.running) y = paragraph(c, y + 12, "This stops the stability test.", fonts::b26);
    if (m.usb) y = paragraph(c, y + 12, "It may stay on until you unplug USB.", fonts::b26);
    menuRow(c, y + 48, "Cancel", "", sel == 0);
    menuRow(c, y + 118, "Power off", "", sel == 1);
    hints(c, {"Up/Down: move", "Press: select"});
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
    c.text(kWidth / 2, 750, "Press PWR to wake", fonts::r24, Align::Center);
}
}  // namespace

void App::show(Screen s) {
    screen_ = s;
    sel_ = s == Screen::Home ? homeSel_ : 0;
}

void App::restore(uint8_t screen, uint8_t selected) {
    if (screen > static_cast<uint8_t>(Screen::Setup)) return;
    if (selected < kHomeRows) homeSel_ = selected;
    show(static_cast<Screen>(screen));
}

uint32_t App::idleLimitMs(const Model& m) const {
    if (m.soak.running) return 0;
    if (m.portal == Portal::Open || m.muse.busy()) return 10 * kMinute;
    return 5 * kMinute;
}

Action App::select(const Model& m) {
    switch (screen_) {
        case Screen::Home:
            homeSel_ = sel_;
            show(kHome[homeSel_].screen);
            return screen_ == Screen::Check ? Action::RefreshCheck : Action::None;
        case Screen::Soak: return m.soak.running || !m.sdOk ? Action::None : Action::StartSoak;
        case Screen::Setup: return m.portal == Portal::Open ? Action::None : Action::StartPortal;
        case Screen::Muse:
            switch (m.muse.phase) {
                case MusePhase::Confirm: return Action::MuseConfirm;
                case MusePhase::NotPaired: return Action::MusePair;
                case MusePhase::Ready:
                case MusePhase::Answered: {
                    const bool again = sel_ == 1;
                    sel_ = 0;
                    return again ? Action::MusePair : Action::MuseTest;
                }
                default: return Action::None;
            }
        case Screen::PowerMenu:
            if (sel_ == 1) return Action::PowerOff;
            screen_ = before_;
            sel_ = beforeSel_;
            return Action::None;
        default: return Action::None;
    }
}

Action App::back(const Model& m) {
    switch (screen_) {
        case Screen::Soak:
            if (m.soak.running) return Action::StopSoak;
            break;
        case Screen::Setup:
            if (m.portal == Portal::Open) return Action::StopPortal;
            break;
        case Screen::Muse:
            if (m.muse.busy()) return m.muse.phase == MusePhase::Stopping ? Action::None : Action::MuseCancel;
            break;
        case Screen::PowerMenu:
            screen_ = before_;
            sel_ = beforeSel_;
            return Action::None;
        case Screen::Home: return Action::None;
        default: break;
    }
    show(Screen::Home);
    return Action::None;
}

Action App::onButton(const ButtonEvent& e, const Model& m) {
    if (screen_ == Screen::Check) {
        if (e.press != Press::Release) presses_[static_cast<int>(e.button)]++;
        if (e.button == Button::Boot) bootHeld_ = e.press == Press::Hold;
    }
    switch (e.button) {
        case Button::Power:
            if (e.press == Press::Hold && screen_ != Screen::PowerMenu) {
                before_ = screen_;
                beforeSel_ = sel_;
                screen_ = Screen::PowerMenu;
                sel_ = 0;
            }
            // On the check screen a press only counts, and the test runs its own sleeps.
            if (e.press == Press::Tap && screen_ != Screen::Check && !m.soak.running) return Action::Sleep;
            return Action::None;
        case Button::Up:
        case Button::Down: {
            const int step = e.button == Button::Down ? 1 : -1;
            if (screen_ == Screen::Home) homeSel_ = sel_ = std::clamp(sel_ + step, 0, kHomeRows - 1);
            if (screen_ == Screen::Muse && !m.muse.busy()) sel_ = std::clamp(sel_ + step, 0, 1);
            if (screen_ == Screen::PowerMenu) sel_ = std::clamp(sel_ + step, 0, 1);
            if (screen_ == Screen::TextSizes) size_ = std::clamp(size_ + step, 0, 3);
            return Action::None;
        }
        case Button::Middle:
            if (e.press == Press::Tap) return select(m);
            if (e.press == Press::Hold) return back(m);
            return Action::None;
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
        default: break;
    }
    statusBar(c, m);
    switch (screen_) {
        case Screen::Home: drawHome(c, m, sel_); break;
        case Screen::Soak: drawSoak(c, m); break;
        case Screen::Check: drawCheck(c, m, presses_, bootHeld_); break;
        case Screen::TextSizes: drawSizes(c, size_); break;
        case Screen::Muse: drawMuse(c, m, sel_); break;
        case Screen::Setup: drawSetup(c, m); break;
        case Screen::PowerMenu: drawPowerMenu(c, m, sel_); break;
        default: break;
    }
}
